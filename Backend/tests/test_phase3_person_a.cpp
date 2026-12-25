#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

#include "core/http_routes.hpp"
#include "core/worker_handlers.hpp"

namespace fs = std::filesystem;
namespace compiler = include::compiler;
namespace core = include::core;
namespace editor = include::editor;
namespace issues = include::issues;
namespace proctoring = include::proctoring;

namespace
{
    using nlohmann::json;

    #define CHECK(condition) do { \
        if (!(condition)) throw std::runtime_error("Line " + std::to_string(__LINE__) + ": " #condition); \
    } while (false)

    constexpr char adminPassword[] = "phase3-test-admin-password";
    constexpr char studentPassword[] = "phase3-test-student-password";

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
            path = fs::temp_directory_path() / ("codeforge_phase3_test_" + std::to_string(pid));
            fs::remove_all(path);
            fs::create_directories(path);
        }

        ~TempDir()
        {
            std::error_code ec;
            fs::remove_all(path, ec);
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
            const std::string code = body.value("code", "");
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

    struct Fixture
    {
        fs::path dataDir;
        fs::path workspaceDir;
        proctoring::ConfigManager config;
        proctoring::AuditChain audit;
        proctoring::LinterGuard linter;
        issues::IssueTriage triage;
        proctoring::SessionManager sessions;
        issues::Leaderboard leaderboard;
        editor::DirectoryTree tree;
        editor::EditorBufferManager editor;
        editor::IntellisenseBST bst;
        editor::DependencyGraph depGraph;
        compiler::GppRunner gpp;
        core::RequestQueue queue;
        core::WorkerEngine worker{queue};

        explicit Fixture(const fs::path& dir)
            : dataDir(dir / "data"),
              workspaceDir(dir / "workspace")
        {
            fs::create_directories(dataDir);
            fs::create_directories(workspaceDir);

            config.init((dataDir / "config.bin").string());
            audit.init((dataDir / "audit.bin").string());
            linter.init((dataDir / "blacklist.bin").string());
            triage.init((dataDir / "issues.bin").string());
            sessions.init((dataDir / "users.bin").string());
            sessions.setAuditChain(&audit);
            leaderboard.rebuild(sessions.getAllUsers());
            tree.init((dataDir / "files.bin").string(), workspaceDir.string());
            editor.initFromTree(tree);
            bst.reindex(tree, editor);
            depGraph.rebuild(tree, editor);

            core::registerWorkerHandlers(worker, config, audit, sessions, tree, editor,
                                         &linter, &triage, &leaderboard,
                                         &bst, &depGraph, &gpp);
            worker.start();
        }
    };

    struct HttpServer
    {
        httplib::Server server;
        std::thread listener;

        int start(core::RequestQueue& queue)
        {
            core::setupRoutes(server, queue);
            server.new_task_queue = [] { return new httplib::ThreadPool(2); };
            const int port = server.bind_to_any_port("127.0.0.1");
            if (port <= 0)
                throw std::runtime_error("Live HTTP test failed to bind 127.0.0.1");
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

    void testPhase3EndToEnd(const fs::path& dir)
    {
        Fixture app(dir);
        HttpServer srv;
        const int port = srv.start(app.queue);
        httplib::Client client("127.0.0.1", port);
        client.set_connection_timeout(10);
        client.set_read_timeout(15);
        client.set_write_timeout(10);

        const auto get = [&](const std::string& path, const std::string& token = "") {
            return httpReply(path, client.Get(path, bearer(token)));
        };
        const auto post = [&](const std::string& path, const json& body, const std::string& token = "") {
            return httpReply(path, client.Post(path, bearer(token), body.dump(), "application/json"));
        };
        const auto put = [&](const std::string& path, const json& body, const std::string& token = "") {
            return httpReply(path, client.Put(path, bearer(token), body.dump(), "application/json"));
        };
        const auto del = [&](const std::string& path, const std::string& token = "") {
            return httpReply(path, client.Delete(path, bearer(token)));
        };

        const auto admin = accountFrom(
            post("/api/auth/login", {{"username", "admin"}, {"password", adminPassword}}).expect(200));
        const auto student = accountFrom(
            post("/api/auth/register", {{"username", "student_p3"}, {"password", studentPassword}}).expect(201));
        post("/admin/users/action", {{"user_id", student.id}, {"action", "APPROVE"}}, admin.token).expect(200);

        // 1. BST IntelliSense (DSA #5)
        const auto acStl = get("/api/autocomplete?prefix=std::vec", student.token).expect(200);
        const auto& stlSug = acStl.at("suggestions");
        CHECK(std::find(stlSug.begin(), stlSug.end(), "std::vector") != stlSug.end());

        const auto acLim = get("/api/autocomplete?prefix=std::&limit=2", student.token).expect(200);
        CHECK(acLim.at("suggestions").size() == 2);

        // Edit hello.cpp with custom workspace symbol and verify BST picks it up
        const uint32_t helloId = 1;
        post("/api/edit", {
            {"file_id", helloId},
            {"op", "REPLACE_FILE_LINES"},
            {"lines", json::array({
                "#include <iostream>",
                "int computeFibonacciValue(int n) { return n + 10; }",
                "int main() {",
                "    int x = 0;",
                "    std::cin >> x;",
                "    int sum = computeFibonacciValue(x);",
                "    std::cout << \"SUM=\" << sum << std::endl;",
                "    return 0;",
                "}"
            })}
        }, student.token).expect(200);

        const auto acCustom = get("/api/autocomplete?prefix=computeFib", student.token).expect(200);
        CHECK(acCustom.at("suggestions").size() == 1);
        CHECK(acCustom.at("suggestions").at(0) == "computeFibonacciValue");

        // 2. Compile & Run with stdin, Call Stack (#2), Watch Vars (#8)
        const auto runOk = post("/api/compile", {{"file_id", helloId}, {"stdin_input", "5\n"}}, student.token).expect(200);
        CHECK(runOk.at("linter_blocked") == false);
        CHECK(runOk.at("circular_include") == false);
        CHECK(runOk.at("compile_success") == true);
        CHECK(runOk.at("run_success") == true);
        CHECK(runOk.at("timed_out") == false);
        CHECK(runOk.at("stdout").get<std::string>().find("SUM=15") != std::string::npos);
        CHECK(!runOk.at("call_stack").empty());
        CHECK(runOk.at("watch_vars").at("sum") == "computeFibonacciValue(x)");
        CHECK(runOk.at("watch_vars").at("_status") == "exited(0)");

        // 3. Compiler syntax error parsing
        post("/api/edit", {
            {"file_id", helloId},
            {"op", "SET_LINE"},
            {"row", 3},
            {"text", "    int x = 0"}
        }, student.token).expect(200);
        const auto compErr = post("/api/compile", {{"file_id", helloId}}, student.token).expect(200);
        CHECK(compErr.at("compile_success") == false);
        CHECK(!compErr.at("errors").empty());
        CHECK(compErr.at("errors").at(0).at("severity") == "error");

        // 4. Bloom Filter Linter blocking #include <stack> (ON -> blocked, OFF -> compiles)
        post("/api/edit", {
            {"file_id", helloId},
            {"op", "REPLACE_FILE_LINES"},
            {"lines", json::array({
                "#include <iostream>",
                "#include <stack>",
                "int main() { std::stack<int> s; s.push(7); std::cout << s.top(); return 0; }"
            })}
        }, student.token).expect(200);

        const auto lintBlocked = post("/api/compile", {{"file_id", helloId}}, student.token).expect(200);
        CHECK(lintBlocked.at("linter_blocked") == true);
        CHECK(!lintBlocked.at("linter_violations").empty());
        CHECK(lintBlocked.at("linter_violations").at(0).at("token") == "<stack>");
        CHECK(lintBlocked.at("compile_success") == false);

        put("/admin/config", {{"strict_dsa_linter_enabled", false}}, admin.token).expect(200);
        const auto lintAllowed = post("/api/compile", {{"file_id", helloId}}, student.token).expect(200);
        CHECK(lintAllowed.at("linter_blocked") == false);
        CHECK(lintAllowed.at("compile_success") == true);
        CHECK(lintAllowed.at("run_success") == true);
        CHECK(lintAllowed.at("stdout") == "7");
        put("/admin/config", {{"strict_dsa_linter_enabled", true}}, admin.token).expect(200);

        // Restore clean hello.cpp before cycle/graph tests
        post("/api/edit", {
            {"file_id", helloId},
            {"op", "REPLACE_FILE_LINES"},
            {"lines", json::array({"#include <iostream>", "int main() { return 0; }"})}
        }, student.token).expect(200);

        // 5. BFS Blast-Radius (#6) & DFS Safe-Delete Guard (#7)
        const uint32_t coreId = post("/api/files/create", {
            {"parent_id", 0}, {"name", "core.h"}, {"is_folder", false},
            {"initial_content", "#pragma once\ninline int kVal = 1;\n"}
        }, student.token).expect(201).at("file").at("file_id").get<uint32_t>();

        const uint32_t midId = post("/api/files/create", {
            {"parent_id", 0}, {"name", "mid.h"}, {"is_folder", false},
            {"initial_content", "#pragma once\n#include \"core.h\"\n"}
        }, student.token).expect(201).at("file").at("file_id").get<uint32_t>();

        const uint32_t appId = post("/api/files/create", {
            {"parent_id", 0}, {"name", "app.cpp"}, {"is_folder", false},
            {"initial_content", "#include \"mid.h\"\nint main() { return kVal; }\n"}
        }, student.token).expect(201).at("file").at("file_id").get<uint32_t>();

        const auto blast1 = get("/api/deps/blast-radius?file_id=" + std::to_string(coreId) + "&hops=1", student.token).expect(200);
        CHECK(blast1.at("source_file") == "core.h");
        CHECK(blast1.at("affected_files") == json::array({"mid.h"}));

        const auto blast3 = get("/api/deps/blast-radius?file_id=" + std::to_string(coreId) + "&hops=3", student.token).expect(200);
        CHECK(blast3.at("affected_files") == json::array({"mid.h", "app.cpp"}));

        // Safe-Delete blocks deleting mid.h while app.cpp includes it
        const auto delBlocked = del("/api/files/" + std::to_string(midId), student.token).expect(409, "DELETE_BLOCKED");
        CHECK(delBlocked.at("blockers") == json::array({"app.cpp"}));

        // Deleting app.cpp first unblocks mid.h
        const auto delApp = del("/api/files/" + std::to_string(appId), student.token).expect(200);
        CHECK(delApp.at("deleted_file_id") == appId);
        const auto delMid = del("/api/files/" + std::to_string(midId), student.token).expect(200);
        CHECK(delMid.at("deleted_file_id") == midId);
        del("/api/files/" + std::to_string(coreId), student.token).expect(200);

        // 6. DFS Circular #include detection (a.h <-> b.h) before g++ runs
        const uint32_t aId = post("/api/files/create", {
            {"parent_id", 0}, {"name", "a.h"}, {"is_folder", false},
            {"initial_content", "#include \"b.h\"\n"}
        }, student.token).expect(201).at("file").at("file_id").get<uint32_t>();

        const uint32_t bId = post("/api/files/create", {
            {"parent_id", 0}, {"name", "b.h"}, {"is_folder", false},
            {"initial_content", "#include \"a.h\"\n"}
        }, student.token).expect(201).at("file").at("file_id").get<uint32_t>();

        const auto cycleRes = post("/api/compile", {{"file_id", helloId}}, student.token).expect(200);
        CHECK(cycleRes.at("circular_include") == true);
        CHECK(cycleRes.at("cycle_path").size() >= 3);
        CHECK(cycleRes.at("compile_success") == false);

        // Break cycle and delete a.h / b.h
        post("/api/edit", {
            {"file_id", bId},
            {"op", "REPLACE_FILE_LINES"},
            {"lines", json::array({"// broken cycle"})}
        }, student.token).expect(200);
        del("/api/files/" + std::to_string(aId), student.token).expect(200);
        del("/api/files/" + std::to_string(bId), student.token).expect(200);

        // 7. Infinite loop timeout (SEC-05)
        post("/api/edit", {
            {"file_id", helloId},
            {"op", "REPLACE_FILE_LINES"},
            {"lines", json::array({"int main() { while (true) {} return 0; }"})}
        }, student.token).expect(200);

        const auto timeoutRes = post("/api/compile", {{"file_id", helloId}}, student.token).expect(200);
        CHECK(timeoutRes.at("compile_success") == true);
        CHECK(timeoutRes.at("run_success") == false);
        CHECK(timeoutRes.at("timed_out") == true);
    }
}

int main()
{
    try
    {
        setTestAdminPassword();
        TempDir tmp;
        testPhase3EndToEnd(tmp.path / "p3");
        std::cout << "Phase 3 Person A (BST IntelliSense, BFS/DFS Graph, Sandboxed g++ + Live HTTP) tests PASSED.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "Phase 3 Person A test failed: " << error.what() << '\n';
        return 1;
    }
}
