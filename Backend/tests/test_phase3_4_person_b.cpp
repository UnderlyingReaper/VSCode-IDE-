#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

#include "core/http_routes.hpp"
#include "core/worker_handlers.hpp"

namespace fs = std::filesystem;
namespace core = include::core;
namespace editor = include::editor;
namespace issues = include::issues;
namespace proctoring = include::proctoring;
namespace storage = include::storage;

namespace
{
    using nlohmann::json;

    #define CHECK(condition) do { \
        if (!(condition)) throw std::runtime_error("Line " + std::to_string(__LINE__) + ": " #condition); \
    } while (false)

    constexpr char loopback[] = "127.0.0.1";
    constexpr char adminPassword[] = "phase34-test-admin-password";
    constexpr char studentPassword[] = "phase34-test-student-password";

    struct TempDir
    {
        fs::path path;

        TempDir()
        {
#ifdef _WIN32
            const auto pid = _getpid();
#else
            const auto pid = getpid();
#endif
            path = fs::temp_directory_path() / ("codeforge_phase34_test_" + std::to_string(pid));
            fs::remove_all(path);
            fs::create_directories(path);
        }

        ~TempDir()
        {
            std::error_code error;
            fs::remove_all(path, error);
        }
    };

    void setTestAdminPassword()
    {
#ifdef _WIN32
        CHECK(_putenv_s("CODEFORGE_ADMIN_PASSWORD", adminPassword) == 0);
#else
        CHECK(setenv("CODEFORGE_ADMIN_PASSWORD", adminPassword, 1) == 0);
#endif
    }

    struct Reply
    {
        std::string request;
        int status = 0;
        json body;

        json expect(int expectedStatus, const std::string& expectedCode = "") const
        {
            const auto code = body.value("code", "");
            if (status != expectedStatus || code != expectedCode)
            {
                throw std::runtime_error(request + " expected HTTP " + std::to_string(expectedStatus) +
                                         " " + expectedCode + ", got " + std::to_string(status) + " " + code +
                                         " body=" + body.dump());
            }
            if (status >= 400)
                CHECK(body.at("ok") == false);
            return body;
        }
    };

    struct Account
    {
        uint32_t id = 0;
        std::string token;
    };

    Account accountFrom(const json& body)
    {
        CHECK(body.at("ok") == true);
        std::string token = body.at("token").get<std::string>();
        CHECK(token.rfind("tok_", 0) == 0);
        return {body.at("user").at("user_id").get<uint32_t>(), std::move(token)};
    }

    json credentials(const std::string& username, const std::string& password = studentPassword)
    {
        return {{"username", username}, {"password", password}};
    }

    struct Fixture
    {
        fs::path dataDir;
        fs::path workspaceDir;
        fs::path blacklistPath;
        fs::path issuesPath;
        fs::path usersPath;
        fs::path auditPath;

        proctoring::ConfigManager config;
        proctoring::AuditChain audit;
        proctoring::LinterGuard linter;
        issues::IssueTriage issueTriage;
        proctoring::SessionManager sessions;
        issues::Leaderboard leaderboard;
        editor::DirectoryTree tree;
        editor::EditorBufferManager editorMgr;
        core::RequestQueue queue;
        core::WorkerEngine worker;

        explicit Fixture(const fs::path& dir)
            : dataDir(dir / "data"),
              workspaceDir(dir / "workspace_files"),
              blacklistPath(dataDir / "blacklist.bin"),
              issuesPath(dataDir / "issues.bin"),
              usersPath(dataDir / "users.bin"),
              auditPath(dataDir / "audit.bin"),
              worker(queue)
        {
            fs::create_directories(dataDir);
            fs::create_directories(workspaceDir);

            config.init((dataDir / "config.bin").string());
            audit.init(auditPath.string());
            linter.init(blacklistPath.string());
            issueTriage.init(issuesPath.string());
            sessions.init(usersPath.string());
            sessions.setAuditChain(&audit);
            leaderboard.rebuild(sessions.getAllUsers());
            sessions.setUserUpdatedCallback([this](const UserRecord& user) {
                leaderboard.upsertStudent(user);
            });
            sessions.setViolationAlertCallback([this](const std::string& username,
                                                      const std::string& reason,
                                                      const std::string& details) {
                issueTriage.createProctorAlert(username, reason, details);
            });
            tree.init((dataDir / "files.bin").string(), workspaceDir.string());
            editorMgr.initFromTree(tree);

            core::registerWorkerHandlers(worker, config, audit, sessions, tree, editorMgr,
                                         &linter, &issueTriage, &leaderboard);
            worker.start();
        }

