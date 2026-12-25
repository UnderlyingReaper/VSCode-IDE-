#include <atomic>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>

#include "httplib.h"
#include "compiler/gpp_runner.hpp"
#include "core/http_routes.hpp"
#include "core/request_queue.hpp"
#include "core/worker_engine.hpp"
#include "core/worker_handlers.hpp"
#include "editor/dependency_graph.hpp"
#include "editor/directory_tree.hpp"
#include "editor/editor_buffer.hpp"
#include "editor/intellisense_bst.hpp"
#include "issues/issue_triage.hpp"
#include "issues/leaderboard.hpp"
#include "proctoring/audit_chain.hpp"
#include "proctoring/config_manager.hpp"
#include "proctoring/linter_guard.hpp"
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

    include::proctoring::LinterGuard linterGuard;
    linterGuard.init((dataDir / "blacklist.bin").string());

    include::issues::IssueTriage issueTriage;
    issueTriage.init((dataDir / "issues.bin").string());

    include::proctoring::SessionManager sessionManager;
    sessionManager.init((dataDir / "users.bin").string());
    sessionManager.setAuditChain(&auditChain);

    include::issues::Leaderboard leaderboard;
    leaderboard.rebuild(sessionManager.getAllUsers());
    sessionManager.setUserUpdatedCallback([&leaderboard](const UserRecord& user) {
        leaderboard.upsertStudent(user);
    });

    sessionManager.setViolationAlertCallback([&issueTriage](const std::string& username,
                                                            const std::string& reason,
                                                            const std::string& details) {
        issueTriage.createProctorAlert(username, reason, details);
    });

    include::editor::DirectoryTree directoryTree;
    directoryTree.init((dataDir / "files.bin").string(), workspaceDir.string());

    include::editor::EditorBufferManager editorManager;
    editorManager.initFromTree(directoryTree);

    include::editor::IntellisenseBST intellisenseBst;
    intellisenseBst.reindex(directoryTree, editorManager);

    include::editor::DependencyGraph dependencyGraph;
    dependencyGraph.rebuild(directoryTree, editorManager);

    include::compiler::GppRunner gppRunner;

    include::core::RequestQueue queue;
    include::core::WorkerEngine worker(queue);
    httplib::Server server;

    include::core::registerWorkerHandlers(worker, configManager, auditChain, sessionManager,
                                          directoryTree, editorManager, &linterGuard, &issueTriage, &leaderboard,
                                          &intellisenseBst, &dependencyGraph, &gppRunner);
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
