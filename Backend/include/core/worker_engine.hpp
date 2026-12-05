#pragma once

#include <exception>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <unordered_map>

#include "core/request_queue.hpp"

// ============================================================================
// Single-Thread Worker Engine (The Chef) — Person A
// ============================================================================
// Unity / C# Mental Model:
//   - `using Handler = std::function<void(std::shared_ptr<RequestJob>)>;`
//       ~= `Action<RequestJob>` delegate
//   - `RequestQueue& _queue`
//       ~= Holding a reference to the queue (no copy!)
//   - `std::unordered_map<std::string, Handler> _handlers`
//       ~= `Dictionary<string, Action<RequestJob>>` routing table
//   - `std::thread _workerThread`
//       ~= `System.Threading.Thread` running `runLoop()`
// ============================================================================

namespace include::core
{
    using Handler = std::function<void(std::shared_ptr<RequestJob>)>;

    class WorkerEngine
    {
        private:
        RequestQueue _queue;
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
                    });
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
            _workerThread = std::thread(runLoop, this);
        }

        void stop()
        {
            if(!_running) return;

            _running = false;
            _queue.shutdown();

            if(_workerThread.joinable())
                _workerThread.join();
        }
    }

    // TODO(Abdullah): Implement `class WorkerEngine`:
    //   Private fields:
    //     - RequestQueue& _queue;
    //     - std::thread _workerThread;
    //     - std::unordered_map<std::string, Handler> _handlers;
    //     - bool _running = false;
    //
    //   Private method:
    //     - void runLoop():
    //         Loop forever:
    //           1. auto job = _queue.pop();
    //           2. if (!job) break; // shutdown() returned nullptr
    //           3. Look up `job->action` in `_handlers`:
    //              - If found: run `it->second(job)` inside try/catch(...)
    //              - If NOT found: set `job->httpStatus = 404` and
    //                `job->responseBox.set_value(nlohmann::json{{"ok", false}, {"error", "Unknown action"}}.dump())`
    //
    //   Public methods:
    //     1. explicit WorkerEngine(RequestQueue& queue) : _queue(queue) {}
    //     2. ~WorkerEngine() { stop(); }
    //     3. void registerHandler(const std::string& action, Handler handler)
    //     4. void start()   // If !_running: _running = true; _workerThread = std::thread(&WorkerEngine::runLoop, this);
    //     5. void stop()    // If _running: _running = false; _queue.shutdown(); if (_workerThread.joinable()) _workerThread.join();

} // namespace include::core