        ~Fixture()
        {
            worker.stop();
        }

        Reply dispatch(const std::string& action,
                       const json& payload = json::object(),
                       const std::string& token = "",
                       const std::unordered_map<std::string, std::string>& params = {},
                       const std::unordered_map<std::string, std::string>& pathParams = {},
                       const std::string& ip = loopback)
        {
            auto job = std::make_shared<core::RequestJob>();
            job->action = action;
            job->payload = payload;
            job->authToken = token;
            job->params = params;
            job->pathParams = pathParams;
            job->clientIp = ip;
            auto fut = job->responseBox.get_future();
            CHECK(queue.tryPush(job) == core::RequestQueue::PushStatus::OK);
            std::string raw = fut.get();
            return {action, job->httpStatus, json::parse(raw)};
        }

        Account loginAdmin()
        {
            return accountFrom(dispatch("AUTH_LOGIN", credentials("admin", adminPassword)).expect(200));
        }

        Account createApprovedStudent(const Account& admin, const std::string& username)
        {
            const Account acc = accountFrom(dispatch("AUTH_REGISTER", credentials(username)).expect(201));
            dispatch("ADMIN_USER_ACTION", {{"user_id", acc.id}, {"action", "APPROVE"}}, admin.token).expect(200);
            return acc;
        }
    };

    bool hasCfrgMagic(const fs::path& filePath)
    {
        std::ifstream in(filePath, std::ios::binary);
        if (!in.is_open()) return false;
        char magic[4]{};
        in.read(magic, 4);
        return in.good() && std::memcmp(magic, "CFRG", 4) == 0;
    }

