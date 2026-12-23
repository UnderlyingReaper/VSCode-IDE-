#pragma once

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iostream>
#include <limits>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "common/binary_records.hpp"
#include "core/request_queue.hpp"
#include "editor/directory_tree.hpp"
#include "json.hpp"
#include "proctoring/audit_chain.hpp"
#include "proctoring/config_manager.hpp"
#include "proctoring/crypto_utils.hpp"
#include "storage/binary_manager.hpp"

namespace include::proctoring
{
    struct ActiveSession
    {
        std::string token;
        uint32_t user_id = 0;
        std::string username;
        uint8_t role = ROLE_STUDENT;
        uint64_t created_at_epoch = 0;
    };

    struct CursorState
    {
        uint32_t file_id = 0;
        std::string username;
        uint32_t row = 0;
        uint32_t col = 0;
        uint64_t updated_at_epoch = 0;
    };

    struct RateWindow
    {
        uint64_t window_start_epoch = 0;
        uint32_t action_count = 0;
    };

    enum class AccessLevel
    {
        ANY_AUTHENTICATED,
        APPROVED_READ,
        APPROVED_MUTATE,
        ADMIN_ONLY
    };

    class SessionManager
    {
        private:
        std::string filePath_;
        std::vector<UserRecord> users_;
        std::unordered_map<std::string, uint32_t> usernameToId_;
        std::unordered_map<std::string, ActiveSession> sessionsByToken_;
        std::unordered_map<uint32_t, std::string> activeTokenByUserId_;
        std::unordered_map<uint32_t, CursorState> cursorsByUserId_;
        std::unordered_map<uint32_t, RateWindow> rateWindowsByUserId_;
        std::unordered_map<std::string, RateWindow> authRateWindows_;
        AuditChain* auditChain_ = nullptr;
        std::function<void(const std::string&, const std::string&, const std::string&)> violationAlertCallback_;
        std::function<void(const UserRecord&)> userUpdatedCallback_;

        void logAudit(const std::string& actor, const std::string& eventType, const std::string& details)
        {
            if (auditChain_ != nullptr && !auditChain_->appendEvent(actor, eventType, details))
            {
                std::cerr << "[CodeForge] WARNING: Failed to append audit event: " << eventType << '\n';
            }
        }

        static uint64_t currentEpochSeconds()
        {
            const auto now = std::chrono::system_clock::now();
            return static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count());
        }

        static bool parseUint32Field(const nlohmann::json& payload, const char* field, uint32_t& out)
        {
            const auto it = payload.find(field);
            if (it == payload.end() || !it->is_number_integer()) return false;
            if (!it->is_number_unsigned() && it->get<int64_t>() < 0) return false;

            const auto value = it->get<uint64_t>();
            if (value > std::numeric_limits<uint32_t>::max()) return false;

            out = static_cast<uint32_t>(value);
            return true;
        }

        bool persistUserUpdate(uint32_t userId, const UserRecord& next)
        {
            if (!storage::updateRecordAt<UserRecord>(filePath_, userId, next)) return false;
            users_[userId] = next;
            return true;
        }

        bool enforceStudentSubnetPolicy(const std::shared_ptr<core::RequestJob>& job,
                                        UserRecord* user,
                                        const ConfigRecord& cfg)
        {
            if (user->role != ROLE_STUDENT || cfg.enforce_subnet_network_lock == 0) return true;

            const std::string reqIp = normalizeIp(job->clientIp);
            const std::string boundIp = storage::readFixedString(user->bound_ip, sizeof(user->bound_ip));
            if (isIpAllowed(reqIp, cfg) && (boundIp.empty() || reqIp == boundIp)) return true;

            const uint32_t uid = user->user_id;
            UserRecord next = *user;
            const bool alreadyLocked = (user->approval_status == STATUS_LOCKED_OUT || user->is_screen_locked != 0);
            next.approval_status = STATUS_LOCKED_OUT;
            next.is_screen_locked = 1;
            if (!alreadyLocked) ++next.violation_count;

            cursorsByUserId_.erase(uid);
            if (!persistUserUpdate(uid, next))
            {
                users_[uid] = next;
                std::cerr << "[CodeForge] WARNING: Failed to persist subnet lockout for user " << uid << '\n';
            }

            const char* message = "Client IP outside allowed subnet or changed mid-session";
            if (!alreadyLocked)
            {
                const std::string uname = storage::readFixedString(next.username, sizeof(next.username));
                logAudit(uname, "VIOLATION_SUBNET", message);
                if (violationAlertCallback_)
                {
                    violationAlertCallback_(uname, "SUBNET_MISMATCH", message);
                }
            }
            if (userUpdatedCallback_)
            {
                userUpdatedCallback_(next);
            }
            core::replyError(job, 403, "SUBNET_BLOCKED", message);
            return false;
        }

