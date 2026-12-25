#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <limits>
#include <memory>
#include <string>

#include "compiler/gpp_runner.hpp"
#include "core/worker_engine.hpp"
#include "editor/dependency_graph.hpp"
#include "editor/directory_tree.hpp"
#include "editor/editor_buffer.hpp"
#include "editor/intellisense_bst.hpp"
#include "issues/issue_triage.hpp"
#include "issues/leaderboard.hpp"
#include "issues/roster_sorter.hpp"
#include "proctoring/audit_chain.hpp"
#include "proctoring/config_manager.hpp"
#include "proctoring/linter_guard.hpp"
#include "proctoring/session_manager.hpp"

namespace include::core
{
    namespace detail
    {
        inline bool parseUint32String(const std::string& raw, uint32_t& out)
        {
            if (raw.empty()) return false;
            for (unsigned char ch : raw)
            {
                if (!std::isdigit(ch)) return false;
            }
            try
            {
                const unsigned long long val = std::stoull(raw);
                if (val > std::numeric_limits<uint32_t>::max()) return false;
                out = static_cast<uint32_t>(val);
                return true;
            }
            catch (const std::exception&)
            {
                return false;
            }
        }

        inline bool parsePayloadFileId(const nlohmann::json& payload, uint32_t& out)
        {
            if (!payload.is_object() ||
                !payload.contains("file_id") ||
                !payload.at("file_id").is_number_integer())
            {
                return false;
            }
            const int64_t val = payload.at("file_id").get<int64_t>();
            if (val < 0 || val > static_cast<int64_t>(std::numeric_limits<uint32_t>::max()))
            {
                return false;
            }
            out = static_cast<uint32_t>(val);
            return true;
        }

        inline void refreshEditorIndexes(editor::DirectoryTree& directoryTree,
                                         const editor::EditorBufferManager& editorManager,
                                         editor::IntellisenseBST* intellisenseBst,
                                         editor::DependencyGraph* dependencyGraph)
        {
            if (dependencyGraph)
                dependencyGraph->rebuild(directoryTree, editorManager);
            if (intellisenseBst)
                intellisenseBst->reindex(directoryTree, editorManager);
        }
    }