    void testBloomFilterLinter(const fs::path& dir)
    {
        Fixture app(dir);
        CHECK(hasCfrgMagic(app.blacklistPath));
        CHECK(app.linter.getRules().size() == 9);

        const std::string sampleBanned =
            "#include <stack>\n"
            "#include <sys/socket.h>\n"
            "int main() {\n"
            "    std::stack<int> s;\n"
            "    std::priority_queue<int> pq;\n"
            "    system(\"ls\");\n"
            "    fork();\n"
            "    return 0;\n"
            "}\n";
        const auto allViolations = app.linter.scanSourceCode(sampleBanned, true, true, "main.cpp");
        CHECK(allViolations.size() == 6);
        CHECK(allViolations[0].file == "main.cpp");
        CHECK(allViolations[0].line == 1 && allViolations[0].token == "<stack>");
        CHECK(allViolations[1].line == 2 && allViolations[1].token == "<sys/socket.h>");
        CHECK(allViolations[2].line == 4 && allViolations[2].token == "std::stack");
        CHECK(allViolations[3].line == 5 && allViolations[3].token == "std::priority_queue");
        CHECK(allViolations[4].line == 6 && allViolations[4].token == "system(");
        CHECK(allViolations[5].line == 7 && allViolations[5].token == "fork(");

        const std::string commentsAndStrings =
            "const char* msg = \"#include <stack> system( fork(\";\n"
            "/* block comment std::stack\n"
            "   #include <queue> */\n"
            "int main() { return 0; }\n";
        CHECK(app.linter.scanSourceCode(commentsAndStrings, true, true, "clean.cpp").empty());

        const std::string blockCommentBeforeInclude =
            "/* bypass attempt */ #include <stack>\n"
            "int main() { return 0; }\n";
        const auto bypassCatch = app.linter.scanSourceCode(blockCommentBeforeInclude, true, true, "bypass.cpp");
        CHECK(bypassCatch.size() == 1 && bypassCatch[0].token == "<stack>" && bypassCatch[0].line == 1);

        const auto netOnly = app.linter.scanSourceCode(sampleBanned, false, true, "main.cpp");
        CHECK(netOnly.size() == 3);
        CHECK(netOnly[0].token == "<sys/socket.h>");
        CHECK(netOnly[1].token == "system(");
        CHECK(netOnly[2].token == "fork(");

        CHECK(app.linter.scanSourceCode(sampleBanned, false, false, "main.cpp").empty());

        const Account admin = app.loginAdmin();
        const Account student = app.createApprovedStudent(admin, "student_lint");

        app.dispatch("ADMIN_BLACKLIST_GET", json::object(), student.token).expect(403, "FORBIDDEN_ROLE");
        app.dispatch("ADMIN_BLACKLIST_ADD", {{"token", "<algorithm>"}, {"reason", "No STL sort"}}, student.token)
            .expect(403, "FORBIDDEN_ROLE");
        app.dispatch("ADMIN_BLACKLIST_DELETE", json::object(), student.token, {}, {{"id", "0"}})
            .expect(403, "FORBIDDEN_ROLE");

        const auto added = app.dispatch("ADMIN_BLACKLIST_ADD",
                                        {{"token", "<algorithm>"}, {"reason", "No STL sort"}},
                                        admin.token).expect(201);
        const uint32_t newId = added.at("rule").at("token_id").get<uint32_t>();
        CHECK(newId == 9);
        CHECK(added.at("rule").at("is_active") == true);

        app.dispatch("ADMIN_BLACKLIST_ADD",
                     {{"token", "<algorithm>"}, {"reason", "Duplicate"}},
                     admin.token).expect(409, "CONFLICT");

        const std::string algoCode = "#include <algorithm>\nint main(){}\n";
        CHECK(app.linter.scanSourceCode(algoCode, true, true, "sort.cpp").size() == 1);

        const auto deleted = app.dispatch("ADMIN_BLACKLIST_DELETE", json::object(), admin.token, {},
                                          {{"id", std::to_string(newId)}}).expect(200);
        CHECK(deleted.at("token_id") == newId && deleted.at("is_active") == false);
        CHECK(app.linter.scanSourceCode(algoCode, true, true, "sort.cpp").empty());

        app.dispatch("ADMIN_BLACKLIST_DELETE", json::object(), admin.token, {}, {{"id", "999"}})
            .expect(404, "NOT_FOUND");

        const auto auditEvents = app.dispatch("ADMIN_AUDIT_GET", json::object(), admin.token).expect(200).at("events");
        bool sawAdded = false;
        bool sawDisabled = false;
        for (const auto& ev : auditEvents)
        {
            if (ev.at("event_type") == "BLACKLIST_ADDED" && ev.at("details") == "<algorithm>") sawAdded = true;
            if (ev.at("event_type") == "BLACKLIST_DISABLED" && ev.at("details") == "<algorithm>") sawDisabled = true;
        }
        CHECK(sawAdded && sawDisabled);

        proctoring::LinterGuard reloaded;
        reloaded.init(app.blacklistPath.string());
        CHECK(reloaded.getRules().size() == 10);
        CHECK(reloaded.getRules()[9].is_active == 0);
        CHECK(reloaded.scanSourceCode(algoCode, true, true, "sort.cpp").empty());
        CHECK(reloaded.scanSourceCode("#include <stack>\n", true, false, "a.cpp").size() == 1);
    }

