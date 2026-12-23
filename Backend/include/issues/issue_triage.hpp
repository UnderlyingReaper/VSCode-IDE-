#pragma once

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <queue>
#include <string>
#include <vector>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "common/binary_records.hpp"
#include "json.hpp"
#include "storage/binary_manager.hpp"

namespace include::issues
{
    struct SeverityComparator
    {
        bool operator()(const IssueRecord& lhs, const IssueRecord& rhs) const
        {
            const uint8_t lSev = lhs.severity;
            const uint8_t rSev = rhs.severity;
            if (lSev != rSev) return lSev < rSev;

            const uint64_t lTs = lhs.created_at_epoch;
            const uint64_t rTs = rhs.created_at_epoch;
            if (lTs != rTs) return lTs < rTs;

            const uint32_t lId = lhs.issue_id;
            const uint32_t rId = rhs.issue_id;
            return lId < rId;
        }
    };

    class IssueTriage
    {
    public:
        using GitHubSyncHook = std::function<int32_t(const std::string&,
                                                     const std::string&,
                                                     const std::string&,
                                                     const std::string&)>;

    private:
        std::string filePath_;
        std::vector<IssueRecord> allIssues_;
        std::priority_queue<IssueRecord, std::vector<IssueRecord>, SeverityComparator> maxHeap_;
        GitHubSyncHook githubSyncHook_;

        static uint64_t currentEpochSeconds()
        {
            const auto now = std::chrono::system_clock::now();
            return static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count());
        }

        static bool isValidRepoSlug(const std::string& slug)
        {
            const size_t slash = slug.find('/');
            if (slash == std::string::npos || slash == 0 || slash + 1 >= slug.size())
                return false;
            if (slug.find('/', slash + 1) != std::string::npos)
                return false;

            auto validPart = [](const std::string& part) {
                if (part.empty() || part == "." || part == "..") return false;
                for (unsigned char ch : part)
                {
                    const bool ok = std::isalnum(ch) || ch == '_' || ch == '.' || ch == '-';
                    if (!ok) return false;
                }
                return true;
            };

            return validPart(slug.substr(0, slash)) && validPart(slug.substr(slash + 1));
        }

        static bool isSafePat(const std::string& pat)
        {
            if (pat.empty()) return false;
            for (unsigned char ch : pat)
            {
                if (ch == '\r' || ch == '\n' || ch == '"' || ch == '\\' || ch < 0x20 || ch == 0x7f)
                    return false;
            }
            return true;
        }

        static bool writeAllFd(int fd, const char* data, size_t len)
        {
#ifndef _WIN32
            size_t written = 0;
            while (written < len)
            {
                const ssize_t n = ::write(fd, data + written, len - written);
                if (n <= 0) return false;
                written += static_cast<size_t>(n);
            }
            return true;
#else
            (void)fd;
            (void)data;
            (void)len;
            return false;
#endif
        }

