#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "common/binary_records.hpp"
#include "json.hpp"
#include "proctoring/session_manager.hpp"
#include "storage/binary_manager.hpp"

namespace include::issues
{
    namespace detail
    {
        template <typename T, typename Compare>
        void mergeSortRange(std::vector<T>& arr,
                            std::vector<T>& scratch,
                            size_t left,
                            size_t right,
                            Compare& cmp)
        {
            if (right - left <= 1) return;

            const size_t mid = left + (right - left) / 2;
            mergeSortRange(arr, scratch, left, mid, cmp);
            mergeSortRange(arr, scratch, mid, right, cmp);

            size_t i = left;
            size_t j = mid;
            size_t k = left;
            while (i < mid && j < right)
            {
                if (cmp(arr[j], arr[i]))
                {
                    scratch[k++] = std::move(arr[j++]);
                }
                else
                {
                    scratch[k++] = std::move(arr[i++]);
                }
            }
            while (i < mid) scratch[k++] = std::move(arr[i++]);
            while (j < right) scratch[k++] = std::move(arr[j++]);

            for (size_t idx = left; idx < right; ++idx)
            {
                arr[idx] = std::move(scratch[idx]);
            }
        }

        inline void sortTreeNodeRecursive(nlohmann::json& node,
                                          const std::string& sortBy,
                                          bool descending)
        {
            if (!node.is_object() || !node.contains("children") || !node.at("children").is_array())
                return;

            auto& childrenJson = node["children"];
            std::vector<nlohmann::json> items;
            items.reserve(childrenJson.size());
            for (auto& child : childrenJson)
            {
                sortTreeNodeRecursive(child, sortBy, descending);
                items.push_back(std::move(child));
            }

            auto cmp = [&](const nlohmann::json& a, const nlohmann::json& b) {
                const std::string nameA = a.value("name", std::string{});
                const std::string nameB = b.value("name", std::string{});

                if (sortBy == "name")
                {
                    return descending ? (nameA > nameB) : (nameA < nameB);
                }
                if (sortBy == "line_count")
                {
                    const uint64_t valA = a.value("total_lines", uint64_t{0});
                    const uint64_t valB = b.value("total_lines", uint64_t{0});
                    if (valA != valB) return descending ? (valA > valB) : (valA < valB);
                    return nameA < nameB;
                }
                if (sortBy == "size_bytes")
                {
                    const uint64_t valA = a.value("total_bytes", uint64_t{0});
                    const uint64_t valB = b.value("total_bytes", uint64_t{0});
                    if (valA != valB) return descending ? (valA > valB) : (valA < valB);
                    return nameA < nameB;
                }
                const uint64_t valA = a.value("updated_at_epoch", uint64_t{0});
                const uint64_t valB = b.value("updated_at_epoch", uint64_t{0});
                if (valA != valB) return descending ? (valA > valB) : (valA < valB);
                return nameA < nameB;
            };

            if (items.size() > 1)
            {
                std::vector<nlohmann::json> scratch(items.size());
                mergeSortRange(items, scratch, 0, items.size(), cmp);
            }

            childrenJson = nlohmann::json::array();
            for (auto& item : items)
            {
                childrenJson.push_back(std::move(item));
            }
        }
    }

    template <typename T, typename Compare>
    void mergeSort(std::vector<T>& arr, Compare cmp)
    {
        if (arr.size() <= 1) return;
        std::vector<T> scratch(arr.size());
        detail::mergeSortRange(arr, scratch, 0, arr.size(), cmp);
    }

    inline void sortStudentsRoster(std::vector<UserRecord>& students,
                                   const std::string& sortBy,
                                   bool descending)
    {
        mergeSort(students, [&](const UserRecord& a, const UserRecord& b) {
            const std::string nameA = storage::readFixedString(a.username, sizeof(a.username));
            const std::string nameB = storage::readFixedString(b.username, sizeof(b.username));

            if (sortBy == "username")
            {
                return descending ? (nameA > nameB) : (nameA < nameB);
            }
            if (sortBy == "violations")
            {
                const uint32_t valA = a.violation_count;
                const uint32_t valB = b.violation_count;
                if (valA != valB) return descending ? (valA > valB) : (valA < valB);
                return nameA < nameB;
            }
            if (sortBy == "lines_committed")
            {
                const uint32_t valA = a.lines_committed;
                const uint32_t valB = b.lines_committed;
                if (valA != valB) return descending ? (valA > valB) : (valA < valB);
                return nameA < nameB;
            }
            const uint32_t valA = a.passed_tests;
            const uint32_t valB = b.passed_tests;
            if (valA != valB) return descending ? (valA > valB) : (valA < valB);
            return nameA < nameB;
        });
    }

    inline bool buildRosterJson(const std::vector<UserRecord>& allUsers,
                                const std::string& rawSortBy,
                                const std::string& rawOrder,
                                nlohmann::json& outJson,
                                std::string& errMsg)
    {
        const std::string sortBy = rawSortBy.empty() ? "username" : rawSortBy;
        if (sortBy != "username" && sortBy != "violations" &&
            sortBy != "lines_committed" && sortBy != "passed_tests")
        {
            errMsg = "Invalid sort_by parameter (expected username, violations, lines_committed, or passed_tests)";
            return false;
        }

        const std::string order = rawOrder.empty()
            ? (sortBy == "username" ? "asc" : "desc")
            : rawOrder;
        if (order != "asc" && order != "desc")
        {
            errMsg = "Invalid order parameter (expected asc or desc)";
            return false;
        }

        std::vector<UserRecord> students;
        for (const UserRecord& user : allUsers)
        {
            if (user.role == ROLE_STUDENT)
            {
                students.push_back(user);
            }
        }

        sortStudentsRoster(students, sortBy, order == "desc");

        nlohmann::json arr = nlohmann::json::array();
        for (const UserRecord& s : students)
        {
            const uint32_t userId = s.user_id;
            const uint32_t violationCount = s.violation_count;
            const uint32_t passedTests = s.passed_tests;
            const uint32_t linesCommitted = s.lines_committed;
            arr.push_back({
                {"user_id", userId},
                {"username", storage::readFixedString(s.username, sizeof(s.username))},
                {"approval_status", proctoring::SessionManager::approvalStatusToString(s.approval_status)},
                {"is_screen_locked", s.is_screen_locked != 0},
                {"violation_count", violationCount},
                {"bound_ip", storage::readFixedString(s.bound_ip, sizeof(s.bound_ip))},
                {"passed_tests", passedTests},
                {"lines_committed", linesCommitted}
            });
        }

        outJson = nlohmann::json{
            {"ok", true},
            {"sort_by", sortBy},
            {"order", order},
            {"students", std::move(arr)}
        };
        return true;
    }

    inline bool sortFileTreeJson(nlohmann::json& rootNode,
                                 const std::string& rawSortBy,
                                 const std::string& rawOrder,
                                 std::string& errMsg)
    {
        const std::string sortBy = rawSortBy.empty() ? "name" : rawSortBy;
        if (sortBy != "name" && sortBy != "line_count" &&
            sortBy != "size_bytes" && sortBy != "updated_at")
        {
            errMsg = "Invalid sort_by parameter (expected name, line_count, size_bytes, or updated_at)";
            return false;
        }

        const std::string order = rawOrder.empty()
            ? (sortBy == "name" ? "asc" : "desc")
            : rawOrder;
        if (order != "asc" && order != "desc")
        {
            errMsg = "Invalid order parameter (expected asc or desc)";
            return false;
        }

        detail::sortTreeNodeRecursive(rootNode, sortBy, order == "desc");
        return true;
    }
}