    void testIssueTriageAndGitHubSync(const fs::path& dir)
    {
        Fixture app(dir);
        const Account admin = app.loginAdmin();
        const Account student = app.createApprovedStudent(admin, "student_issue");

        const auto clampedLow = app.dispatch("ISSUES_CREATE",
                                             {{"title", "Low bug"}, {"body", "Minor typo"}, {"severity", 0}},
                                             student.token).expect(201).at("issue");
        CHECK(clampedLow.at("severity") == 1 && clampedLow.at("is_proctor_alert") == false);

        const auto clampedHigh = app.dispatch("ISSUES_CREATE",
                                              {{"title", "Critical bug"}, {"body", "Crash"}, {"severity", 200}},
                                              student.token).expect(201).at("issue");
        CHECK(clampedHigh.at("severity") == 100);

        const auto bug30 = app.dispatch("ISSUES_CREATE",
                                        {{"title", "Bug 30"}, {"body", "desc"}, {"severity", 30}},
                                        student.token).expect(201).at("issue");
        const auto bug85 = app.dispatch("ISSUES_CREATE",
                                        {{"title", "Bug 85"}, {"body", "desc"}, {"severity", 85}},
                                        student.token).expect(201).at("issue");
        CHECK(bug30.at("severity") == 30 && bug85.at("severity") == 85);

        app.dispatch("ISSUES_RESOLVE", json::object(), admin.token, {},
                     {{"id", std::to_string(clampedHigh.at("issue_id").get<uint32_t>())}}).expect(200);

        app.dispatch("PROCTOR_VIOLATION", {{"reason", "TAB_SWITCH"}, {"file_id", 1}}, student.token).expect(200);

        const auto adminList = app.dispatch("ISSUES_LIST", json::object(), admin.token).expect(200).at("issues");
        CHECK(adminList.size() == 4);
        CHECK(adminList[0].at("severity") == 95 && adminList[0].at("is_proctor_alert") == true);
        CHECK(adminList[1].at("severity") == 85);
        CHECK(adminList[2].at("severity") == 30);
        CHECK(adminList[3].at("severity") == 1);

        const Account studentB = app.createApprovedStudent(admin, "student_viewer");
        const auto studentList = app.dispatch("ISSUES_LIST", json::object(), studentB.token).expect(200).at("issues");
        CHECK(studentList.size() == 3);
        for (const auto& item : studentList)
        {
            CHECK(item.at("is_proctor_alert") == false);
        }

        app.dispatch("ISSUES_RESOLVE", json::object(), studentB.token, {},
                     {{"id", std::to_string(bug30.at("issue_id").get<uint32_t>())}}).expect(403, "FORBIDDEN_ROLE");

        const auto adminWithClosed = app.dispatch("ISSUES_LIST", json::object(), admin.token,
                                                  {{"include_closed", "true"}}).expect(200).at("issues");
        CHECK(adminWithClosed.size() == 5);
        CHECK(adminWithClosed.back().at("issue_id") == clampedHigh.at("issue_id"));
        CHECK(adminWithClosed.back().at("is_open") == false);

        app.dispatch("ADMIN_CONFIG_PUT",
                     {{"workspace_lock_readonly", true},
                      {"github_sync_and_bots_mode", 1},
                      {"github_repo_slug", "org/repo"},
                      {"github_pat", "ghp_testtoken123"}},
                     admin.token).expect(200);
        app.dispatch("ISSUES_CREATE", {{"title", "Frozen issue"}, {"severity", 40}}, studentB.token)
            .expect(403, "WORKSPACE_READONLY");

        bool hookCalled = false;
        app.issueTriage.setGitHubSyncHook([&](const std::string& slug,
                                              const std::string& pat,
                                              const std::string& title,
                                              const std::string& body) {
            CHECK(slug == "org/repo");
            CHECK(pat == "ghp_testtoken123");
            CHECK(title == "Synced bug");
            CHECK(body == "Mirror me");
            hookCalled = true;
            return 42;
        });

        const auto synced = app.dispatch("ISSUES_CREATE",
                                         {{"title", "Synced bug"},
                                          {"body", "Mirror me"},
                                          {"severity", 70},
                                          {"sync_github", true}},
                                         admin.token).expect(201).at("issue");
        CHECK(hookCalled);
        CHECK(synced.at("github_issue_number") == 42);
        CHECK(hasCfrgMagic(app.issuesPath));

        issues::IssueTriage reloaded;
        reloaded.init(app.issuesPath.string());
        const auto reloadedOpen = reloaded.listIssues(true, false);
        CHECK(reloadedOpen.size() == 5);
        CHECK(reloadedOpen[0].severity == 95 && reloadedOpen[0].is_proctor_alert == 1);
        bool foundSynced = false;
        for (const auto& rec : reloadedOpen)
        {
            if (rec.github_issue_number == 42) foundSynced = true;
        }
        CHECK(foundSynced);

        const auto auditEvents = app.dispatch("ADMIN_AUDIT_GET", json::object(), admin.token).expect(200).at("events");
        bool sawCreated = false;
        bool sawResolved = false;
        for (const auto& ev : auditEvents)
        {
            if (ev.at("event_type") == "ISSUE_CREATED") sawCreated = true;
            if (ev.at("event_type") == "ISSUE_RESOLVED") sawResolved = true;
        }
        CHECK(sawCreated && sawResolved);
    }