        int32_t syncIssueToGitHub(const std::string& slug,
                                  const std::string& pat,
                                  const std::string& title,
                                  const std::string& body) const
        {
            if (!isValidRepoSlug(slug) || !isSafePat(pat)) return -1;

            if (githubSyncHook_)
            {
                return githubSyncHook_(slug, pat, title, body);
            }

#ifndef _WIN32
            char cfgTemplate[] = "/tmp/codeforge_gh_XXXXXX";
            const int cfgFd = ::mkstemp(cfgTemplate);
            if (cfgFd < 0) return -1;
            ::fchmod(cfgFd, S_IRUSR | S_IWUSR);

            const std::string cfgContent =
                "header = \"Authorization: Bearer " + pat + "\"\n"
                "header = \"Accept: application/vnd.github+json\"\n"
                "header = \"User-Agent: CodeForge\"\n"
                "header = \"X-GitHub-Api-Version: 2022-11-28\"\n"
                "header = \"Content-Type: application/json\"\n";
            const bool cfgWritten = writeAllFd(cfgFd, cfgContent.data(), cfgContent.size());
            ::close(cfgFd);
            if (!cfgWritten)
            {
                ::unlink(cfgTemplate);
                return -1;
            }

            int stdinPipe[2] = {-1, -1};
            int stdoutPipe[2] = {-1, -1};
            if (::pipe(stdinPipe) != 0 || ::pipe(stdoutPipe) != 0)
            {
                if (stdinPipe[0] >= 0) ::close(stdinPipe[0]);
                if (stdinPipe[1] >= 0) ::close(stdinPipe[1]);
                if (stdoutPipe[0] >= 0) ::close(stdoutPipe[0]);
                if (stdoutPipe[1] >= 0) ::close(stdoutPipe[1]);
                ::unlink(cfgTemplate);
                return -1;
            }

            const std::string url = "https://api.github.com/repos/" + slug + "/issues";
            const pid_t pid = ::fork();
            if (pid < 0)
            {
                ::close(stdinPipe[0]);
                ::close(stdinPipe[1]);
                ::close(stdoutPipe[0]);
                ::close(stdoutPipe[1]);
                ::unlink(cfgTemplate);
                return -1;
            }

            if (pid == 0)
            {
                ::dup2(stdinPipe[0], STDIN_FILENO);
                ::dup2(stdoutPipe[1], STDOUT_FILENO);
                const int devNull = ::open("/dev/null", O_WRONLY);
                if (devNull >= 0)
                {
                    ::dup2(devNull, STDERR_FILENO);
                    ::close(devNull);
                }
                ::close(stdinPipe[0]);
                ::close(stdinPipe[1]);
                ::close(stdoutPipe[0]);
                ::close(stdoutPipe[1]);

                char* argv[] = {
                    const_cast<char*>("curl"),
                    const_cast<char*>("-sS"),
                    const_cast<char*>("--max-time"),
                    const_cast<char*>("5"),
                    const_cast<char*>("-K"),
                    cfgTemplate,
                    const_cast<char*>("-X"),
                    const_cast<char*>("POST"),
                    const_cast<char*>("--data-binary"),
                    const_cast<char*>("@-"),
                    const_cast<char*>(url.c_str()),
                    nullptr
                };
                ::execvp("curl", argv);
                ::_exit(127);
            }

            ::close(stdinPipe[0]);
            ::close(stdoutPipe[1]);

            const std::string payload = nlohmann::json{{"title", title}, {"body", body}}.dump();
            writeAllFd(stdinPipe[1], payload.data(), payload.size());
            ::close(stdinPipe[1]);

            std::string response;
            char buf[4096];
            constexpr size_t maxBytes = 65536;
            while (response.size() < maxBytes)
            {
                const ssize_t n = ::read(stdoutPipe[0], buf, sizeof(buf));
                if (n <= 0) break;
                const size_t take = std::min(static_cast<size_t>(n), maxBytes - response.size());
                response.append(buf, take);
            }
            ::close(stdoutPipe[0]);

            int status = 0;
            ::waitpid(pid, &status, 0);
            ::unlink(cfgTemplate);

            if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) return -1;

