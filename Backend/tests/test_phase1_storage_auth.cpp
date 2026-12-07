#include <cassert>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "common/binary_records.hpp"
#include "core/request_queue.hpp"
#include "core/worker_engine.hpp"
#include "json.hpp"
#include "proctoring/config_manager.hpp"
#include "proctoring/crypto_utils.hpp"
#include "proctoring/session_manager.hpp"
#include "storage/binary_manager.hpp"

namespace fs = std::filesystem;

namespace
{
    struct TempDirGuard
    {
        fs::path path;
        explicit TempDirGuard(const std::string& name)
            : path(fs::temp_directory_path() / name)
        {
            std::error_code ec;
            fs::remove_all(path, ec);
            fs::create_directories(path);
        }
        ~TempDirGuard()
        {
            std::error_code ec;
            fs::remove_all(path, ec);
        }
    };

    std::shared_ptr<include::core::RequestJob> makeJob(const std::string& action,
                                                       const nlohmann::json& payload = nlohmann::json::object(),
                                                       const std::string& ip = "127.0.0.1",
                                                       const std::string& token = "")
    {
        auto job = std::make_shared<include::core::RequestJob>();
        job->action = action;
        job->payload = payload;
        job->clientIp = ip;
        job->authToken = token;
        return job;
    }

    nlohmann::json readReply(const std::shared_ptr<include::core::RequestJob>& job)
    {
        std::string raw = job->responseBox.get_future().get();
        return nlohmann::json::parse(raw);
    }

    void testStorageEngine(const fs::path& dir)
    {
        const std::string binPath = (dir / "users_test.bin").string();

        const CFRGHeader hdr0 = include::storage::initOrLoadHeader(binPath);
        assert(std::memcmp(hdr0.magic, "CFRG", 4) == 0);
        assert(hdr0.version == 1);
        assert(hdr0.record_count == 0);
        assert(fs::file_size(binPath) == 12);

        UserRecord u0{};
        u0.user_id = 0;
        include::storage::copyFixedString(u0.username, sizeof(u0.username), "alice");
        u0.role = ROLE_STUDENT;
        u0.approval_status = STATUS_PENDING_APPROVAL;

        UserRecord u1{};
        u1.user_id = 1;
        include::storage::copyFixedString(u1.username, sizeof(u1.username), "bob");
        u1.role = ROLE_STUDENT;
        u1.approval_status = STATUS_APPROVED;

        assert(include::storage::appendRecord<UserRecord>(binPath, u0) == 0);
        assert(include::storage::appendRecord<UserRecord>(binPath, u1) == 1);
        assert(fs::file_size(binPath) == 12 + 2 * sizeof(UserRecord));

        // Update record #0 in-place without truncating record #1.
        u0.approval_status = STATUS_LOCKED_OUT;
        u0.violation_count = 3;
        assert(include::storage::updateRecordAt<UserRecord>(binPath, 0, u0));
        assert(fs::file_size(binPath) == 12 + 2 * sizeof(UserRecord));

        UserRecord r0{};
        UserRecord r1{};
        assert(include::storage::readRecordAt<UserRecord>(binPath, 0, r0));
        assert(include::storage::readRecordAt<UserRecord>(binPath, 1, r1));
        assert(!include::storage::readRecordAt<UserRecord>(binPath, 2, r0));
        assert(r0.approval_status == STATUS_LOCKED_OUT);
        assert(r0.violation_count == 3);
        assert(include::storage::readFixedString(r1.username, sizeof(r1.username)) == "bob");

        const auto all = include::storage::readAllRecords<UserRecord>(binPath);
        assert(all.size() == 2);

        // Verify AuditRecord append/read at exact 390-byte stride.
        const std::string auditPath = (dir / "audit_test.bin").string();
        AuditRecord a0{};
        a0.event_id = 0;
        include::storage::copyFixedString(a0.actor, sizeof(a0.actor), "SYSTEM");
        assert(include::storage::appendRecord<AuditRecord>(auditPath, a0) == 0);
        assert(fs::file_size(auditPath) == 12 + 390);

        // Corrupt magic rejection
        const std::string corruptPath = (dir / "corrupt.bin").string();
        {
            std::ofstream out(corruptPath, std::ios::binary | std::ios::trunc);
            const char bad[12] = {'B', 'A', 'D', '!', 1, 0, 0, 0, 0, 0, 0, 0};
            out.write(bad, sizeof(bad));
        }
        bool threw = false;
        try
        {
            include::storage::initOrLoadHeader(corruptPath);
        }
        catch (const std::runtime_error&)
        {
            threw = true;
        }
        assert(threw);
    }