    void testMergeSortRosterAndTree(const fs::path& dir)
    {
        std::vector<int> emptyVec;
        issues::mergeSort(emptyVec, [](int a, int b) { return a < b; });
        CHECK(emptyVec.empty());

        std::vector<int> singleVec = {7};
        issues::mergeSort(singleVec, [](int a, int b) { return a < b; });
        CHECK(singleVec.size() == 1 && singleVec[0] == 7);

        std::vector<int> reverseVec = {5, 4, 3, 2, 1};
        issues::mergeSort(reverseVec, [](int a, int b) { return a < b; });
        CHECK((reverseVec == std::vector<int>{1, 2, 3, 4, 5}));

        std::vector<std::pair<int, std::string>> stableVec = {
            {2, "first"}, {1, "alpha"}, {2, "second"}, {1, "beta"}, {2, "third"}
        };
        issues::mergeSort(stableVec, [](const auto& a, const auto& b) { return a.first < b.first; });
        CHECK(stableVec[0].second == "alpha");
        CHECK(stableVec[1].second == "beta");
        CHECK(stableVec[2].second == "first");
        CHECK(stableVec[3].second == "second");
        CHECK(stableVec[4].second == "third");

        Fixture app(dir);
        const Account admin = app.loginAdmin();
        const Account charlie = app.createApprovedStudent(admin, "charlie");
        const Account alice = app.createApprovedStudent(admin, "alice");
        const Account bob = app.createApprovedStudent(admin, "bob");

        CHECK(app.sessions.updateStudentStats(alice.id, 3, 120));
        CHECK(app.sessions.updateStudentStats(bob.id, 5, 80));
        CHECK(app.sessions.updateStudentStats(charlie.id, 5, 150));

        app.dispatch("PROCTOR_VIOLATION", {{"reason", "TAB_SWITCH"}}, bob.token).expect(200);
        app.dispatch("ADMIN_USER_ACTION", {{"user_id", bob.id}, {"action", "UNLOCK"}}, admin.token).expect(200);
        app.dispatch("PROCTOR_VIOLATION", {{"reason", "WINDOW_BLUR"}}, bob.token).expect(200);
        app.dispatch("PROCTOR_VIOLATION", {{"reason", "FULLSCREEN_EXIT"}}, alice.token).expect(200);

        app.dispatch("ADMIN_ROSTER_GET", json::object(), charlie.token).expect(403, "FORBIDDEN_ROLE");
        app.dispatch("ADMIN_ROSTER_GET", json::object(), admin.token, {{"sort_by", "bad"}})
            .expect(400, "VALIDATION_ERROR");
        app.dispatch("ADMIN_ROSTER_GET", json::object(), admin.token, {{"order", "sideways"}})
            .expect(400, "VALIDATION_ERROR");

        const auto byDefault = app.dispatch("ADMIN_ROSTER_GET", json::object(), admin.token).expect(200);
        CHECK(byDefault.at("sort_by") == "username" && byDefault.at("order") == "asc");
        CHECK(byDefault.at("students").size() == 3);
        CHECK(byDefault.at("students")[0].at("username") == "alice");
        CHECK(byDefault.at("students")[1].at("username") == "bob");
        CHECK(byDefault.at("students")[2].at("username") == "charlie");

        const auto byViol = app.dispatch("ADMIN_ROSTER_GET", json::object(), admin.token,
                                         {{"sort_by", "violations"}}).expect(200);
        CHECK(byViol.at("order") == "desc");
        CHECK(byViol.at("students")[0].at("username") == "bob");
        CHECK(byViol.at("students")[1].at("username") == "alice");
        CHECK(byViol.at("students")[2].at("username") == "charlie");

        const auto byLinesAsc = app.dispatch("ADMIN_ROSTER_GET", json::object(), admin.token,
                                             {{"sort_by", "lines_committed"}, {"order", "asc"}}).expect(200);
        CHECK(byLinesAsc.at("students")[0].at("username") == "bob");
        CHECK(byLinesAsc.at("students")[1].at("username") == "alice");
        CHECK(byLinesAsc.at("students")[2].at("username") == "charlie");

        const auto byTestsDesc = app.dispatch("ADMIN_ROSTER_GET", json::object(), admin.token,
                                              {{"sort_by", "passed_tests"}, {"order", "desc"}}).expect(200);
        CHECK(byTestsDesc.at("students")[0].at("username") == "bob");
        CHECK(byTestsDesc.at("students")[1].at("username") == "charlie");
        CHECK(byTestsDesc.at("students")[2].at("username") == "alice");

        app.dispatch("FILES_CREATE",
                     {{"parent_id", 0}, {"name", "zeta.cpp"}, {"is_folder", false}, {"initial_content", "int z;\n"}},
                     admin.token).expect(201);
        app.dispatch("FILES_CREATE",
                     {{"parent_id", 0}, {"name", "alpha.cpp"}, {"is_folder", false},
                      {"initial_content", "int a;\nint b;\nint c;\nint d;\nint e;\nint f;\nint g;\nint h;\n"}},
                     admin.token).expect(201);

        const auto treeDesc = app.dispatch("FILES_TREE", json::object(), admin.token,
                                           {{"sort_by", "name"}, {"order", "desc"}}).expect(200);
        CHECK(treeDesc.at("root").at("children")[0].at("name") == "zeta.cpp");
        CHECK(treeDesc.at("root").at("children")[1].at("name") == "hello.cpp");
        CHECK(treeDesc.at("root").at("children")[2].at("name") == "alpha.cpp");

        const auto treeLines = app.dispatch("FILES_TREE", json::object(), admin.token,
                                            {{"sort_by", "line_count"}}).expect(200);
        CHECK(treeLines.at("root").at("children")[0].at("name") == "alpha.cpp");
        CHECK(treeLines.at("root").at("children").back().at("name") == "zeta.cpp");

        app.dispatch("FILES_TREE", json::object(), admin.token, {{"sort_by", "invalid"}})
            .expect(400, "VALIDATION_ERROR");
    }

