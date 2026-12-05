#pragma once

#include <condition_variable>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <queue>

#include "json.hpp"

namespace include::core
{
    struct RequestJob
    {
        std::string action;
        nlohmann::json payload = nlohmann::json::object();
        std::unordered_map<std::string, std::string> params;

        int httpStatus = 200;
        std::promise<std::string> responseBox;
    };

    class RequestQueue
    {
        private:
        std::queue<std::shared_ptr<RequestJob>> _queue;
        bool _stopped = false;

        std::mutex _mtx;
        std::condition_variable _cv;

        public:
        RequestQueue() = default;

        bool push(std::shared_ptr<RequestJob> job)
        {
            std::unique_lock<std::mutex> lock(_mtx);

            if (_stopped) return false;

            _queue.push(std::move(job));
            _cv.notify_one();

            return true;
        }
        
        std::shared_ptr<RequestJob> pop()
        {
            std::unique_lock<std::mutex> lock(_mtx);

            _cv.wait(lock, [this] { return !_queue.empty() || _stopped; });

            if (_queue.empty() && _stopped) return nullptr;

            auto job = std::move(_queue.front());
            _queue.pop();

            return job;
        }

        void shutdown()
        {
            std::unique_lock<std::mutex> lock(_mtx);
            _stopped = true;
            _cv.notify_all();
        }
    };
}