    void testCryptoUtils()
    {
        // NIST FIPS 180-4 SHA-256 test vectors
        assert(include::proctoring::crypto::sha256Hex("") ==
               "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
        assert(include::proctoring::crypto::sha256Hex("abc") ==
               "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

        const std::string h1 = include::proctoring::crypto::hashPassword("BSCS25079", "myPass123");
        const std::string h2 = include::proctoring::crypto::hashPassword("BSCS25079", "myPass123");
        assert(h1.size() == 64);
        assert(h2.size() == 64);
        assert(h1 != h2); // Distinct random salts
        assert(include::proctoring::crypto::verifyPassword("BSCS25079", "myPass123", h1));
        assert(!include::proctoring::crypto::verifyPassword("BSCS25079", "wrongPass", h1));
        assert(!include::proctoring::crypto::verifyPassword("otherUser", "myPass123", h1));

        const std::string t1 = include::proctoring::crypto::generateSessionToken();
        const std::string t2 = include::proctoring::crypto::generateSessionToken();
        assert(t1.rfind("tok_", 0) == 0);
        assert(t1.size() == 68);
        assert(t1 != t2);
    }

    void testConfigManager(const fs::path& dir)
    {
        const std::string cfgPath = (dir / "config.bin").string();
        {
            include::proctoring::ConfigManager cfg;
            cfg.init(cfgPath);

            const auto pub0 = cfg.toPublicJson();
            assert(pub0.at("require_admin_approval") == true);
            assert(pub0.at("max_edits_per_window") == 60);
            assert(pub0.at("allowed_subnet_prefix") == "127.0.0.");
            assert(pub0.at("has_github_pat") == false);
            assert(!pub0.contains("github_pat"));

            std::string err;
            assert(!cfg.applyUpdate(nlohmann::json{{"max_edits_per_window", 0}}, err));
            assert(!err.empty());

            assert(cfg.applyUpdate(nlohmann::json{
                {"max_edits_per_window", 3},
                {"github_repo_slug", "UnderlyingReaper/VSCode-IDE-"},
                {"github_pat", "ghp_secret_test_token_123"}
            }, err));

            const auto pub1 = cfg.toPublicJson();
            assert(pub1.at("max_edits_per_window") == 3);
            assert(pub1.at("has_github_pat") == true);
            assert(!pub1.contains("github_pat"));

            // Omitting github_pat preserves the stored PAT
            assert(cfg.applyUpdate(nlohmann::json{{"workspace_lock_readonly", true}}, err));
            assert(cfg.toPublicJson().at("has_github_pat") == true);
            assert(cfg.toPublicJson().at("workspace_lock_readonly") == true);
        }

        // Reload from disk in a fresh ConfigManager
        include::proctoring::ConfigManager reloaded;
        reloaded.init(cfgPath);
        const auto pubReloaded = reloaded.toPublicJson();
        assert(pubReloaded.at("max_edits_per_window") == 3);
        assert(pubReloaded.at("workspace_lock_readonly") == true);
        assert(pubReloaded.at("github_repo_slug") == "UnderlyingReaper/VSCode-IDE-");
        assert(pubReloaded.at("has_github_pat") == true);
    }

    void testSessionManager(const fs::path& dir)
    {
        const std::string cfgPath = (dir / "session_cfg.bin").string();
        const std::string usersPath = (dir / "users.bin").string();

        include::proctoring::ConfigManager cfgMgr;
        cfgMgr.init(cfgPath);

        std::string studentToken1;
        {
            include::proctoring::SessionManager sm;
            sm.init(usersPath);

            // Admin seeded at user_id 0
            assert(sm.getAllUsers().size() == 1);
            assert(sm.getAllUsers()[0].role == ROLE_ADMIN);

            // Register student attempting role escalation -> forced to ROLE_STUDENT
            auto regJob = makeJob("AUTH_REGISTER",
                                  nlohmann::json{{"username", "BSCS25079"}, {"password", "pass123"}, {"role", "admin"}},
                                  "::ffff:127.0.0.1");
            sm.handleRegister(regJob, cfgMgr.get());
            const auto regRes = readReply(regJob);
            assert(regJob->httpStatus == 201);
            assert(regRes.at("ok") == true);
            assert(regRes.at("user").at("role") == "student");
            assert(regRes.at("user").at("approval_status") == "PENDING_APPROVAL");
            studentToken1 = regRes.at("token").get<std::string>();

            // Outside subnet rejected when enforce_subnet_network_lock == true
            auto badNetJob = makeJob("AUTH_REGISTER",
                                     nlohmann::json{{"username", "outsider"}, {"password", "pass123"}},
                                     "10.0.0.5");
            sm.handleRegister(badNetJob, cfgMgr.get());
            assert(badNetJob->httpStatus == 403);
            assert(readReply(badNetJob).at("code") == "SUBNET_BLOCKED");

            // Admin check denied for student
            auto adminCheck = makeJob("ADMIN_CONFIG_GET", nlohmann::json::object(), "127.0.0.1", studentToken1);
            assert(!sm.authorize(adminCheck, cfgMgr.get(), include::proctoring::AccessLevel::ADMIN_ONLY));
            assert(adminCheck->httpStatus == 403);
            assert(readReply(adminCheck).at("code") == "FORBIDDEN_ROLE");

            // Student /api/auth/me works even while PENDING_APPROVAL
            auto meJob = makeJob("AUTH_ME", nlohmann::json::object(), "127.0.0.1", studentToken1);
            sm.handleMe(meJob, cfgMgr);
            assert(meJob->httpStatus == 200);
            assert(readReply(meJob).at("user").at("username") == "BSCS25079");

            // New login revokes old token
            auto loginJob = makeJob("AUTH_LOGIN",
                                    nlohmann::json{{"username", "BSCS25079"}, {"password", "pass123"}},
                                    "::ffff:127.0.0.1");
            sm.handleLogin(loginJob, cfgMgr.get());
            assert(loginJob->httpStatus == 200);
            const std::string studentToken2 = readReply(loginJob).at("token").get<std::string>();
            assert(studentToken2 != studentToken1);
            assert(sm.authenticate(studentToken1) == nullptr);
            assert(sm.authenticate(studentToken2) != nullptr);

            // Logout invalidates active token
            auto logoutJob = makeJob("AUTH_LOGOUT", nlohmann::json::object(), "127.0.0.1", studentToken2);
            sm.handleLogout(logoutJob);
            assert(logoutJob->httpStatus == 200);
            assert(sm.authenticate(studentToken2) == nullptr);

            // Rate limit check at max_edits_per_window = 3
            std::string err;
            assert(cfgMgr.applyUpdate(nlohmann::json{{"max_edits_per_window", 3}, {"rate_limit_window_sec", 60}}, err));
            for (int i = 0; i < 3; ++i)
            {
                assert(sm.checkUserRateLimit(1, cfgMgr.get()));
            }
            assert(!sm.checkUserRateLimit(1, cfgMgr.get()));
        }

        // Reload SessionManager from users.bin and verify persistence across restart
        include::proctoring::SessionManager reloadedSm;
        reloadedSm.init(usersPath);
        assert(reloadedSm.getAllUsers().size() == 2);

        auto loginAfterRestart = makeJob("AUTH_LOGIN",
                                         nlohmann::json{{"username", "BSCS25079"}, {"password", "pass123"}},
                                         "127.0.0.1");
        reloadedSm.handleLogin(loginAfterRestart, cfgMgr.get());
        assert(loginAfterRestart->httpStatus == 200);
        assert(readReply(loginAfterRestart).at("user").at("username") == "BSCS25079");

        // Admin login succeeds with default admin123
        auto adminLogin = makeJob("AUTH_LOGIN",
                                  nlohmann::json{{"username", "admin"}, {"password", "admin123"}},
                                  "192.168.50.99");
        reloadedSm.handleLogin(adminLogin, cfgMgr.get());
        assert(adminLogin->httpStatus == 200);
        assert(readReply(adminLogin).at("user").at("role") == "admin");
    }

    void testQueueAndWorkerSafety()
    {
        // Bounded RequestQueue check
        include::core::RequestQueue boundedQueue(2);
        auto j1 = makeJob("PING");
        auto j2 = makeJob("PING");
        auto j3 = makeJob("PING");
        assert(boundedQueue.tryPush(j1) == include::core::RequestQueue::PushStatus::OK);
        assert(boundedQueue.tryPush(j2) == include::core::RequestQueue::PushStatus::OK);
        assert(boundedQueue.tryPush(j3) == include::core::RequestQueue::PushStatus::FULL);
        boundedQueue.shutdown();
        assert(boundedQueue.tryPush(j3) == include::core::RequestQueue::PushStatus::STOPPED);

        // WorkerEngine exception & responded guard safety
        include::core::RequestQueue queue;
        include::core::WorkerEngine worker(queue);

        worker.registerHandler("THROW_BEFORE_REPLY", [](std::shared_ptr<include::core::RequestJob>) {
            throw std::runtime_error("boom before reply");
        });
        worker.registerHandler("THROW_AFTER_REPLY", [](std::shared_ptr<include::core::RequestJob> job) {
            include::core::replyJson(job, 200, nlohmann::json{{"ok", true}});
            throw std::runtime_error("boom after reply");
        });
        worker.registerHandler("THROW_UNKNOWN", [](std::shared_ptr<include::core::RequestJob>) {
            throw 42;
        });
        worker.registerHandler("FORGOT_REPLY", [](std::shared_ptr<include::core::RequestJob>) {});

        worker.start();

        auto a = makeJob("THROW_BEFORE_REPLY");
        auto b = makeJob("THROW_AFTER_REPLY");
        auto c = makeJob("THROW_UNKNOWN");
        auto d = makeJob("FORGOT_REPLY");
        auto e = makeJob("DOES_NOT_EXIST");

        assert(queue.push(a));
        assert(queue.push(b));
        assert(queue.push(c));
        assert(queue.push(d));
        assert(queue.push(e));

        assert(readReply(a).at("code") == "INTERNAL_ERROR" && a->httpStatus == 500);
        assert(readReply(b).at("ok") == true && b->httpStatus == 200);
        assert(readReply(c).at("code") == "INTERNAL_ERROR" && c->httpStatus == 500);
        assert(readReply(d).at("code") == "INTERNAL_ERROR" && d->httpStatus == 500);
        assert(readReply(e).at("code") == "NOT_FOUND" && e->httpStatus == 404);

        worker.stop();
    }
}

int main()
{
    TempDirGuard tmp("codeforge_phase1_unit_tests");
    testStorageEngine(tmp.path);
    testCryptoUtils();
    testConfigManager(tmp.path);
    testSessionManager(tmp.path);
    testQueueAndWorkerSafety();

    std::cout << "All Phase 1 storage, crypto, config, auth, and worker tests PASSED.\n";
    return 0;
}