    void testLeaderboard(const fs::path& dir)
    {
        Fixture app(dir);
        const Account admin = app.loginAdmin();
        const Account s1 = app.createApprovedStudent(admin, "zoe");
        const Account s2 = app.createApprovedStudent(admin, "adam");
        const Account s3 = app.createApprovedStudent(admin, "maya");

        CHECK(app.leaderboard.size() == 3);
        CHECK(app.sessions.updateStudentStats(s1.id, 4, 100));
        CHECK(app.sessions.updateStudentStats(s2.id, 4, 100));
        CHECK(app.sessions.updateStudentStats(s3.id, 6, 50));

        auto entries = app.dispatch("LEADERBOARD_GET", json::object(), s3.token).expect(200).at("entries");
        CHECK(entries.size() == 3);
        CHECK(entries[0].at("rank") == 1 && entries[0].at("username") == "maya");
        CHECK(entries[1].at("rank") == 2 && entries[1].at("username") == "adam");
        CHECK(entries[2].at("rank") == 3 && entries[2].at("username") == "zoe");

        CHECK(app.sessions.updateStudentStats(s1.id, 3, 10));
        app.dispatch("PROCTOR_VIOLATION", {{"reason", "TAB_SWITCH"}}, s2.token).expect(200);

        entries = app.dispatch("LEADERBOARD_GET", json::object(), admin.token).expect(200).at("entries");
        CHECK(entries[0].at("rank") == 1 && entries[0].at("username") == "zoe" && entries[0].at("passed_tests") == 7);
        CHECK(entries[1].at("rank") == 2 && entries[1].at("username") == "maya");
        CHECK(entries[2].at("rank") == 3 && entries[2].at("username") == "adam" && entries[2].at("violation_count") == 1);

        proctoring::SessionManager reloadedSessions;
        reloadedSessions.init(app.usersPath.string());
        issues::Leaderboard reloadedBoard;
        reloadedBoard.rebuild(reloadedSessions.getAllUsers());
        const auto reloadedEntries = reloadedBoard.toJson().at("entries");
        CHECK(reloadedEntries == entries);
    }

    struct HttpServer
    {
        httplib::Server server;
        std::thread listener;

        int start(core::RequestQueue& queue)
        {
            core::setupRoutes(server, queue);
            server.new_task_queue = [] { return new httplib::ThreadPool(2); };
            int port = server.bind_to_any_port("127.0.0.1");
            if (port <= 0)
                throw std::runtime_error("Live HTTP test requires binding a socket on 127.0.0.1");
            listener = std::thread([this] { server.listen_after_bind(); });
            server.wait_until_ready();
            CHECK(server.is_running());
            return port;
        }

        ~HttpServer()
        {
            if (listener.joinable())
            {
                server.stop();
                listener.join();
            }
        }
    };

    httplib::Headers bearer(const std::string& token)
    {
        if (token.empty()) return {};
        return {{"Authorization", "Bearer " + token}};
    }

    Reply httpReply(const std::string& path, const httplib::Result& result)
    {
        if (!result)
            throw std::runtime_error(path + " failed: " + httplib::to_string(result.error()));
        return {path, result->status, json::parse(result->body)};
    }