        template <typename Key>
        static bool checkRateLimitMap(std::unordered_map<Key, RateWindow>& windows,
                                      const Key& key,
                                      const ConfigRecord& cfg)
        {
            const uint64_t now = currentEpochSeconds();
            const uint32_t maxActions = std::max<uint32_t>(1, cfg.max_edits_per_window);
            const uint32_t windowSec = std::max<uint32_t>(1, cfg.rate_limit_window_sec);

            RateWindow& win = windows[key];
            if (win.window_start_epoch == 0 ||
                (now >= win.window_start_epoch && (now - win.window_start_epoch) >= windowSec))
            {
                win.window_start_epoch = now;
                win.action_count = 1;
                return true;
            }

            if (win.action_count >= maxActions)
            {
                return false;
            }

            ++win.action_count;
            return true;
        }

        std::string issueSessionToken(const UserRecord& user)
        {
            const uint32_t uid = user.user_id;
            auto oldIt = activeTokenByUserId_.find(uid);
            if (oldIt != activeTokenByUserId_.end())
            {
                sessionsByToken_.erase(oldIt->second);
                activeTokenByUserId_.erase(oldIt);
            }

            ActiveSession session;
            session.token = crypto::generateSessionToken();
            session.user_id = uid;
            session.username = storage::readFixedString(user.username, sizeof(user.username));
            session.role = user.role;
            session.created_at_epoch = currentEpochSeconds();

            activeTokenByUserId_[uid] = session.token;
            sessionsByToken_[session.token] = session;
            return session.token;
        }

        public:
        SessionManager() = default;

        void setAuditChain(AuditChain* chain) { auditChain_ = chain; }

        void setViolationAlertCallback(std::function<void(const std::string&, const std::string&, const std::string&)> cb)
        {
            violationAlertCallback_ = std::move(cb);
        }

        void setUserUpdatedCallback(std::function<void(const UserRecord&)> cb)
        {
            userUpdatedCallback_ = std::move(cb);
        }

        bool updateStudentStats(uint32_t userId, uint32_t passedTestsDelta, uint32_t linesCommittedDelta)
        {
            if (userId >= users_.size()) return false;
            if (users_[userId].role != ROLE_STUDENT) return false;

            UserRecord next = users_[userId];
            next.passed_tests += passedTestsDelta;
            next.lines_committed += linesCommittedDelta;
            if (!persistUserUpdate(userId, next)) return false;

            if (userUpdatedCallback_)
            {
                userUpdatedCallback_(next);
            }
            return true;
        }

        void init(const std::string& path)
        {
            filePath_ = path;
            users_ = storage::readAllRecords<UserRecord>(filePath_);
            usernameToId_.clear();
            sessionsByToken_.clear();
            activeTokenByUserId_.clear();
            cursorsByUserId_.clear();
            rateWindowsByUserId_.clear();
            authRateWindows_.clear();

            for (size_t i = 0; i < users_.size(); ++i)
            {
                const std::string uname = storage::readFixedString(users_[i].username, sizeof(users_[i].username));
                if (!uname.empty())
                {
                    usernameToId_[uname] = static_cast<uint32_t>(i);
                }
            }

            if (users_.empty())
            {
                const char* envPw = std::getenv("CODEFORGE_ADMIN_PASSWORD");
                std::string adminPassword;
                if (envPw && envPw[0] != '\0')
                {
                    adminPassword = envPw;
                }
                else
                {
                    adminPassword = "admin123";
                    std::cout << "[CodeForge] WARNING: Seeding default admin account 'admin' with dev password. "
                              << "Set CODEFORGE_ADMIN_PASSWORD in production.\n";
                }

                UserRecord admin{};
                std::memset(&admin, 0, sizeof(admin));
                admin.user_id = 0;
                storage::copyFixedString(admin.username, sizeof(admin.username), "admin");
                storage::copyFixedString(admin.password_hash,
                                         sizeof(admin.password_hash),
                                         crypto::hashPassword("admin", adminPassword));
                admin.role = ROLE_ADMIN;
                admin.approval_status = STATUS_APPROVED;
                admin.is_screen_locked = 0;
                admin.violation_count = 0;
                storage::copyFixedString(admin.bound_ip, sizeof(admin.bound_ip), "");
                admin.passed_tests = 0;
                admin.lines_committed = 0;

                storage::appendRecord<UserRecord>(filePath_, admin);
                users_.push_back(admin);
                usernameToId_["admin"] = 0;
            }

            storage::setPrivateFilePermissions(filePath_);
        }

