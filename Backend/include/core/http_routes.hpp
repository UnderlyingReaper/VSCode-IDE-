#pragma once

#include <memory>
#include <string>

#include "httplib.h"
#include "json.hpp"
#include "core/request_queue.hpp"

namespace include::core
{
    inline void dispatchToWorker(RequestQueue& queue, const std::string& action, const httplib::Request& req, httplib::Response& res)
    {
        auto job = std::make_shared<RequestJob>();
        job->action = action;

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
                    R"({"ok":false,"error":"Invalid JSON"})",
                    "application/json"
                );
                return;
            }
            
        }

        for (const auto& i : req.params)
            job->params[i.first] = i.second;

        auto receipt = job->responseBox.get_future();
        if(!queue.push(job))
        {
            res.status = 503;
            res.set_content(
                R"({"ok":false,"error":"Server shutting down"})",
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
        // CORS headers
        server.set_default_headers({
            {"Access-Control-Allow-Origin", "*"},
            {"Access-Control-Allow-Methods", "GET, POST, PUT, DELETE, OPTIONS"},
            {"Access-Control-Allow-Headers", "Content-Type, Authorization, X-Session-Token"}
        });
        
        server.Options(".*", [](const httplib::Request&, httplib::Response& res) {
            res.status = 204;
        });

        // APIs
        server.Get("/api/ping", [&queue](const httplib::Request& req, httplib::Response& res) {
            dispatchToWorker(queue, "PING", req, res);
        });
    }
}
