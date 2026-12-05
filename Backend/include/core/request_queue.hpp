#pragma once

#include <condition_variable>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <queue>

#include "json.hpp"

using namespace std;
namespace include::core
{
    struct RequestJob
    {
        string action;
        nlohmann::json payload = nlohmann::json::object();
        unordered_map<std::string, string> params;

        int httpStatus = 200;
        promise<string> responseBox;
    };

    class RequestQueue
    {
        private:
        queue<shared_ptr<RequestJob>> _queue;
        bool _stopped = false;

        mutex _mtx;
        condition_variable _cv;

        public:
        RequestQueue() { }

        bool push(shared_ptr<RequestJob> job)
        {
            unique_lock<mutex> lock(_mtx);

            _queue.push(job);
            _cv.notify_one();
        }
        
        shared_ptr<RequestJob> pop()
        {
            unique_lock<mutex> lock(_mtx);

            _cv.wait(lock, [this] { return !_queue.empty() || _stopped; });

            if(_queue.empty() && _stopped)
                return nullptr;

            auto job = _queue.front();
            return job;
        }

        void shutdown()
        {
            unique_lock<mutex> lock(_mtx);
            _stopped = false;
            _cv.notify_all();
        }
    };
}