        static std::string normalizeIp(const std::string& rawIp)
        {
            size_t start = 0;
            while (start < rawIp.size() && std::isspace(static_cast<unsigned char>(rawIp[start])))
                ++start;
            size_t end = rawIp.size();
            while (end > start && std::isspace(static_cast<unsigned char>(rawIp[end - 1])))
                --end;

            std::string ip = rawIp.substr(start, end - start);
            if (ip.size() >= 7)
            {
                std::string prefix = ip.substr(0, 7);
                for (char& ch : prefix)
                    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (prefix == "::ffff:")
                    ip = ip.substr(7);
            }
            if (ip == "::1")
            {
                ip = "127.0.0.1";
            }
            return ip;
        }

        static bool isIpAllowed(const std::string& rawIp, const ConfigRecord& cfg)
        {
            if (cfg.enforce_subnet_network_lock == 0) return true;
            const std::string prefix =
                storage::readFixedString(cfg.allowed_subnet_prefix, sizeof(cfg.allowed_subnet_prefix));
            if (prefix.empty()) return true;
            const std::string ip = normalizeIp(rawIp);
            return ip.rfind(prefix, 0) == 0;
        }

        static bool isValidUsername(const std::string& username)
        {
            if (username.empty() || username.size() >= sizeof(UserRecord::username)) return false;
            for (unsigned char ch : username)
            {
                const bool ok = std::isalnum(ch) || ch == '_' || ch == '.' || ch == '-';
                if (!ok) return false;
            }
            return true;
        }

        static std::string approvalStatusToString(uint8_t status)
        {
            switch (status)
            {
                case STATUS_PENDING_APPROVAL: return "PENDING_APPROVAL";
                case STATUS_APPROVED:         return "APPROVED";
                case STATUS_LOCKED_OUT:       return "LOCKED_OUT";
                default:                      return "UNKNOWN";
            }
        }

        static nlohmann::json userToPublicJson(const UserRecord& u)
        {
            const uint32_t userId = u.user_id;
            const uint32_t violationCount = u.violation_count;
            const uint32_t passedTests = u.passed_tests;
            const uint32_t linesCommitted = u.lines_committed;
            const std::string uname = storage::readFixedString(u.username, sizeof(u.username));

            return nlohmann::json{
                {"user_id", userId},
                {"username", uname},
                {"role", u.role == ROLE_ADMIN ? "admin" : "student"},
                {"approval_status", approvalStatusToString(u.approval_status)},
                {"is_screen_locked", u.is_screen_locked != 0},
                {"violation_count", violationCount},
                {"passed_tests", passedTests},
                {"lines_committed", linesCommitted}
            };
        }

        bool checkUserRateLimit(uint32_t userId, const ConfigRecord& cfg)
        {
            return checkRateLimitMap(rateWindowsByUserId_, userId, cfg);
        }

        bool checkAuthRateLimit(const std::string& key, const ConfigRecord& cfg)
        {
            return checkRateLimitMap(authRateWindows_, key, cfg);
        }

        UserRecord* authenticate(const std::string& token)
        {
            if (token.empty()) return nullptr;
            auto it = sessionsByToken_.find(token);
            if (it == sessionsByToken_.end()) return nullptr;
            const uint32_t uid = it->second.user_id;
            if (uid >= users_.size()) return nullptr;
            return &users_[uid];
        }

