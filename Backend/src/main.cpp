#include <atomic>
#include <cctype>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>

#include "httplib.h"
#include "json.hpp"
#include "core/http_routes.hpp"
#include "core/request_queue.hpp"
#include "core/worker_engine.hpp"
#include "editor/directory_tree.hpp"
#include "editor/editor_buffer.hpp"
#include "proctoring/audit_chain.hpp"
#include "proctoring/config_manager.hpp"
#include "proctoring/session_manager.hpp"

namespace
{
    std::atomic<httplib::Server*> gServer{nullptr};

    void handleSignal(int)
    {
        httplib::Server* srv = gServer.load();
        if (srv)
        {
            srv->stop();
        }
    }

    std::filesystem::path resolveDataDir()
    {
        const char* envDir = std::getenv("CODEFORGE_DATA_DIR");
        if (envDir && envDir[0] != '\0')
        {
            return std::filesystem::path(envDir);
        }
        std::error_code ec;
        if (std::filesystem::is_directory("data", ec))
        {
            return std::filesystem::path("data");
        }
        if (std::filesystem::is_directory("Backend/data", ec))
        {
            return std::filesystem::path("Backend/data");
        }
        return std::filesystem::path("data");
    }

    std::filesystem::path resolveWorkspaceDir()
    {
        const char* envDir = std::getenv("CODEFORGE_WORKSPACE_DIR");
        if (envDir && envDir[0] != '\0')
        {
            return std::filesystem::path(envDir);
        }
        std::error_code ec;
        if (std::filesystem::is_directory("workspace_files", ec))
        {
            return std::filesystem::path("workspace_files");
        }
        if (std::filesystem::is_directory("Backend/workspace_files", ec))
        {
            return std::filesystem::path("Backend/workspace_files");
        }
        return std::filesystem::path("workspace_files");
    }

    bool parseUint32String(const std::string& raw, uint32_t& out)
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

    bool parsePayloadFileId(const nlohmann::json& payload, uint32_t& out)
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
}