    void testLiveHttp(const fs::path& dir)
    {
        Fixture app(dir);
        HttpServer server;
        const int port = server.start(app.queue);
        httplib::Client client("127.0.0.1", port);
        client.set_connection_timeout(5);
        client.set_read_timeout(5);
        client.set_write_timeout(5);

        const auto get = [&](const std::string& path, const std::string& token = "") {
            return httpReply(path, client.Get(path, bearer(token)));
        };
        const auto post = [&](const std::string& path, const json& body, const std::string& token = "") {
            return httpReply(path, client.Post(path, bearer(token), body.dump(), "application/json"));
        };
        const auto del = [&](const std::string& path, const std::string& token = "") {
            return httpReply(path, client.Delete(path, bearer(token)));
        };

        const Account admin = accountFrom(post("/api/auth/login", credentials("admin", adminPassword)).expect(200));
        const Account studentA = accountFrom(post("/api/auth/register", credentials("student_a")).expect(201));
        const Account studentB = accountFrom(post("/api/auth/register", credentials("student_b")).expect(201));
        post("/admin/users/action", {{"user_id", studentA.id}, {"action", "APPROVE"}}, admin.token).expect(200);
        post("/admin/users/action", {{"user_id", studentB.id}, {"action", "APPROVE"}}, admin.token).expect(200);

        const auto rules = get("/admin/blacklist", admin.token).expect(200).at("rules");
        CHECK(rules.size() == 9);
        const auto added = post("/admin/blacklist",
                                {{"token", "<set>"}, {"reason", "Restricted for lab"}},
                                admin.token).expect(201);
        const uint32_t addedId = added.at("rule").at("token_id").get<uint32_t>();
        del("/admin/blacklist/" + std::to_string(addedId), admin.token).expect(200);

        const auto bug = post("/api/issues",
                              {{"title", "HTTP Bug"}, {"body", "Details"}, {"severity", 35}},
                              studentA.token).expect(201).at("issue");
        const uint32_t bugId = bug.at("issue_id").get<uint32_t>();
        post("/api/violation", {{"reason", "TAB_SWITCH"}, {"file_id", 1}}, studentA.token).expect(200);

        const auto taIssues = get("/api/issues", admin.token).expect(200).at("issues");
        CHECK(taIssues.size() == 2 && taIssues[0].at("severity") == 95);
        const auto studentIssues = get("/api/issues", studentB.token).expect(200).at("issues");
        CHECK(studentIssues.size() == 1 && studentIssues[0].at("issue_id") == bugId);
        post("/api/issues/" + std::to_string(bugId) + "/resolve", json::object(), admin.token).expect(200);

        CHECK(app.sessions.updateStudentStats(studentB.id, 4, 90));
        const auto roster = get("/admin/roster?sort_by=violations&order=desc", admin.token).expect(200);
        CHECK(roster.at("students")[0].at("username") == "student_a");

        const auto board = get("/api/leaderboard", studentB.token).expect(200).at("entries");
        CHECK(board[0].at("username") == "student_b" && board[0].at("rank") == 1);

        post("/api/files/create", {{"parent_id", 0}, {"name", "zfile.cpp"}, {"is_folder", false}}, admin.token)
            .expect(201);
        const auto tree = get("/api/files/tree?sort_by=name&order=desc", admin.token).expect(200);
        CHECK(tree.at("root").at("children")[0].at("name") == "zfile.cpp");

        const auto verify = get("/admin/audit/verify", admin.token).expect(200);
        CHECK(verify.at("integrity_valid") == true && verify.at("tampered_event_id") == -1);
    }
}

int main()
{
    try
    {
        setTestAdminPassword();
        TempDir tmp;
        testBloomFilterLinter(tmp.path / "linter");
        testIssueTriageAndGitHubSync(tmp.path / "issues");
        testMergeSortRosterAndTree(tmp.path / "mergesort");
        testLeaderboard(tmp.path / "leaderboard");
        std::cout << "Phase 3 & 4 Bloom filter, Max-Heap, Merge Sort, and Leaderboard tests PASSED.\n";
        testLiveHttp(tmp.path / "http");
        std::cout << "Phase 3 & 4 live HTTP round-trip test PASSED.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "Phase 3 & 4 test failed: " << error.what() << '\n';
        return 1;
    }
}
