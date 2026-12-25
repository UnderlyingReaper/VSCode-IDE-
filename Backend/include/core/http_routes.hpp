#pragma once

#include <cctype>
#include <cstdlib>
#include <memory>
#include <string>
#include <unordered_map>

#include "httplib.h"
#include "json.hpp"
#include "core/request_queue.hpp"

namespace include::core
{
    inline std::string trimCopy(const std::string& s)
    {
        size_t start = 0;
        while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start])))
            ++start;
        size_t end = s.size();
        while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1])))
            --end;
        return s.substr(start, end - start);
    }

    inline std::string extractAuthToken(const httplib::Request& req)
    {
        if (req.has_header("Authorization"))
        {
            std::string auth = trimCopy(req.get_header_value("Authorization"));
            if (auth.size() >= 7)
            {
                std::string prefix = auth.substr(0, 7);
                for (char& ch : prefix)
                    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (prefix == "bearer ")
                    return trimCopy(auth.substr(7));
            }
        }
        if (req.has_header("X-Session-Token"))
        {
            return trimCopy(req.get_header_value("X-Session-Token"));
        }
        return "";
    }

    inline std::string extractClientIp(const httplib::Request& req)
    {
        std::string ip = req.remote_addr;
        const char* trustedProxy = std::getenv("CODEFORGE_TRUSTED_PROXY_IP");
        if (trustedProxy && trustedProxy[0] != '\0' && ip == trustedProxy && req.has_header("X-Forwarded-For"))
        {
            std::string xff = req.get_header_value("X-Forwarded-For");
            size_t comma = xff.find(',');
            std::string first = (comma == std::string::npos) ? xff : xff.substr(0, comma);
            first = trimCopy(first);
            if (!first.empty())
                ip = first;
        }
        return ip;
    }

    inline void dispatchToWorker(RequestQueue& queue,
                                 const std::string& action,
                                 const httplib::Request& req,
                                 httplib::Response& res,
                                 const std::unordered_map<std::string, std::string>& pathParams = {})
    {
        auto job = std::make_shared<RequestJob>();
        job->action = action;
        job->httpMethod = req.method;
        job->clientIp = extractClientIp(req);
        job->authToken = extractAuthToken(req);
        job->pathParams = pathParams;

        if(!req.body.empty())
        {
            try
            {
                job->payload = nlohmann::json::parse(req.body);
            }
            catch(const nlohmann::json::parse_error&)
            {
                res.status = 400;
                res.set_content(
                    R"({"ok":false,"error":"Invalid JSON","code":"INVALID_JSON"})",
                    "application/json"
                );
                return;
            }
        }

        for (const auto& i : req.params)
            job->params[i.first] = i.second;

        auto receipt = job->responseBox.get_future();
        auto pushStatus = queue.tryPush(job);
        if(pushStatus == RequestQueue::PushStatus::STOPPED)
        {
            res.status = 503;
            res.set_content(
                R"({"ok":false,"error":"Server shutting down","code":"SERVER_SHUTTING_DOWN"})",
                "application/json"
            );
            return;
        }
        if(pushStatus == RequestQueue::PushStatus::FULL)
        {
            res.status = 503;
            res.set_content(
                R"({"ok":false,"error":"Server busy","code":"SERVER_BUSY"})",
                "application/json"
            );
            return;
        }

        std::string replyJson = receipt.get();
        res.status = job->httpStatus;
        res.set_content(replyJson, "application/json");
    }

    inline void setupRoutes(httplib::Server& server, RequestQueue& queue)
    {
        server.set_payload_max_length(1024 * 1024);

        const char* corsEnv = std::getenv("CODEFORGE_CORS_ORIGIN");
        std::string corsOrigin = (corsEnv && corsEnv[0] != '\0') ? corsEnv : "*";

        // CORS headers
        server.set_default_headers({
            {"Access-Control-Allow-Origin", corsOrigin},
            {"Access-Control-Allow-Methods", "GET, POST, PUT, DELETE, OPTIONS"},
            {"Access-Control-Allow-Headers", "Content-Type, Authorization, X-Session-Token"}
        });
        
        server.Options(".*", [](const httplib::Request&, httplib::Response& res) {
            res.status = 204;
        });

        // System
        server.Get("/api/ping", [&queue](const httplib::Request& req, httplib::Response& res) {
            dispatchToWorker(queue, "PING", req, res);
        });

        // Phase 1 Auth & Proctoring Config (Person B)
        server.Post("/api/auth/register", [&queue](const httplib::Request& req, httplib::Response& res) {
            dispatchToWorker(queue, "AUTH_REGISTER", req, res);
        });
        server.Post("/api/auth/login", [&queue](const httplib::Request& req, httplib::Response& res) {
            dispatchToWorker(queue, "AUTH_LOGIN", req, res);
        });
        server.Post("/api/auth/logout", [&queue](const httplib::Request& req, httplib::Response& res) {
            dispatchToWorker(queue, "AUTH_LOGOUT", req, res);
        });
        server.Get("/api/auth/me", [&queue](const httplib::Request& req, httplib::Response& res) {
            dispatchToWorker(queue, "AUTH_ME", req, res);
        });
        server.Post("/api/violation", [&queue](const httplib::Request& req, httplib::Response& res) {
            dispatchToWorker(queue, "PROCTOR_VIOLATION", req, res);
        });

        server.Get("/admin/config", [&queue](const httplib::Request& req, httplib::Response& res) {
            dispatchToWorker(queue, "ADMIN_CONFIG_GET", req, res);
        });
        server.Put("/admin/config", [&queue](const httplib::Request& req, httplib::Response& res) {
            dispatchToWorker(queue, "ADMIN_CONFIG_PUT", req, res);
        });
        server.Get("/admin/roster", [&queue](const httplib::Request& req, httplib::Response& res) {
            dispatchToWorker(queue, "ADMIN_ROSTER_GET", req, res);
        });
        server.Post("/admin/users/action", [&queue](const httplib::Request& req, httplib::Response& res) {
            dispatchToWorker(queue, "ADMIN_USER_ACTION", req, res);
        });
        server.Get("/admin/audit", [&queue](const httplib::Request& req, httplib::Response& res) {
            dispatchToWorker(queue, "ADMIN_AUDIT_GET", req, res);
        });
        server.Get("/admin/audit/verify", [&queue](const httplib::Request& req, httplib::Response& res) {
            dispatchToWorker(queue, "ADMIN_AUDIT_VERIFY", req, res);
        });
        server.Get("/admin/blacklist", [&queue](const httplib::Request& req, httplib::Response& res) {
            dispatchToWorker(queue, "ADMIN_BLACKLIST_GET", req, res);
        });
        server.Post("/admin/blacklist", [&queue](const httplib::Request& req, httplib::Response& res) {
            dispatchToWorker(queue, "ADMIN_BLACKLIST_ADD", req, res);
        });
        server.Delete(R"(/admin/blacklist/(\d+))", [&queue](const httplib::Request& req, httplib::Response& res) {
            dispatchToWorker(queue, "ADMIN_BLACKLIST_DELETE", req, res, {{"id", req.matches[1].str()}});
        });

        // Phase 2 & 3 Workspace Explorer, Editor, Graphs & Compiler (Person A)
        server.Get("/api/files/tree", [&queue](const httplib::Request& req, httplib::Response& res) {
            dispatchToWorker(queue, "FILES_TREE", req, res);
        });
        server.Post("/api/files/create", [&queue](const httplib::Request& req, httplib::Response& res) {
            dispatchToWorker(queue, "FILES_CREATE", req, res);
        });
        server.Delete(R"(/api/files/(\d+))", [&queue](const httplib::Request& req, httplib::Response& res) {
            dispatchToWorker(queue, "FILES_DELETE", req, res, {{"id", req.matches[1].str()}});
        });
        server.Get("/api/deps/blast-radius", [&queue](const httplib::Request& req, httplib::Response& res) {
            dispatchToWorker(queue, "DEPS_BLAST_RADIUS", req, res);
        });
        server.Get("/api/editor/state", [&queue](const httplib::Request& req, httplib::Response& res) {
            dispatchToWorker(queue, "EDITOR_STATE", req, res);
        });
        server.Post("/api/edit", [&queue](const httplib::Request& req, httplib::Response& res) {
            dispatchToWorker(queue, "EDITOR_EDIT", req, res);
        });
        server.Post("/api/cursor", [&queue](const httplib::Request& req, httplib::Response& res) {
            dispatchToWorker(queue, "EDITOR_CURSOR", req, res);
        });
        server.Post("/api/undo", [&queue](const httplib::Request& req, httplib::Response& res) {
            dispatchToWorker(queue, "EDITOR_UNDO", req, res);
        });
        server.Get("/api/autocomplete", [&queue](const httplib::Request& req, httplib::Response& res) {
            dispatchToWorker(queue, "EDITOR_AUTOCOMPLETE", req, res);
        });
        server.Post("/api/compile", [&queue](const httplib::Request& req, httplib::Response& res) {
            dispatchToWorker(queue, "COMPILER_RUN", req, res);
        });

        server.Get("/api/issues", [&queue](const httplib::Request& req, httplib::Response& res) {
            dispatchToWorker(queue, "ISSUES_LIST", req, res);
        });
        server.Post("/api/issues", [&queue](const httplib::Request& req, httplib::Response& res) {
            dispatchToWorker(queue, "ISSUES_CREATE", req, res);
        });
        server.Post(R"(/api/issues/(\d+)/resolve)", [&queue](const httplib::Request& req, httplib::Response& res) {
            dispatchToWorker(queue, "ISSUES_RESOLVE", req, res, {{"id", req.matches[1].str()}});
        });
        server.Get("/api/leaderboard", [&queue](const httplib::Request& req, httplib::Response& res) {
            dispatchToWorker(queue, "LEADERBOARD_GET", req, res);
        });
    }
}