int main()
{
    const std::filesystem::path dataDir = resolveDataDir();
    std::filesystem::create_directories(dataDir);

    const std::filesystem::path workspaceDir = resolveWorkspaceDir();
    std::filesystem::create_directories(workspaceDir);

    include::proctoring::ConfigManager configManager;
    configManager.init((dataDir / "config.bin").string());

    include::proctoring::AuditChain auditChain;
    auditChain.init((dataDir / "audit.bin").string());

    include::proctoring::SessionManager sessionManager;
    sessionManager.init((dataDir / "users.bin").string());
    sessionManager.setAuditChain(&auditChain);

    include::editor::DirectoryTree directoryTree;
    directoryTree.init((dataDir / "files.bin").string(), workspaceDir.string());

    include::editor::EditorBufferManager editorManager;
    editorManager.initFromTree(directoryTree);

    include::core::RequestQueue queue;
    include::core::WorkerEngine worker(queue);
    httplib::Server server;

    worker.registerHandler("PING", [](std::shared_ptr<include::core::RequestJob> job) {
        include::core::replyJson(job, 200, nlohmann::json{{"status", "alive"}});
    });

    worker.registerHandler("AUTH_REGISTER", [&](std::shared_ptr<include::core::RequestJob> job) {
        sessionManager.handleRegister(job, configManager.get());
    });

    worker.registerHandler("AUTH_LOGIN", [&](std::shared_ptr<include::core::RequestJob> job) {
        sessionManager.handleLogin(job, configManager.get());
    });

    worker.registerHandler("AUTH_LOGOUT", [&](std::shared_ptr<include::core::RequestJob> job) {
        sessionManager.handleLogout(job);
    });

    worker.registerHandler("AUTH_ME", [&](std::shared_ptr<include::core::RequestJob> job) {
        sessionManager.handleMe(job, configManager);
    });

    worker.registerHandler("PROCTOR_VIOLATION", [&](std::shared_ptr<include::core::RequestJob> job) {
        sessionManager.handleViolation(job, configManager.get());
    });

    worker.registerHandler("ADMIN_CONFIG_GET", [&](std::shared_ptr<include::core::RequestJob> job) {
        if (!sessionManager.authorize(job, configManager.get(), include::proctoring::AccessLevel::ADMIN_ONLY))
        {
            return;
        }
        include::core::replyJson(job, 200, nlohmann::json{
            {"ok", true},
            {"config", configManager.toPublicJson()}
        });
    });

    worker.registerHandler("ADMIN_CONFIG_PUT", [&](std::shared_ptr<include::core::RequestJob> job) {
        UserRecord* admin = nullptr;
        if (!sessionManager.authorize(job, configManager.get(), include::proctoring::AccessLevel::ADMIN_ONLY, &admin))
        {
            return;
        }
        std::string errMsg;
        if (!configManager.applyUpdate(job->payload, errMsg))
        {
            include::core::replyError(job, 400, "VALIDATION_ERROR", errMsg);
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
        auditChain.appendEvent(include::storage::readFixedString(admin->username, sizeof(admin->username)),
                               "CONFIG_UPDATED",
                               updatedKeys.empty() ? "No configuration keys supplied" : updatedKeys);
        include::core::replyJson(job, 200, nlohmann::json{
            {"ok", true},
            {"config", config}
        });
    });

    worker.registerHandler("ADMIN_USER_ACTION", [&](std::shared_ptr<include::core::RequestJob> job) {
        sessionManager.handleAdminUserAction(job, configManager.get());
    });

    worker.registerHandler("ADMIN_AUDIT_GET", [&](std::shared_ptr<include::core::RequestJob> job) {
        if (!sessionManager.authorize(job, configManager.get(), include::proctoring::AccessLevel::ADMIN_ONLY))
        {
            return;
        }
        include::core::replyJson(job, 200, auditChain.toEventsJson(), nlohmann::json::error_handler_t::replace);
    });

    worker.registerHandler("ADMIN_AUDIT_VERIFY", [&](std::shared_ptr<include::core::RequestJob> job) {
        if (!sessionManager.authorize(job, configManager.get(), include::proctoring::AccessLevel::ADMIN_ONLY))
        {
            return;
        }
        include::core::replyJson(job, 200, auditChain.toVerifyJson());
    });

    worker.registerHandler("FILES_TREE", [&](std::shared_ptr<include::core::RequestJob> job) {
        if (!sessionManager.authorize(job, configManager.get(), include::proctoring::AccessLevel::APPROVED_READ))
        {
            return;
        }
        include::core::replyJson(job, 200, directoryTree.toTreeJson());
    });

    worker.registerHandler("FILES_CREATE", [&](std::shared_ptr<include::core::RequestJob> job) {
        UserRecord* user = nullptr;
        if (!sessionManager.authorize(job, configManager.get(), include::proctoring::AccessLevel::APPROVED_MUTATE, &user))
        {
            return;
        }
        if (!job->payload.is_object() ||
            !job->payload.contains("name") || !job->payload.at("name").is_string())
        {
            include::core::replyError(job, 400, "VALIDATION_ERROR", "Field 'name' (string) is required");
            return;
        }

        int32_t parentId = 0;
        if (job->payload.contains("parent_id"))
        {
            if (!job->payload.at("parent_id").is_number_integer())
            {
                include::core::replyError(job, 400, "VALIDATION_ERROR", "Field 'parent_id' must be an integer");
                return;
            }
            const int64_t rawParentId = job->payload.at("parent_id").get<int64_t>();
            if (rawParentId < 0 || rawParentId > static_cast<int64_t>(std::numeric_limits<int32_t>::max()))
            {
                include::core::replyError(job, 404, "NOT_FOUND", "Parent folder not found");
                return;
            }
            parentId = static_cast<int32_t>(rawParentId);
        }

        bool isFolder = false;
        if (job->payload.contains("is_folder"))
        {
            if (!job->payload.at("is_folder").is_boolean())
            {
                include::core::replyError(job, 400, "VALIDATION_ERROR", "Field 'is_folder' must be a boolean");
                return;
            }
            isFolder = job->payload.at("is_folder").get<bool>();
        }

        std::string initialContent;
        if (job->payload.contains("initial_content"))
        {
            if (!job->payload.at("initial_content").is_string())
            {
                include::core::replyError(job, 400, "VALIDATION_ERROR", "Field 'initial_content' must be a string");
                return;
            }
            initialContent = job->payload.at("initial_content").get<std::string>();
        }

        const std::string name = job->payload.at("name").get<std::string>();
        const auto result = directoryTree.createEntry(parentId, name, isFolder, initialContent);
        if (!result.ok)
        {
            include::core::replyError(job, result.httpStatus, result.errorCode, result.errorMessage);
            return;
        }

        auditChain.appendEvent(include::storage::readFixedString(user->username, sizeof(user->username)),
                               "FILE_CREATED", result.fileJson.at("disk_rel_path").get_ref<const std::string&>());
        include::core::replyJson(job, result.httpStatus, nlohmann::json{
            {"ok", true},
            {"file", result.fileJson}
        });
    });

    worker.registerHandler("EDITOR_STATE", [&](std::shared_ptr<include::core::RequestJob> job) {
        if (!sessionManager.authorize(job, configManager.get(), include::proctoring::AccessLevel::APPROVED_READ))
        {
            return;
        }
        auto it = job->params.find("file_id");
        uint32_t fileId = 0;
        if (it == job->params.end() || !parseUint32String(it->second, fileId))
        {
            include::core::replyError(job, 400, "VALIDATION_ERROR", "Query parameter 'file_id' (uint32) is required");
            return;
        }
        const auto result = editorManager.getState(fileId, directoryTree);
        if (!result.ok)
        {
            include::core::replyError(job, result.httpStatus, result.errorCode, result.errorMessage);
            return;
        }
        nlohmann::json data = result.data;
        data["cursors"] = sessionManager.getActiveCursorsForFile(fileId);
        include::core::replyJson(job, 200, data);
    });

    worker.registerHandler("EDITOR_CURSOR", [&](std::shared_ptr<include::core::RequestJob> job) {
        sessionManager.handleCursor(job, configManager.get(), directoryTree);
    });

    worker.registerHandler("EDITOR_EDIT", [&](std::shared_ptr<include::core::RequestJob> job) {
        UserRecord* user = nullptr;
        if (!sessionManager.authorize(job, configManager.get(), include::proctoring::AccessLevel::APPROVED_MUTATE, &user))
        {
            return;
        }
        uint32_t fileId = 0;
        if (!parsePayloadFileId(job->payload, fileId))
        {
            include::core::replyError(job, 400, "VALIDATION_ERROR", "Field 'file_id' (uint32) is required");
            return;
        }
        const std::string username = include::storage::readFixedString(user->username, sizeof(user->username));
        const auto result = editorManager.applyEdit(fileId, username, job->payload, directoryTree);
        if (!result.ok)
        {
            include::core::replyError(job, result.httpStatus, result.errorCode, result.errorMessage);
            return;
        }
        include::core::replyJson(job, 200, result.data);
    });

    worker.registerHandler("EDITOR_UNDO", [&](std::shared_ptr<include::core::RequestJob> job) {
        UserRecord* user = nullptr;
        if (!sessionManager.authorize(job, configManager.get(), include::proctoring::AccessLevel::APPROVED_MUTATE, &user))
        {
            return;
        }
        uint32_t fileId = 0;
        if (!parsePayloadFileId(job->payload, fileId))
        {
            include::core::replyError(job, 400, "VALIDATION_ERROR", "Field 'file_id' (uint32) is required");
            return;
        }
        const std::string username = include::storage::readFixedString(user->username, sizeof(user->username));
        const auto result = editorManager.undoLastEdit(fileId, username, directoryTree);
        if (!result.ok)
        {
            include::core::replyError(job, result.httpStatus, result.errorCode, result.errorMessage);
            return;
        }
        include::core::replyJson(job, 200, result.data);
    });

    include::core::setupRoutes(server, queue);

    gServer.store(&server);
    std::signal(SIGINT, handleSignal);
    std::signal(SIGTERM, handleSignal);

    worker.start();
    std::cout << "Bismillah...\n";
    std::cout << "Data directory: " << std::filesystem::weakly_canonical(dataDir).string() << "\n";
    std::cout << "Backend listening on http://localhost:8080\n";
    server.listen("0.0.0.0", 8080);

    gServer.store(nullptr);
    worker.stop();
    return 0;
}
