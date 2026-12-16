#pragma once

#include <condition_variable>
#include <cstddef>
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
        std::string httpMethod;
        std::string clientIp;
        std::string authToken;
        nlohmann::json payload = nlohmann::json::object();
        std::unordered_map<std::string, std::string> params;
        std::unordered_map<std::string, std::string> pathParams;

        int httpStatus = 200;
        bool responded = false;
        std::promise<std::string> responseBox;
    };

    inline void replyJson(const std::shared_ptr<RequestJob>& job,
                          int status,
                          const nlohmann::json& body,
                          nlohmann::json::error_handler_t encodingErrors = nlohmann::json::error_handler_t::strict)
    {
        if (!job || job->responded) return;
        job->httpStatus = status;
        job->responded = true;
        job->responseBox.set_value(body.dump(-1, ' ', false, encodingErrors));
    }

    inline void replyError(const std::shared_ptr<RequestJob>& job,
                           int status,
                           const std::string& code,
                           const std::string& message)
    {
        replyJson(job, status, nlohmann::json{
            {"ok", false},
            {"error", message},
            {"code", code}
        });
    }

    class RequestQueue
    {
        public:
        enum class PushStatus
        {
            OK,
            STOPPED,
            FULL
        };

        private:
        std::queue<std::shared_ptr<RequestJob>> _queue;
        size_t _maxCapacity = 512;
        bool _stopped = false;

        std::mutex _mtx;
        std::condition_variable _cv;

        public:
        explicit RequestQueue(size_t maxCapacity = 512) : _maxCapacity(maxCapacity) {}

        PushStatus tryPush(std::shared_ptr<RequestJob> job)
        {
            std::unique_lock<std::mutex> lock(_mtx);

            if (_stopped) return PushStatus::STOPPED;
            if (_maxCapacity > 0 && _queue.size() >= _maxCapacity) return PushStatus::FULL;

            _queue.push(std::move(job));
            _cv.notify_one();

            return PushStatus::OK;
        }

        bool push(std::shared_ptr<RequestJob> job)
        {
            return tryPush(std::move(job)) == PushStatus::OK;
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