        const UserRecord* findUserById(uint32_t userId) const
        {
            if (userId >= users_.size()) return nullptr;
            return &users_[userId];
        }

        const std::vector<UserRecord>& getAllUsers() const { return users_; }

        bool authorize(const std::shared_ptr<core::RequestJob>& job,
                       const ConfigRecord& cfg,
                       AccessLevel level,
                       UserRecord** outUser = nullptr)
        {
            UserRecord* user = authenticate(job->authToken);
            if (!user)
            {
                core::replyError(job, 401, "UNAUTHORIZED", "Missing or invalid session token");
                return false;
            }
            if (!enforceStudentSubnetPolicy(job, user, cfg)) return false;

            if (level == AccessLevel::ADMIN_ONLY)
            {
                if (user->role != ROLE_ADMIN)
                {
                    core::replyError(job, 403, "FORBIDDEN_ROLE", "Admin privileges required");
                    return false;
                }
                if (outUser) *outUser = user;
                return true;
            }

            if (level == AccessLevel::ANY_AUTHENTICATED)
            {
                if (outUser) *outUser = user;
                return true;
            }

            if (user->role == ROLE_STUDENT)
            {
                if (user->approval_status == STATUS_LOCKED_OUT || user->is_screen_locked != 0)
                {
                    core::replyError(job, 403, "LOCKED_OUT", "Exam session is locked due to a proctoring violation");
                    return false;
                }

                if (user->approval_status == STATUS_PENDING_APPROVAL)
                {
                    core::replyError(job, 403, "PENDING_APPROVAL", "Account is waiting for TA approval");
                    return false;
                }

                if (level == AccessLevel::APPROVED_MUTATE)
                {
                    if (cfg.workspace_lock_readonly != 0)
                    {
                        core::replyError(job, 403, "WORKSPACE_READONLY", "Workspace is frozen in read-only exam mode");
                        return false;
                    }

                    const uint32_t uid = user->user_id;
                    if (!checkUserRateLimit(uid, cfg))
                    {
                        core::replyError(job, 429, "RATE_LIMITED", "Action rate limit exceeded");
                        return false;
                    }
                }
            }

            if (outUser) *outUser = user;
            return true;
        }

        void handleViolation(const std::shared_ptr<core::RequestJob>& job, const ConfigRecord& cfg)
        {
            UserRecord* user = nullptr;
            if (!authorize(job, cfg, AccessLevel::ANY_AUTHENTICATED, &user)) return;

            const auto& payload = job->payload;
            if (!payload.is_object() || !payload.contains("reason") || !payload.at("reason").is_string())
            {
                core::replyError(job, 400, "VALIDATION_ERROR", "Field 'reason' must be a string");
                return;
            }

            const auto& reason = payload.at("reason").get_ref<const std::string&>();
            const char* eventType;
            if (reason == "TAB_SWITCH" || reason == "WINDOW_BLUR") eventType = "VIOLATION_TAB";
            else if (reason == "FULLSCREEN_EXIT") eventType = "VIOLATION_FULLSCREEN";
            else if (reason == "SUBNET_MISMATCH") eventType = "VIOLATION_SUBNET";
            else if (reason == "OTHER") eventType = "VIOLATION_OTHER";
            else
            {
                core::replyError(job, 400, "VALIDATION_ERROR", "Unknown violation reason");
                return;
            }

            uint32_t fileId = 0;
            if (payload.contains("file_id") && !parseUint32Field(payload, "file_id", fileId))
            {
                core::replyError(job, 400, "VALIDATION_ERROR", "Field 'file_id' must be a uint32");
                return;
            }

            UserRecord next = *user;
            if (next.role == ROLE_STUDENT)
            {
                const uint32_t uid = next.user_id;
                ++next.violation_count;
                if (cfg.strict_screen_lock_mode != 0)
                {
                    next.approval_status = STATUS_LOCKED_OUT;
                    next.is_screen_locked = 1;
                }

                if (!persistUserUpdate(uid, next))
                {
                    core::replyError(job, 500, "INTERNAL_ERROR", "Failed to persist violation");
                    return;
                }

                if (next.approval_status == STATUS_LOCKED_OUT || next.is_screen_locked != 0)
                    cursorsByUserId_.erase(uid);

                const std::string uname = storage::readFixedString(next.username, sizeof(next.username));
                logAudit(uname, eventType, reason);
                if (violationAlertCallback_)
                {
                    std::string detail = "Student violation (" + reason + ")";
                    if (payload.contains("file_id"))
                    {
                        detail += " on file_id " + std::to_string(fileId);
                    }
                    violationAlertCallback_(uname, reason, detail);
                }
                if (userUpdatedCallback_)
                {
                    userUpdatedCallback_(next);
                }
            }

            const uint32_t violationCount = next.violation_count;
            core::replyJson(job, 200, nlohmann::json{
                {"ok", true},
                {"approval_status", approvalStatusToString(next.approval_status)},
                {"is_screen_locked", next.is_screen_locked != 0},
                {"violation_count", violationCount}
            });
        }

