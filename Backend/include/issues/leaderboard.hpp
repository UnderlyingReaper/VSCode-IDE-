#pragma once

#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "common/binary_records.hpp"
#include "json.hpp"
#include "storage/binary_manager.hpp"

namespace include::issues
{
    struct ScoreEntry
    {
        uint32_t user_id = 0;
        std::string username;
        uint32_t passed_tests = 0;
        uint32_t lines_committed = 0;
        uint32_t violation_count = 0;
    };

    struct ScoreEntryComparator
    {
        bool operator()(const ScoreEntry& a, const ScoreEntry& b) const
        {
            if (a.passed_tests != b.passed_tests) return a.passed_tests > b.passed_tests;
            if (a.lines_committed != b.lines_committed) return a.lines_committed > b.lines_committed;
            if (a.username != b.username) return a.username < b.username;
            return a.user_id < b.user_id;
        }
    };

    class Leaderboard
    {
    private:
        std::set<ScoreEntry, ScoreEntryComparator> board_;
        std::unordered_map<uint32_t, ScoreEntry> entriesByUserId_;

        static ScoreEntry toEntry(const UserRecord& user)
        {
            ScoreEntry entry;
            entry.user_id = user.user_id;
            entry.username = storage::readFixedString(user.username, sizeof(user.username));
            entry.passed_tests = user.passed_tests;
            entry.lines_committed = user.lines_committed;
            entry.violation_count = user.violation_count;
            return entry;
        }

    public:
        Leaderboard() = default;

        void rebuild(const std::vector<UserRecord>& users)
        {
            board_.clear();
            entriesByUserId_.clear();
            for (const UserRecord& user : users)
            {
                upsertStudent(user);
            }
        }

        void upsertStudent(const UserRecord& user)
        {
            if (user.role != ROLE_STUDENT) return;
            const uint32_t uid = user.user_id;
            auto it = entriesByUserId_.find(uid);
            if (it != entriesByUserId_.end())
            {
                board_.erase(it->second);
            }
            ScoreEntry entry = toEntry(user);
            entriesByUserId_[uid] = entry;
            board_.insert(std::move(entry));
        }

        void removeStudent(uint32_t userId)
        {
            auto it = entriesByUserId_.find(userId);
            if (it == entriesByUserId_.end()) return;
            board_.erase(it->second);
            entriesByUserId_.erase(it);
        }

        size_t size() const { return board_.size(); }

        nlohmann::json toJson() const
        {
            nlohmann::json arr = nlohmann::json::array();
            uint32_t rank = 1;
            for (const ScoreEntry& entry : board_)
            {
                arr.push_back({
                    {"rank", rank++},
                    {"username", entry.username},
                    {"passed_tests", entry.passed_tests},
                    {"lines_committed", entry.lines_committed},
                    {"violation_count", entry.violation_count}
                });
            }
            return nlohmann::json{{"ok", true}, {"entries", std::move(arr)}};
        }
    };
}
