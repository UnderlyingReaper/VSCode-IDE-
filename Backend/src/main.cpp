#include <filesystem>
#include <iostream>

#include "httplib.h"
#include "json.hpp"
#include "core/http_routes.hpp"
#include "core/request_queue.hpp"
#include "core/worker_engine.hpp"

int main() 
{
    include::core::RequestQueue queue;
    include::core::WorkerEngine worker(queue);
    httplib::Server server;

    worker.registerHandler("PING", [](std::shared_ptr<include::core::RequestJob> job){
        job->responseBox.set_value(nlohmann::json{
            {"status", "alive"}
        }.dump());
    });

    include::core::setupRoutes(server, queue);
    
    worker.start();
    std::cout << "Bismillah...\n";
    std::cout << "Backend listening on http://localhost:8080\n";
    server.listen("0.0.0.0", 8080);

    worker.stop();
    return 0;
}