    inline void registerWorkerHandlers(WorkerEngine& worker,
                                       proctoring::ConfigManager& configManager,
                                       proctoring::AuditChain& auditChain,
                                       proctoring::SessionManager& sessionManager,
                                       editor::DirectoryTree& directoryTree,
                                       editor::EditorBufferManager& editorManager,
                                       proctoring::LinterGuard* linterGuard = nullptr,
                                       issues::IssueTriage* issueTriage = nullptr,
                                       issues::Leaderboard* leaderboard = nullptr,
                                       editor::IntellisenseBST* intellisenseBst = nullptr,
                                       editor::DependencyGraph* dependencyGraph = nullptr,
                                       compiler::GppRunner* gppRunner = nullptr)
    {
        worker.registerHandler("PING", [](std::shared_ptr<RequestJob> job) {
            replyJson(job, 200, nlohmann::json{{"status", "alive"}});
        });

        worker.registerHandler("AUTH_REGISTER", [&](std::shared_ptr<RequestJob> job) {
            sessionManager.handleRegister(job, configManager.get());
        });

        worker.registerHandler("AUTH_LOGIN", [&](std::shared_ptr<RequestJob> job) {
            sessionManager.handleLogin(job, configManager.get());
        });

        worker.registerHandler("AUTH_LOGOUT", [&](std::shared_ptr<RequestJob> job) {
            sessionManager.handleLogout(job);
        });

        worker.registerHandler("AUTH_ME", [&](std::shared_ptr<RequestJob> job) {
            sessionManager.handleMe(job, configManager);
        });

        worker.registerHandler("PROCTOR_VIOLATION", [&](std::shared_ptr<RequestJob> job) {
            sessionManager.handleViolation(job, configManager.get());
        });

        worker.registerHandler("ADMIN_CONFIG_GET", [&](std::shared_ptr<RequestJob> job) {
            if (!sessionManager.authorize(job, configManager.get(), proctoring::AccessLevel::ADMIN_ONLY))
            {
                return;
            }
            replyJson(job, 200, nlohmann::json{
                {"ok", true},
                {"config", configManager.toPublicJson()}
            });
        });

        worker.registerHandler("ADMIN_CONFIG_PUT", [&](std::shared_ptr<RequestJob> job) {
            UserRecord* admin = nullptr;
            if (!sessionManager.authorize(job, configManager.get(), proctoring::AccessLevel::ADMIN_ONLY, &admin))
            {
                return;
            }
            std::string errMsg;
            if (!configManager.applyUpdate(job->payload, errMsg))
            {
                replyError(job, 400, "VALIDATION_ERROR", errMsg);
                return;
            }
            const auto config = configManager.toPublicJson();
            std::string updatedKeys;
            for (const auto& item : job->payload.items())
            {
                const std::string& key = item.key();
                if (key != "github_pat" && key != "clear_github_pat" &&
                    (key == "has_github_pat" || !config.contains(key)))
                {
                    continue;
                }
                if (!updatedKeys.empty()) updatedKeys += ", ";
                updatedKeys += key;
            }
            if (updatedKeys.size() >= sizeof(AuditRecord::details))
            {
                constexpr char suffix[] = ", ...";
                updatedKeys.resize(updatedKeys.rfind(", ", sizeof(AuditRecord::details) - sizeof(suffix)));
                updatedKeys += suffix;
            }
            auditChain.appendEvent(storage::readFixedString(admin->username, sizeof(admin->username)),
                                   "CONFIG_UPDATED",
                                   updatedKeys.empty() ? "No configuration keys supplied" : updatedKeys);
            replyJson(job, 200, nlohmann::json{
                {"ok", true},
                {"config", config}
            });
        });

        worker.registerHandler("ADMIN_USER_ACTION", [&](std::shared_ptr<RequestJob> job) {
            sessionManager.handleAdminUserAction(job, configManager.get());
        });

        worker.registerHandler("ADMIN_ROSTER_GET", [&](std::shared_ptr<RequestJob> job) {
            if (!sessionManager.authorize(job, configManager.get(), proctoring::AccessLevel::ADMIN_ONLY))
            {
                return;
            }
            const auto sortIt = job->params.find("sort_by");
            const auto orderIt = job->params.find("order");
            const std::string sortBy = (sortIt != job->params.end()) ? sortIt->second : "";
            const std::string order = (orderIt != job->params.end()) ? orderIt->second : "";
            nlohmann::json outJson;
            std::string errMsg;
            if (!issues::buildRosterJson(sessionManager.getAllUsers(), sortBy, order, outJson, errMsg))
            {
                replyError(job, 400, "VALIDATION_ERROR", errMsg);
                return;
            }
            replyJson(job, 200, outJson);
        });

        worker.registerHandler("ADMIN_AUDIT_GET", [&](std::shared_ptr<RequestJob> job) {
            if (!sessionManager.authorize(job, configManager.get(), proctoring::AccessLevel::ADMIN_ONLY))
            {
                return;
            }
            replyJson(job, 200, auditChain.toEventsJson(), nlohmann::json::error_handler_t::replace);
        });

        worker.registerHandler("ADMIN_AUDIT_VERIFY", [&](std::shared_ptr<RequestJob> job) {
            if (!sessionManager.authorize(job, configManager.get(), proctoring::AccessLevel::ADMIN_ONLY))
            {
                return;
            }
            replyJson(job, 200, auditChain.toVerifyJson());
        });

        worker.registerHandler("ADMIN_BLACKLIST_GET", [&, linterGuard](std::shared_ptr<RequestJob> job) {
            if (!sessionManager.authorize(job, configManager.get(), proctoring::AccessLevel::ADMIN_ONLY))
            {
                return;
            }
            if (!linterGuard)
            {
                replyError(job, 500, "INTERNAL_ERROR", "Linter guard is not initialized");
                return;
            }
            replyJson(job, 200, linterGuard->toRulesJson());
        });

        worker.registerHandler("ADMIN_BLACKLIST_ADD", [&, linterGuard](std::shared_ptr<RequestJob> job) {
            UserRecord* admin = nullptr;
            if (!sessionManager.authorize(job, configManager.get(), proctoring::AccessLevel::ADMIN_ONLY, &admin))
            {
                return;
            }
            if (!linterGuard)
            {
                replyError(job, 500, "INTERNAL_ERROR", "Linter guard is not initialized");
                return;
            }
            if (!job->payload.is_object() ||
                !job->payload.contains("token") || !job->payload.at("token").is_string() ||
                !job->payload.contains("reason") || !job->payload.at("reason").is_string())
            {
                replyError(job, 400, "VALIDATION_ERROR", "Fields 'token' and 'reason' are required strings");
                return;
            }
            BlacklistRecord rec{};
            std::string errCode;
            std::string errMsg;
            const std::string token = job->payload.at("token").get<std::string>();
            const std::string reason = job->payload.at("reason").get<std::string>();
            if (!linterGuard->addRule(token, reason, rec, errCode, errMsg))
            {
                int status = 400;
                if (errCode == "CONFLICT") status = 409;
                else if (errCode == "INTERNAL_ERROR") status = 500;
                replyError(job, status, errCode, errMsg);
                return;
            }
            auditChain.appendEvent(storage::readFixedString(admin->username, sizeof(admin->username)),
                                   "BLACKLIST_ADDED",
                                   storage::readFixedString(rec.token, sizeof(rec.token)));
            replyJson(job, 201, nlohmann::json{
                {"ok", true},
                {"rule", proctoring::LinterGuard::ruleToJson(rec)}
            });
        });

        worker.registerHandler("ADMIN_BLACKLIST_DELETE", [&, linterGuard](std::shared_ptr<RequestJob> job) {
            UserRecord* admin = nullptr;
            if (!sessionManager.authorize(job, configManager.get(), proctoring::AccessLevel::ADMIN_ONLY, &admin))
            {
                return;
            }
            if (!linterGuard)
            {
                replyError(job, 500, "INTERNAL_ERROR", "Linter guard is not initialized");
                return;
            }
            auto it = job->pathParams.find("id");
            uint32_t tokenId = 0;
            if (it == job->pathParams.end() || !detail::parseUint32String(it->second, tokenId))
            {
                replyError(job, 400, "VALIDATION_ERROR", "Path parameter 'id' (uint32) is required");
                return;
            }
            BlacklistRecord rec{};
            std::string errCode;
            std::string errMsg;
            if (!linterGuard->deactivateRule(tokenId, rec, errCode, errMsg))
            {
                int status = (errCode == "NOT_FOUND") ? 404 : 500;
                replyError(job, status, errCode, errMsg);
                return;
            }
            const uint32_t outId = rec.token_id;
            auditChain.appendEvent(storage::readFixedString(admin->username, sizeof(admin->username)),
                                   "BLACKLIST_DISABLED",
                                   storage::readFixedString(rec.token, sizeof(rec.token)));
            replyJson(job, 200, nlohmann::json{
                {"ok", true},
                {"token_id", outId},
                {"is_active", false}
            });
        });

        worker.registerHandler("FILES_TREE", [&](std::shared_ptr<RequestJob> job) {
            if (!sessionManager.authorize(job, configManager.get(), proctoring::AccessLevel::APPROVED_READ))
            {
                return;
            }
            nlohmann::json tree = directoryTree.toTreeJson();
            const auto sortIt = job->params.find("sort_by");
            const auto orderIt = job->params.find("order");
            if (sortIt != job->params.end() || orderIt != job->params.end())
            {
                const std::string sortBy = (sortIt != job->params.end()) ? sortIt->second : "";
                const std::string order = (orderIt != job->params.end()) ? orderIt->second : "";
                std::string errMsg;
                if (!issues::sortFileTreeJson(tree["root"], sortBy, order, errMsg))
                {
                    replyError(job, 400, "VALIDATION_ERROR", errMsg);
                    return;
                }
            }
            replyJson(job, 200, tree);
        });

        worker.registerHandler("FILES_CREATE", [&, intellisenseBst, dependencyGraph](std::shared_ptr<RequestJob> job) {
            UserRecord* user = nullptr;
            if (!sessionManager.authorize(job, configManager.get(), proctoring::AccessLevel::APPROVED_MUTATE, &user))
            {
                return;
            }
            if (!job->payload.is_object() ||
                !job->payload.contains("name") || !job->payload.at("name").is_string())
            {
                replyError(job, 400, "VALIDATION_ERROR", "Field 'name' (string) is required");
                return;
            }

            int32_t parentId = 0;
            if (job->payload.contains("parent_id"))
            {
                if (!job->payload.at("parent_id").is_number_integer())
                {
                    replyError(job, 400, "VALIDATION_ERROR", "Field 'parent_id' must be an integer");
                    return;
                }
                const int64_t rawParentId = job->payload.at("parent_id").get<int64_t>();
                if (rawParentId < 0 || rawParentId > static_cast<int64_t>(std::numeric_limits<int32_t>::max()))
                {
                    replyError(job, 404, "NOT_FOUND", "Parent folder not found");
                    return;
                }
                parentId = static_cast<int32_t>(rawParentId);
            }

            bool isFolder = false;
            if (job->payload.contains("is_folder"))
            {
                if (!job->payload.at("is_folder").is_boolean())
                {
                    replyError(job, 400, "VALIDATION_ERROR", "Field 'is_folder' must be a boolean");
                    return;
                }
                isFolder = job->payload.at("is_folder").get<bool>();
            }

            std::string initialContent;
            if (job->payload.contains("initial_content"))
            {
                if (!job->payload.at("initial_content").is_string())
                {
                    replyError(job, 400, "VALIDATION_ERROR", "Field 'initial_content' must be a string");
                    return;
                }
                initialContent = job->payload.at("initial_content").get<std::string>();
            }

            const std::string name = job->payload.at("name").get<std::string>();
            const auto result = directoryTree.createEntry(parentId, name, isFolder, initialContent);
            if (!result.ok)
            {
                replyError(job, result.httpStatus, result.errorCode, result.errorMessage);
                return;
            }

            auditChain.appendEvent(storage::readFixedString(user->username, sizeof(user->username)),
                                   "FILE_CREATED", result.fileJson.at("disk_rel_path").get_ref<const std::string&>());
            detail::refreshEditorIndexes(directoryTree, editorManager, intellisenseBst, dependencyGraph);
            replyJson(job, result.httpStatus, nlohmann::json{
                {"ok", true},
                {"file", result.fileJson}
            });
        });

        worker.registerHandler("FILES_DELETE", [&, intellisenseBst, dependencyGraph](std::shared_ptr<RequestJob> job) {
            UserRecord* user = nullptr;
            if (!sessionManager.authorize(job, configManager.get(), proctoring::AccessLevel::APPROVED_MUTATE, &user))
            {
                return;
            }
            auto it = job->pathParams.find("id");
            uint32_t fileId = 0;
            if (it == job->pathParams.end() || !detail::parseUint32String(it->second, fileId))
            {
                replyError(job, 400, "VALIDATION_ERROR", "Path parameter 'id' (uint32) is required");
                return;
            }
            if (fileId == 0)
            {
                replyError(job, 400, "VALIDATION_ERROR", "Cannot delete the root folder");
                return;
            }
            const FileRecord* rec = directoryTree.findRecord(fileId);
            if (!rec)
            {
                replyError(job, 404, "NOT_FOUND", "File or folder not found");
                return;
            }

            if (dependencyGraph)
            {
                dependencyGraph->rebuild(directoryTree, editorManager);
                const auto blockers = dependencyGraph->findDeleteBlockers(fileId, directoryTree);
                if (!blockers.empty())
                {
                    const std::string targetName = storage::readFixedString(rec->name, sizeof(rec->name));
                    replyJson(job, 409, nlohmann::json{
                        {"ok", false},
                        {"code", "DELETE_BLOCKED"},
                        {"error", "Cannot delete " + targetName + ": still included by " + blockers.front()},
                        {"blockers", blockers}
                    });
                    return;
                }
            }

            const bool isFolder = (rec->is_folder != 0);
            const std::string relPath = storage::readFixedString(rec->disk_rel_path, sizeof(rec->disk_rel_path));
            const std::filesystem::path physPath = isFolder
                ? (std::filesystem::path(directoryTree.workspaceDir()) / relPath)
                : directoryTree.resolveFilePath(fileId);

            std::string errMsg;
            if (!directoryTree.softDeleteEntry(fileId, &errMsg))
            {
                const int status = (errMsg == "Cannot delete a non-empty folder") ? 409 : 400;
                const std::string code = (status == 409) ? "CONFLICT" : "VALIDATION_ERROR";
                replyError(job, status, code, errMsg);
                return;
            }

            if (!physPath.empty())
            {
                std::error_code ec;
                std::filesystem::remove(physPath, ec);
            }
            editorManager.evictFile(fileId);
            detail::refreshEditorIndexes(directoryTree, editorManager, intellisenseBst, dependencyGraph);
            auditChain.appendEvent(storage::readFixedString(user->username, sizeof(user->username)),
                                   "FILE_DELETED", relPath);
            replyJson(job, 200, nlohmann::json{
                {"ok", true},
                {"deleted_file_id", fileId}
            });
        });

        worker.registerHandler("DEPS_BLAST_RADIUS", [&, dependencyGraph](std::shared_ptr<RequestJob> job) {
            if (!sessionManager.authorize(job, configManager.get(), proctoring::AccessLevel::APPROVED_READ))
            {
                return;
            }
            if (!dependencyGraph)
            {
                replyError(job, 500, "INTERNAL_ERROR", "Dependency graph is not initialized");
                return;
            }
            auto fileIt = job->params.find("file_id");
            uint32_t fileId = 0;
            if (fileIt == job->params.end() || !detail::parseUint32String(fileIt->second, fileId))
            {
                replyError(job, 400, "VALIDATION_ERROR", "Query parameter 'file_id' (uint32) is required");
                return;
            }
            int hops = 3;
            auto hopsIt = job->params.find("hops");
            if (hopsIt != job->params.end())
            {
                uint32_t parsedHops = 0;
                if (!detail::parseUint32String(hopsIt->second, parsedHops))
                {
                    replyError(job, 400, "VALIDATION_ERROR", "Query parameter 'hops' must be a positive integer");
                    return;
                }
                hops = std::clamp<int>(static_cast<int>(parsedHops), 1, 10);
            }

            dependencyGraph->rebuild(directoryTree, editorManager);
            std::string sourceFile;
            std::vector<std::string> affected;
            if (!dependencyGraph->computeBlastRadiusBFS(fileId, hops, directoryTree, sourceFile, affected))
            {
                replyError(job, 404, "NOT_FOUND", "Source file not found");
                return;
            }
            replyJson(job, 200, nlohmann::json{
                {"ok", true},
                {"source_file", sourceFile},
                {"hops", hops},
                {"affected_files", affected}
            });
        });

        worker.registerHandler("EDITOR_STATE", [&](std::shared_ptr<RequestJob> job) {
            if (!sessionManager.authorize(job, configManager.get(), proctoring::AccessLevel::APPROVED_READ))
            {
                return;
            }
            auto it = job->params.find("file_id");
            uint32_t fileId = 0;
            if (it == job->params.end() || !detail::parseUint32String(it->second, fileId))
            {
                replyError(job, 400, "VALIDATION_ERROR", "Query parameter 'file_id' (uint32) is required");
                return;
            }
            const auto result = editorManager.getState(fileId, directoryTree);
            if (!result.ok)
            {
                replyError(job, result.httpStatus, result.errorCode, result.errorMessage);
                return;
            }
            nlohmann::json data = result.data;
            data["cursors"] = sessionManager.getActiveCursorsForFile(fileId);
            replyJson(job, 200, data);
        });

        worker.registerHandler("EDITOR_CURSOR", [&](std::shared_ptr<RequestJob> job) {
            sessionManager.handleCursor(job, configManager.get(), directoryTree);
        });

        worker.registerHandler("EDITOR_EDIT", [&, intellisenseBst, dependencyGraph](std::shared_ptr<RequestJob> job) {
            UserRecord* user = nullptr;
            if (!sessionManager.authorize(job, configManager.get(), proctoring::AccessLevel::APPROVED_MUTATE, &user))
            {
                return;
            }
            uint32_t fileId = 0;
            if (!detail::parsePayloadFileId(job->payload, fileId))
            {
                replyError(job, 400, "VALIDATION_ERROR", "Field 'file_id' (uint32) is required");
                return;
            }
            const std::string username = storage::readFixedString(user->username, sizeof(user->username));
            const auto result = editorManager.applyEdit(fileId, username, job->payload, directoryTree);
            if (!result.ok)
            {
                replyError(job, result.httpStatus, result.errorCode, result.errorMessage);
                return;
            }
            detail::refreshEditorIndexes(directoryTree, editorManager, intellisenseBst, dependencyGraph);
            replyJson(job, 200, result.data);
        });

        worker.registerHandler("EDITOR_UNDO", [&, intellisenseBst, dependencyGraph](std::shared_ptr<RequestJob> job) {
            UserRecord* user = nullptr;
            if (!sessionManager.authorize(job, configManager.get(), proctoring::AccessLevel::APPROVED_MUTATE, &user))
            {
                return;
            }
            uint32_t fileId = 0;
            if (!detail::parsePayloadFileId(job->payload, fileId))
            {
                replyError(job, 400, "VALIDATION_ERROR", "Field 'file_id' (uint32) is required");
                return;
            }
            const std::string username = storage::readFixedString(user->username, sizeof(user->username));
            const auto result = editorManager.undoLastEdit(fileId, username, directoryTree);
            if (!result.ok)
            {
                replyError(job, result.httpStatus, result.errorCode, result.errorMessage);
                return;
            }
            detail::refreshEditorIndexes(directoryTree, editorManager, intellisenseBst, dependencyGraph);
            replyJson(job, 200, result.data);
        });

        worker.registerHandler("EDITOR_AUTOCOMPLETE", [&, intellisenseBst](std::shared_ptr<RequestJob> job) {
            if (!sessionManager.authorize(job, configManager.get(), proctoring::AccessLevel::APPROVED_READ))
            {
                return;
            }
            if (!intellisenseBst)
            {
                replyError(job, 500, "INTERNAL_ERROR", "IntelliSense BST is not initialized");
                return;
            }
            std::string prefix;
            auto prefIt = job->params.find("prefix");
            if (prefIt != job->params.end())
                prefix = prefIt->second;

            size_t limit = 15;
            auto limIt = job->params.find("limit");
            if (limIt != job->params.end())
            {
                uint32_t parsedLimit = 0;
                if (!detail::parseUint32String(limIt->second, parsedLimit))
                {
                    replyError(job, 400, "VALIDATION_ERROR", "Query parameter 'limit' must be a positive integer");
                    return;
                }
                limit = std::clamp<size_t>(parsedLimit, 1, 50);
            }

            intellisenseBst->reindex(directoryTree, editorManager);
            replyJson(job, 200, intellisenseBst->toAutocompleteJson(prefix, limit));
        });

        worker.registerHandler("COMPILER_RUN", [&, linterGuard, dependencyGraph, gppRunner](std::shared_ptr<RequestJob> job) {
            if (!sessionManager.authorize(job, configManager.get(), proctoring::AccessLevel::APPROVED_MUTATE))
            {
                return;
            }
            if (!gppRunner || !dependencyGraph)
            {
                replyError(job, 500, "INTERNAL_ERROR", "Compiler runner is not initialized");
                return;
            }
            uint32_t fileId = 0;
            if (!detail::parsePayloadFileId(job->payload, fileId))
            {
                replyError(job, 400, "VALIDATION_ERROR", "Field 'file_id' (uint32) is required");
                return;
            }
            std::string stdinInput;
            if (job->payload.contains("stdin_input"))
            {
                if (!job->payload.at("stdin_input").is_string())
                {
                    replyError(job, 400, "VALIDATION_ERROR", "Field 'stdin_input' must be a string");
                    return;
                }
                stdinInput = job->payload.at("stdin_input").get<std::string>();
            }

            dependencyGraph->rebuild(directoryTree, editorManager);
            const auto result = gppRunner->compileAndRun(
                fileId, stdinInput, configManager.get(), directoryTree, editorManager, *dependencyGraph, linterGuard);
            if (!result.ok)
            {
                replyError(job, result.httpStatus, result.errorCode, result.errorMessage);
                return;
            }
            replyJson(job, 200, result.data);
        });

        worker.registerHandler("ISSUES_LIST", [&, issueTriage](std::shared_ptr<RequestJob> job) {
            UserRecord* user = nullptr;
            if (!sessionManager.authorize(job, configManager.get(), proctoring::AccessLevel::APPROVED_READ, &user))
            {
                return;
            }
            if (!issueTriage)
            {
                replyError(job, 500, "INTERNAL_ERROR", "Issue triage is not initialized");
                return;
            }
            bool includeClosed = false;
            auto it = job->params.find("include_closed");
            if (it != job->params.end() && (it->second == "true" || it->second == "1"))
            {
                includeClosed = true;
            }
            const bool includeProctorAlerts = (user->role == ROLE_ADMIN);
            replyJson(job, 200, issueTriage->toIssuesJson(includeProctorAlerts, includeClosed));
        });

        worker.registerHandler("ISSUES_CREATE", [&, issueTriage](std::shared_ptr<RequestJob> job) {
            UserRecord* user = nullptr;
            if (!sessionManager.authorize(job, configManager.get(), proctoring::AccessLevel::APPROVED_MUTATE, &user))
            {
                return;
            }
            if (!issueTriage)
            {
                replyError(job, 500, "INTERNAL_ERROR", "Issue triage is not initialized");
                return;
            }
            if (!job->payload.is_object() ||
                !job->payload.contains("title") || !job->payload.at("title").is_string())
            {
                replyError(job, 400, "VALIDATION_ERROR", "Field 'title' (string) is required");
                return;
            }
            const std::string title = job->payload.at("title").get<std::string>();
            std::string body;
            if (job->payload.contains("body"))
            {
                if (!job->payload.at("body").is_string())
                {
                    replyError(job, 400, "VALIDATION_ERROR", "Field 'body' must be a string");
                    return;
                }
                body = job->payload.at("body").get<std::string>();
            }
            int severity = 50;
            if (job->payload.contains("severity"))
            {
                if (!job->payload.at("severity").is_number_integer())
                {
                    replyError(job, 400, "VALIDATION_ERROR", "Field 'severity' must be an integer");
                    return;
                }
                const int64_t raw = job->payload.at("severity").get<int64_t>();
                if (raw < 1) severity = 1;
                else if (raw > 100) severity = 100;
                else severity = static_cast<int>(raw);
            }
            bool syncGithub = false;
            if (job->payload.contains("sync_github"))
            {
                if (!job->payload.at("sync_github").is_boolean())
                {
                    replyError(job, 400, "VALIDATION_ERROR", "Field 'sync_github' must be a boolean");
                    return;
                }
                syncGithub = job->payload.at("sync_github").get<bool>();
            }

            const std::string author = storage::readFixedString(user->username, sizeof(user->username));
            IssueRecord rec{};
            std::string errMsg;
            if (!issueTriage->createIssue(author, title, body, severity, false, syncGithub, configManager.get(), rec, errMsg))
            {
                const int status = (errMsg.find("Failed") == 0) ? 500 : 400;
                replyError(job, status, status == 500 ? "INTERNAL_ERROR" : "VALIDATION_ERROR", errMsg);
                return;
            }
            auditChain.appendEvent(author, "ISSUE_CREATED", storage::readFixedString(rec.title, sizeof(rec.title)));
            replyJson(job, 201, nlohmann::json{
                {"ok", true},
                {"issue", issues::IssueTriage::issueToJson(rec)}
            });
        });

        worker.registerHandler("ISSUES_RESOLVE", [&, issueTriage](std::shared_ptr<RequestJob> job) {
            UserRecord* admin = nullptr;
            if (!sessionManager.authorize(job, configManager.get(), proctoring::AccessLevel::ADMIN_ONLY, &admin))
            {
                return;
            }
            if (!issueTriage)
            {
                replyError(job, 500, "INTERNAL_ERROR", "Issue triage is not initialized");
                return;
            }
            auto it = job->pathParams.find("id");
            uint32_t issueId = 0;
            if (it == job->pathParams.end() || !detail::parseUint32String(it->second, issueId))
            {
                replyError(job, 400, "VALIDATION_ERROR", "Path parameter 'id' (uint32) is required");
                return;
            }
            IssueRecord rec{};
            std::string errCode;
            std::string errMsg;
            if (!issueTriage->resolveIssue(issueId, rec, errCode, errMsg))
            {
                const int status = (errCode == "NOT_FOUND") ? 404 : 500;
                replyError(job, status, errCode, errMsg);
                return;
            }
            const uint32_t outId = rec.issue_id;
            auditChain.appendEvent(storage::readFixedString(admin->username, sizeof(admin->username)),
                                   "ISSUE_RESOLVED",
                                   "Issue #" + std::to_string(outId));
            replyJson(job, 200, nlohmann::json{
                {"ok", true},
                {"issue_id", outId},
                {"is_open", false}
            });
        });

        worker.registerHandler("LEADERBOARD_GET", [&, leaderboard](std::shared_ptr<RequestJob> job) {
            if (!sessionManager.authorize(job, configManager.get(), proctoring::AccessLevel::APPROVED_READ))
            {
                return;
            }
            if (!leaderboard)
            {
                replyError(job, 500, "INTERNAL_ERROR", "Leaderboard is not initialized");
                return;
            }
            replyJson(job, 200, leaderboard->toJson());
        });
    }
}
