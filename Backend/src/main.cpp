#include <atomic>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <limits>
#include <memory>
#include <string>

#include "httplib.h"
#include "json.hpp"
#include "core/http_routes.hpp"
#include "core/request_queue.hpp"
#include "core/worker_engine.hpp"
#include "editor/directory_tree.hpp"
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
}

int main()
{
    const std::filesystem::path dataDir = resolveDataDir();
    std::filesystem::create_directories(dataDir);

    const std::filesystem::path workspaceDir = resolveWorkspaceDir();
    std::filesystem::create_directories(workspaceDir);

    include::proctoring::ConfigManager configManager;
    configManager.init((dataDir / "config.bin").string());

    include::proctoring::SessionManager sessionManager;
    sessionManager.init((dataDir / "users.bin").string());

    include::editor::DirectoryTree directoryTree;
    directoryTree.init((dataDir / "files.bin").string(), workspaceDir.string());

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
        if (!sessionManager.authorize(job, configManager.get(), include::proctoring::AccessLevel::ADMIN_ONLY))
        {
            return;
        }
        std::string errMsg;
        if (!configManager.applyUpdate(job->payload, errMsg))
        {
            include::core::replyError(job, 400, "VALIDATION_ERROR", errMsg);
            return;
        }
        include::core::replyJson(job, 200, nlohmann::json{
            {"ok", true},
            {"config", configManager.toPublicJson()}
        });
    });

    worker.registerHandler("FILES_TREE", [&](std::shared_ptr<include::core::RequestJob> job) {
        if (!sessionManager.authorize(job, configManager.get(), include::proctoring::AccessLevel::APPROVED_READ))
        {
            return;
        }
        include::core::replyJson(job, 200, directoryTree.toTreeJson());
    });

    worker.registerHandler("FILES_CREATE", [&](std::shared_ptr<include::core::RequestJob> job) {
        if (!sessionManager.authorize(job, configManager.get(), include::proctoring::AccessLevel::APPROVED_MUTATE))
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

        include::core::replyJson(job, result.httpStatus, nlohmann::json{
            {"ok", true},
            {"file", result.fileJson}
        });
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
