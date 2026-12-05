#pragma once

#include <exception>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <unordered_map>

#include "core/request_queue.hpp"

namespace include::core
{
    using Handler = std::function<void(std::shared_ptr<RequestJob>)>;

    class WorkerEngine
    {
        private:
        RequestQueue& _queue;
        std::thread _workerThread;
        std::unordered_map<std::string, Handler> _handlers;
        bool _running = false;

        void runLoop()
        {
            while(true)
            {
                auto job = _queue.pop();
                if(!job) break;

                auto it = _handlers.find(job->action);
                if(it == _handlers.end())
                {
                    job->httpStatus = 404;
                    job->responseBox.set_value(nlohmann::json{
                        {"ok", false},
                        {"error", "Unknown action"}
                    }.dump());
                    continue;
                }

                try
                {
                    it->second(job);
                }
                catch(const std::exception& e)
                {
                    job->httpStatus = 500;
                    job->responseBox.set_value(nlohmann::json{
                        {"ok", false},
                        {"error", e.what()}
                    }.dump());
                }
            }
        }

        public:
        WorkerEngine(RequestQueue& queue): _queue(queue)
        {}

        ~WorkerEngine() { stop(); }

        void registerHandler(const std::string& action, Handler handler)
        {
            _handlers[action] = std::move(handler);
        }

        void start()
        {
            if(_running) return;

            _running = true;
            _workerThread = std::thread(&WorkerEngine::runLoop, this);
        }

        void stop()
        {
            if(!_running) return;

            _running = false;
            _queue.shutdown();

            if(_workerThread.joinable())
                _workerThread.join();
        }
    };

}