        void handleAdminUserAction(const std::shared_ptr<core::RequestJob>& job, const ConfigRecord& cfg)
        {
            UserRecord* admin = nullptr;
            if (!authorize(job, cfg, AccessLevel::ADMIN_ONLY, &admin)) return;

            const auto& payload = job->payload;
            uint32_t userId = 0;
            if (!parseUint32Field(payload, "user_id", userId) ||
                !payload.contains("action") || !payload.at("action").is_string())
            {
                core::replyError(job, 400, "VALIDATION_ERROR", "Fields 'user_id' (uint32) and 'action' (string) are required");
                return;
            }

            const auto& action = payload.at("action").get_ref<const std::string&>();
            const char* eventType;
            if (action == "APPROVE") eventType = "USER_APPROVED";
            else if (action == "LOCK") eventType = "USER_LOCKED";
            else if (action == "UNLOCK") eventType = "USER_UNLOCKED";
            else
            {
                core::replyError(job, 400, "VALIDATION_ERROR", "Unknown user action");
                return;
            }

            const UserRecord* user = findUserById(userId);
            if (!user)
            {
                core::replyError(job, 404, "NOT_FOUND", "User not found");
                return;
            }
            if (user->role == ROLE_ADMIN)
            {
                core::replyError(job, 400, "VALIDATION_ERROR", "Cannot modify an admin account");
                return;
            }
            if (action == "APPROVE" && (user->approval_status == STATUS_LOCKED_OUT || user->is_screen_locked != 0))
            {
                core::replyError(job, 400, "VALIDATION_ERROR", "Locked students must be unlocked with 'UNLOCK'");
                return;
            }

            UserRecord next = *user;
            const bool lock = action == "LOCK";
            next.approval_status = lock ? STATUS_LOCKED_OUT : STATUS_APPROVED;
            next.is_screen_locked = lock ? 1 : 0;
            if (!persistUserUpdate(userId, next))
            {
                core::replyError(job, 500, "INTERNAL_ERROR", "Failed to persist user action");
                return;
            }

            if (lock) cursorsByUserId_.erase(userId);
            logAudit(storage::readFixedString(admin->username, sizeof(admin->username)), eventType,
                     "Student " + storage::readFixedString(next.username, sizeof(next.username)));
            core::replyJson(job, 200, nlohmann::json{{"ok", true}, {"user", userToPublicJson(next)}});
        }

        void handleCursor(const std::shared_ptr<core::RequestJob>& job,
                          const ConfigRecord& cfg,
                          const editor::DirectoryTree& directoryTree)
        {
            UserRecord* user = nullptr;
            if (!authorize(job, cfg, AccessLevel::APPROVED_READ, &user)) return;

            uint32_t fileId = 0;
            uint32_t row = 0;
            uint32_t col = 0;
            if (!parseUint32Field(job->payload, "file_id", fileId) ||
                !parseUint32Field(job->payload, "row", row) ||
                !parseUint32Field(job->payload, "col", col))
            {
                core::replyError(job, 400, "VALIDATION_ERROR", "Fields 'file_id', 'row', and 'col' must be uint32 integers");
                return;
            }

            const FileRecord* file = directoryTree.findRecord(fileId);
            if (!file || file->is_folder != 0)
            {
                core::replyError(job, 404, "NOT_FOUND", "File not found");
                return;
            }

            const uint32_t uid = user->user_id;
            const std::string username = storage::readFixedString(user->username, sizeof(user->username));
            cursorsByUserId_[uid] = CursorState{fileId, username, row, col, currentEpochSeconds()};
            core::replyJson(job, 200, nlohmann::json{{"ok", true}});
        }