            try
            {
                const nlohmann::json parsed = nlohmann::json::parse(response);
                if (parsed.is_object() && parsed.contains("number") && parsed.at("number").is_number_integer())
                {
                    const int64_t num = parsed.at("number").get<int64_t>();
                    if (num > 0 && num <= 2147483647LL) return static_cast<int32_t>(num);
                }
            }
            catch (const std::exception&)
            {
                return -1;
            }
            return -1;
#else
            (void)title;
            (void)body;
            return -1;
#endif
        }

        void rebuildHeap()
        {
            while (!maxHeap_.empty()) maxHeap_.pop();
            for (const IssueRecord& rec : allIssues_)
            {
                if (rec.is_open != 0)
                {
                    maxHeap_.push(rec);
                }
            }
        }

    public:
        IssueTriage() = default;

        void init(const std::string& path)
        {
            filePath_ = path;
            allIssues_ = storage::readAllRecords<IssueRecord>(filePath_);
            storage::setPrivateFilePermissions(filePath_);
            rebuildHeap();
        }

        void setGitHubSyncHook(GitHubSyncHook hook)
        {
            githubSyncHook_ = std::move(hook);
        }

        bool createIssue(const std::string& author,
                         const std::string& title,
                         const std::string& body,
                         int rawSeverity,
                         bool isProctorAlert,
                         bool syncGithub,
                         const ConfigRecord& cfg,
                         IssueRecord& outRec,
                         std::string& errMsg)
        {
            if (title.empty() || title.size() >= sizeof(IssueRecord::title))
            {
                errMsg = "Field 'title' must be 1-127 characters";
                return false;
            }
            if (body.size() >= sizeof(IssueRecord::body))
            {
                errMsg = "Field 'body' exceeds max length (255)";
                return false;
            }

            const int clamped = std::max(1, std::min(100, rawSeverity));

            IssueRecord rec{};
            rec.issue_id = static_cast<uint32_t>(allIssues_.size());
            rec.github_issue_number = -1;
            rec.severity = static_cast<uint8_t>(clamped);
            rec.is_open = 1;
            rec.is_proctor_alert = isProctorAlert ? 1 : 0;
            storage::copyFixedString(rec.author, sizeof(rec.author), author);
            storage::copyFixedString(rec.title, sizeof(rec.title), title);
            storage::copyFixedString(rec.body, sizeof(rec.body), body);
            rec.created_at_epoch = currentEpochSeconds();

            try
            {
                storage::appendRecord<IssueRecord>(filePath_, rec);
            }
            catch (const std::exception&)
            {
                errMsg = "Failed to persist issue record";
                return false;
            }

            allIssues_.push_back(rec);
            maxHeap_.push(rec);

            if (syncGithub && !isProctorAlert && cfg.github_sync_and_bots_mode > 0)
            {
                const std::string slug = storage::readFixedString(cfg.github_repo_slug, sizeof(cfg.github_repo_slug));
                const std::string pat = storage::readFixedString(cfg.github_pat, sizeof(cfg.github_pat));
                if (!slug.empty() && !pat.empty())
                {
                    const int32_t ghNum = syncIssueToGitHub(slug, pat, title, body);
                    if (ghNum > 0)
                    {
                        rec.github_issue_number = ghNum;
                        const uint32_t idx = rec.issue_id;
                        if (storage::updateRecordAt<IssueRecord>(filePath_, idx, rec))
                        {
                            allIssues_[idx] = rec;
                            rebuildHeap();
                        }
                    }
                }
            }

            outRec = rec;
            return true;
        }

        bool createProctorAlert(const std::string& username,
                                const std::string& reason,
                                const std::string& details)
        {
            ConfigRecord dummyCfg{};
            IssueRecord created{};
            std::string errMsg;
            std::string title = "Violation: " + username + " " + reason;
            if (title.size() >= sizeof(IssueRecord::title))
                title.resize(sizeof(IssueRecord::title) - 1);
            std::string body = details;
            if (body.size() >= sizeof(IssueRecord::body))
                body.resize(sizeof(IssueRecord::body) - 1);
            return createIssue("SYSTEM", title, body, 95, true, false, dummyCfg, created, errMsg);
        }

        std::vector<IssueRecord> listIssues(bool includeProctorAlerts, bool includeClosed) const
        {
            std::vector<IssueRecord> result;
            auto copyHeap = maxHeap_;
            while (!copyHeap.empty())
            {
                const IssueRecord rec = copyHeap.top();
                copyHeap.pop();
                if (!includeProctorAlerts && rec.is_proctor_alert != 0) continue;
                result.push_back(rec);
            }

            if (includeClosed)
            {
                std::vector<IssueRecord> closed;
                for (const IssueRecord& rec : allIssues_)
                {
                    if (rec.is_open != 0) continue;
                    if (!includeProctorAlerts && rec.is_proctor_alert != 0) continue;
                    closed.push_back(rec);
                }
                SeverityComparator cmp;
                std::sort(closed.begin(), closed.end(), [&cmp](const IssueRecord& a, const IssueRecord& b) {
                    return cmp(b, a);
                });
                result.insert(result.end(), closed.begin(), closed.end());
            }

            return result;
        }

        bool resolveIssue(uint32_t issueId,
                          IssueRecord& outRec,
                          std::string& errCode,
                          std::string& errMsg)
        {
            if (issueId >= allIssues_.size())
            {
                errCode = "NOT_FOUND";
                errMsg = "Issue not found";
                return false;
            }

            IssueRecord next = allIssues_[issueId];
            next.is_open = 0;

            if (!storage::updateRecordAt<IssueRecord>(filePath_, issueId, next))
            {
                errCode = "INTERNAL_ERROR";
                errMsg = "Failed to persist issue resolution";
                return false;
            }

            allIssues_[issueId] = next;
            rebuildHeap();
            outRec = next;
            return true;
        }

        static nlohmann::json issueToJson(const IssueRecord& rec)
        {
            const uint32_t issueId = rec.issue_id;
            const int32_t ghNum = rec.github_issue_number;
            const uint8_t severity = rec.severity;
            const uint64_t createdAt = rec.created_at_epoch;

            return nlohmann::json{
                {"issue_id", issueId},
                {"github_issue_number", ghNum},
                {"severity", severity},
                {"is_open", rec.is_open != 0},
                {"is_proctor_alert", rec.is_proctor_alert != 0},
                {"author", storage::readFixedString(rec.author, sizeof(rec.author))},
                {"title", storage::readFixedString(rec.title, sizeof(rec.title))},
                {"body", storage::readFixedString(rec.body, sizeof(rec.body))},
                {"created_at_epoch", createdAt}
            };
        }

        nlohmann::json toIssuesJson(bool includeProctorAlerts, bool includeClosed) const
        {
            nlohmann::json arr = nlohmann::json::array();
            for (const IssueRecord& rec : listIssues(includeProctorAlerts, includeClosed))
            {
                arr.push_back(issueToJson(rec));
            }
            return nlohmann::json{{"ok", true}, {"issues", std::move(arr)}};
        }

        const std::vector<IssueRecord>& getAllIssues() const { return allIssues_; }
    };
}