        nlohmann::json getActiveCursorsForFile(uint32_t fileId, uint64_t staleAfterSec = 30) const
        {
            const uint64_t now = currentEpochSeconds();
            std::vector<const CursorState*> active;
            for (const auto& [uid, cursor] : cursorsByUserId_)
            {
                if (cursor.file_id != fileId || activeTokenByUserId_.find(uid) == activeTokenByUserId_.end())
                    continue;

                const UserRecord* user = findUserById(uid);
                if (!user || user->approval_status == STATUS_LOCKED_OUT || user->is_screen_locked != 0)
                    continue;

                if (staleAfterSec > 0 && now > cursor.updated_at_epoch && now - cursor.updated_at_epoch > staleAfterSec)
                    continue;

                active.push_back(&cursor);
            }

            std::sort(active.begin(), active.end(), [](const CursorState* lhs, const CursorState* rhs) {
                return lhs->username < rhs->username;
            });

            nlohmann::json cursors = nlohmann::json::array();
            for (const CursorState* cursor : active)
            {
                cursors.push_back({
                    {"username", cursor->username},
                    {"row", cursor->row},
                    {"col", cursor->col},
                    {"updated_at_epoch", cursor->updated_at_epoch}
                });
            }
            return cursors;
        }

        void handleRegister(const std::shared_ptr<core::RequestJob>& job, const ConfigRecord& cfg)
        {
            if (!job->payload.is_object() ||
                !job->payload.contains("username") || !job->payload.at("username").is_string() ||
                !job->payload.contains("password") || !job->payload.at("password").is_string())
            {
                core::replyError(job, 400, "VALIDATION_ERROR", "Fields 'username' and 'password' are required strings");
                return;
            }

            const std::string username = job->payload.at("username").get<std::string>();
            const std::string password = job->payload.at("password").get<std::string>();

            if (!isValidUsername(username))
            {
                core::replyError(job,
                                 400,
                                 "VALIDATION_ERROR",
                                 "Username must be 1-31 chars using letters, digits, '_', '.', or '-'");
                return;
            }

            if (password.empty() || password.size() > 128)
            {
                core::replyError(job, 400, "VALIDATION_ERROR", "Password must be 1-128 characters");
                return;
            }

            const std::string clientIp = normalizeIp(job->clientIp);
            if (!checkAuthRateLimit("register:" + clientIp, cfg))
            {
                core::replyError(job, 429, "RATE_LIMITED", "Too many registration attempts");
                return;
            }

            if (!isIpAllowed(clientIp, cfg))
            {
                logAudit(username, "VIOLATION_SUBNET", "Registration denied outside allowed exam subnet");
                core::replyError(job, 403, "SUBNET_BLOCKED", "Registration denied outside allowed exam subnet");
                return;
            }

            if (usernameToId_.find(username) != usernameToId_.end())
            {
                core::replyError(job, 409, "CONFLICT", "Username already exists");
                return;
            }

            UserRecord rec{};
            std::memset(&rec, 0, sizeof(rec));
            rec.user_id = static_cast<uint32_t>(users_.size());
            storage::copyFixedString(rec.username, sizeof(rec.username), username);
            storage::copyFixedString(rec.password_hash,
                                     sizeof(rec.password_hash),
                                     crypto::hashPassword(username, password));
            // Public registration ALWAYS forces ROLE_STUDENT regardless of client payload.
            rec.role = ROLE_STUDENT;
            rec.approval_status = (cfg.require_admin_approval != 0) ? STATUS_PENDING_APPROVAL : STATUS_APPROVED;
            rec.is_screen_locked = 0;
            rec.violation_count = 0;
            storage::copyFixedString(rec.bound_ip, sizeof(rec.bound_ip), clientIp);
            rec.passed_tests = 0;
            rec.lines_committed = 0;

            const uint32_t storedIdx = storage::appendRecord<UserRecord>(filePath_, rec);
            users_.push_back(rec);
            usernameToId_[username] = storedIdx;

            const std::string token = issueSessionToken(rec);
            if (userUpdatedCallback_)
            {
                userUpdatedCallback_(rec);
            }
            logAudit(username, "AUTH_REGISTER", "Student account registered");
            core::replyJson(job, 201, nlohmann::json{
                {"ok", true},
                {"token", token},
                {"user", userToPublicJson(rec)}
            });
        }

        void handleLogin(const std::shared_ptr<core::RequestJob>& job, const ConfigRecord& cfg)
        {
            if (!job->payload.is_object() ||
                !job->payload.contains("username") || !job->payload.at("username").is_string() ||
                !job->payload.contains("password") || !job->payload.at("password").is_string())
            {
                core::replyError(job, 400, "VALIDATION_ERROR", "Fields 'username' and 'password' are required strings");
                return;
            }

            const std::string username = job->payload.at("username").get<std::string>();
            const std::string password = job->payload.at("password").get<std::string>();
            if (username.empty() || password.empty())
            {
                core::replyError(job, 400, "VALIDATION_ERROR", "Username and password cannot be empty");
                return;
            }

            const std::string clientIp = normalizeIp(job->clientIp);
            auto userIt = usernameToId_.find(username);
            const bool isAdminAccount = (userIt != usernameToId_.end() && users_[userIt->second].role == ROLE_ADMIN);

            if (!isAdminAccount && !checkAuthRateLimit("login:" + clientIp + ":" + username, cfg))
            {
                core::replyError(job, 429, "RATE_LIMITED", "Too many login attempts");
                return;
            }

            if (userIt == usernameToId_.end())
            {
                core::replyError(job, 401, "UNAUTHORIZED", "Invalid username or password");
                return;
            }

            UserRecord& user = users_[userIt->second];
            const std::string storedHash =
                storage::readFixedString(user.password_hash, sizeof(user.password_hash));
            if (!crypto::verifyPassword(username, password, storedHash))
            {
                core::replyError(job, 401, "UNAUTHORIZED", "Invalid username or password");
                return;
            }

            if (user.role == ROLE_STUDENT)
            {
                if (!isIpAllowed(clientIp, cfg))
                {
                    logAudit(username, "VIOLATION_SUBNET", "Login denied outside allowed exam subnet");
                    core::replyError(job, 403, "SUBNET_BLOCKED", "Login denied outside allowed exam subnet");
                    return;
                }

                storage::copyFixedString(user.bound_ip, sizeof(user.bound_ip), clientIp);
                const uint32_t uid = user.user_id;
                storage::updateRecordAt<UserRecord>(filePath_, uid, user);
            }

            const std::string token = issueSessionToken(user);
            logAudit(username, "AUTH_LOGIN", "Session started");
            core::replyJson(job, 200, nlohmann::json{
                {"ok", true},
                {"token", token},
                {"user", userToPublicJson(user)}
            });
        }

        void handleLogout(const std::shared_ptr<core::RequestJob>& job)
        {
            UserRecord* user = authenticate(job->authToken);
            if (!user)
            {
                core::replyError(job, 401, "UNAUTHORIZED", "Missing or invalid session token");
                return;
            }

            const uint32_t uid = user->user_id;
            sessionsByToken_.erase(job->authToken);
            activeTokenByUserId_.erase(uid);
            cursorsByUserId_.erase(uid);

            logAudit(storage::readFixedString(user->username, sizeof(user->username)), "AUTH_LOGOUT", "Session ended");
            core::replyJson(job, 200, nlohmann::json{{"ok", true}});
        }

        void handleMe(const std::shared_ptr<core::RequestJob>& job, const ConfigManager& configManager)
        {
            UserRecord* user = authenticate(job->authToken);
            if (!user)
            {
                core::replyError(job, 401, "UNAUTHORIZED", "Missing or invalid session token");
                return;
            }
            if (!enforceStudentSubnetPolicy(job, user, configManager.get())) return;

            core::replyJson(job, 200, nlohmann::json{
                {"ok", true},
                {"user", userToPublicJson(*user)},
                {"policy", configManager.toStudentPolicyJson()}
            });
        }
    };
}
