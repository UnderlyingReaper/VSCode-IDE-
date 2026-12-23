#pragma once

#include <algorithm>
#include <array>
#include <bitset>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "common/binary_records.hpp"
#include "json.hpp"
#include "storage/binary_manager.hpp"

namespace include::proctoring
{
    struct LinterViolation
    {
        std::string file;
        uint32_t line = 0;
        std::string token;
        std::string reason;
    };

    class LinterGuard
    {
    public:
        static constexpr size_t BLOOM_BITS = 8192;

    private:
        std::string filePath_;
        std::vector<BlacklistRecord> rules_;
        std::bitset<BLOOM_BITS> bloomBits_;
        std::unordered_set<std::string> exactBlacklist_;
        std::unordered_map<std::string, uint32_t> activeTokenToId_;

        static constexpr std::array<uint32_t, 3> HASH_SEEDS = {
            2166136261u,
            0x9e3779b9u,
            0x85ebca6bu
        };

        static uint32_t hashToken(const std::string& token, uint32_t seed)
        {
            uint32_t h = seed;
            for (unsigned char ch : token)
            {
                h ^= static_cast<uint32_t>(ch);
                h *= 16777619u;
            }
            h ^= h >> 16;
            h *= 0x85ebca6bu;
            h ^= h >> 13;
            h *= 0xc2b2ae35u;
            h ^= h >> 16;
            return h;
        }

        static std::string trimCopy(const std::string& s)
        {
            size_t start = 0;
            while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start])))
                ++start;
            size_t end = s.size();
            while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1])))
                --end;
            return s.substr(start, end - start);
        }

        static bool hasControlChars(const std::string& s)
        {
            for (unsigned char ch : s)
            {
                if (ch < 0x20 || ch == 0x7f) return true;
            }
            return false;
        }

        static bool isIdentStart(char ch)
        {
            const unsigned char u = static_cast<unsigned char>(ch);
            return std::isalpha(u) || ch == '_';
        }

        static bool isIdentChar(char ch)
        {
            const unsigned char u = static_cast<unsigned char>(ch);
            return std::isalnum(u) || ch == '_';
        }

        static std::string toLowerCopy(const std::string& s)
        {
            std::string out = s;
            for (char& ch : out)
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            return out;
        }

        static std::string stripCommentsAndStrings(const std::string& rawLine,
                                                   bool& inBlockComment,
                                                   bool& inString,
                                                   bool& inChar,
                                                   bool& stringEscaped,
                                                   bool& charEscaped,
                                                   bool& isIncludeLine)
        {
            std::string clean;
            clean.reserve(rawLine.size());

            bool seenNonSpace = false;
            bool includeDirective = false;

            size_t i = 0;
            while (i < rawLine.size())
            {
                const char ch = rawLine[i];
                const char next = (i + 1 < rawLine.size()) ? rawLine[i + 1] : '\0';

                if (inBlockComment)
                {
                    if (ch == '*' && next == '/')
                    {
                        inBlockComment = false;
                        clean.push_back(' ');
                        clean.push_back(' ');
                        i += 2;
                    }
                    else
                    {
                        clean.push_back(' ');
                        ++i;
                    }
                    continue;
                }

                if (inString)
                {
                    if (stringEscaped)
                    {
                        stringEscaped = false;
                    }
                    else if (ch == '\\')
                    {
                        stringEscaped = true;
                    }
                    else if (ch == '"')
                    {
                        inString = false;
                    }
                    clean.push_back(includeDirective ? ch : ' ');
                    ++i;
                    continue;
                }

                if (inChar)
                {
                    if (charEscaped)
                    {
                        charEscaped = false;
                    }
                    else if (ch == '\\')
                    {
                        charEscaped = true;
                    }
                    else if (ch == '\'')
                    {
                        inChar = false;
                    }
                    clean.push_back(' ');
                    ++i;
                    continue;
                }

                if (ch == '/' && next == '/')
                {
                    break;
                }
                if (ch == '/' && next == '*')
                {
                    inBlockComment = true;
                    clean.push_back(' ');
                    clean.push_back(' ');
                    i += 2;
                    continue;
                }

                if (!seenNonSpace && !std::isspace(static_cast<unsigned char>(ch)))
                {
                    seenNonSpace = true;
                    if (ch == '#')
                    {
                        size_t j = i + 1;
                        while (j < rawLine.size() && (rawLine[j] == ' ' || rawLine[j] == '\t'))
                            ++j;
                        if (rawLine.compare(j, 7, "include") == 0)
                        {
                            const char after = (j + 7 < rawLine.size()) ? rawLine[j + 7] : ' ';
                            if (!isIdentChar(after))
                                includeDirective = true;
                        }
                    }
                }

                if (ch == '"')
                {
                    inString = true;
                    stringEscaped = false;
                    clean.push_back(includeDirective ? ch : ' ');
                    ++i;
                    continue;
                }
                if (ch == '\'')
                {
                    inChar = true;
                    charEscaped = false;
                    clean.push_back(' ');
                    ++i;
                    continue;
                }

                clean.push_back(ch);
                ++i;
            }

            isIncludeLine = includeDirective;
            return clean;
        }

        static std::vector<std::string> extractCandidates(const std::string& cleanLine, bool isIncludeLine)
        {
            std::vector<std::string> candidates;
            const size_t n = cleanLine.size();
            size_t i = 0;

            while (i < n)
            {
                const char ch = cleanLine[i];

                if (ch == '<')
                {
                    size_t j = i + 1;
                    while (j < n && cleanLine[j] != '>')
                        ++j;
                    if (j < n)
                    {
                        const std::string inner = trimCopy(cleanLine.substr(i + 1, j - i - 1));
                        if (!inner.empty())
                        {
                            bool validHeader = true;
                            for (unsigned char hc : inner)
                            {
                                const bool ok = std::isalnum(hc) || hc == '_' || hc == '.' ||
                                                hc == '/' || hc == '+' || hc == '-';
                                if (!ok)
                                {
                                    validHeader = false;
                                    break;
                                }
                            }
                            if (validHeader)
                            {
                                candidates.push_back("<" + inner + ">");
                                i = j + 1;
                                continue;
                            }
                        }
                    }
                }

                if (isIncludeLine && ch == '"')
                {
                    size_t j = i + 1;
                    while (j < n && cleanLine[j] != '"')
                        ++j;
                    if (j < n)
                    {
                        const std::string inner = trimCopy(cleanLine.substr(i + 1, j - i - 1));
                        if (!inner.empty())
                        {
                            candidates.push_back("\"" + inner + "\"");
                            candidates.push_back("<" + inner + ">");
                        }
                        i = j + 1;
                        continue;
                    }
                }

                if (isIdentStart(ch))
                {
                    const size_t start = i;
                    size_t cur = i;
                    while (true)
                    {
                        while (cur < n && isIdentChar(cleanLine[cur]))
                            ++cur;
                        if (cur + 2 < n && cleanLine[cur] == ':' && cleanLine[cur + 1] == ':' &&
                            isIdentStart(cleanLine[cur + 2]))
                        {
                            cur += 2;
                            continue;
                        }
                        break;
                    }

                    const std::string fullIdent = cleanLine.substr(start, cur - start);
                    candidates.push_back(fullIdent);

                    size_t afterSpace = cur;
                    while (afterSpace < n && (cleanLine[afterSpace] == ' ' || cleanLine[afterSpace] == '\t'))
                        ++afterSpace;
                    const bool followedByParen = (afterSpace < n && cleanLine[afterSpace] == '(');
                    if (followedByParen)
                    {
                        candidates.push_back(fullIdent + "(");
                    }

                    const size_t lastSep = fullIdent.rfind("::");
                    if (lastSep != std::string::npos)
                    {
                        const std::string tail = fullIdent.substr(lastSep + 2);
                        if (!tail.empty())
                        {
                            candidates.push_back(tail);
                            if (followedByParen)
                                candidates.push_back(tail + "(");
                        }
                    }

                    i = cur;
                    continue;
                }

                ++i;
            }

            return candidates;
        }

        void insertIntoFilter(const std::string& token, uint32_t tokenId)
        {
            for (uint32_t seed : HASH_SEEDS)
            {
                bloomBits_.set(hashToken(token, seed) % BLOOM_BITS);
            }
            exactBlacklist_.insert(token);
            activeTokenToId_[token] = tokenId;
        }

        void seedDefaults()
        {
            static const std::array<std::pair<const char*, const char*>, 9> defaults = {{
                {"std::stack", "STL std::stack is banned during DSA exam"},
                {"std::priority_queue", "STL std::priority_queue is banned during DSA exam"},
                {"<stack>", "STL <stack> header is banned during DSA exam"},
                {"<queue>", "STL <queue> header is banned during DSA exam"},
                {"<sys/socket.h>", "Network socket header <sys/socket.h> is blocked"},
                {"<netinet/in.h>", "Network header <netinet/in.h> is blocked"},
                {"system(", "Process invocation via system() is blocked"},
                {"popen(", "Shell pipe invocation via popen() is blocked"},
                {"fork(", "Process spawning via fork() is blocked"}
            }};

            for (const auto& entry : defaults)
            {
                BlacklistRecord rec{};
                rec.token_id = static_cast<uint32_t>(rules_.size());
                rec.is_active = 1;
                storage::copyFixedString(rec.token, sizeof(rec.token), entry.first);
                storage::copyFixedString(rec.reason, sizeof(rec.reason), entry.second);
                storage::appendRecord<BlacklistRecord>(filePath_, rec);
                rules_.push_back(rec);
            }
        }

    public:
        LinterGuard() = default;

        void init(const std::string& path)
        {
            filePath_ = path;
            rules_ = storage::readAllRecords<BlacklistRecord>(filePath_);
            if (rules_.empty())
            {
                seedDefaults();
            }
            storage::setPrivateFilePermissions(filePath_);
            rebuildFilter();
        }

        void rebuildFilter()
        {
            bloomBits_.reset();
            exactBlacklist_.clear();
            activeTokenToId_.clear();

            for (const BlacklistRecord& rec : rules_)
            {
                if (rec.is_active == 0) continue;
                const uint32_t tokenId = rec.token_id;
                const std::string token = storage::readFixedString(rec.token, sizeof(rec.token));
                if (!token.empty())
                {
                    insertIntoFilter(token, tokenId);
                }
            }
        }

        bool mightContain(const std::string& token) const
        {
            for (uint32_t seed : HASH_SEEDS)
            {
                if (!bloomBits_.test(hashToken(token, seed) % BLOOM_BITS))
                    return false;
            }
            return true;
        }

        bool isExactBlacklisted(const std::string& token) const
        {
            return exactBlacklist_.count(token) > 0;
        }

        static bool isNetworkOrProcessToken(const std::string& token)
        {
            if (token == "<sys/socket.h>" || token == "<netinet/in.h>" ||
                token == "system(" || token == "popen(" || token == "fork(")
            {
                return true;
            }
            const std::string lower = toLowerCopy(token);
            return lower.find("socket") != std::string::npos ||
                   lower.find("netinet") != std::string::npos ||
                   lower.find("arpa/inet") != std::string::npos ||
                   lower.find("netdb") != std::string::npos ||
                   lower.find("system(") != std::string::npos ||
                   lower.find("popen(") != std::string::npos ||
                   lower.find("fork(") != std::string::npos ||
                   lower.find("exec") != std::string::npos;
        }

        std::vector<LinterViolation> scanSourceCode(const std::string& code,
                                                    bool strictDsaLinter,
                                                    bool enforceNetworkLock,
                                                    const std::string& filename = "") const
        {
            std::vector<LinterViolation> violations;
            if (!strictDsaLinter && !enforceNetworkLock) return violations;

            bool inBlockComment = false;
            bool inString = false;
            bool inChar = false;
            bool stringEscaped = false;
            bool charEscaped = false;

            uint32_t lineNo = 0;
            size_t pos = 0;
            while (pos <= code.size())
            {
                const size_t newline = code.find('\n', pos);
                std::string rawLine = (newline == std::string::npos)
                    ? code.substr(pos)
                    : code.substr(pos, newline - pos);
                if (!rawLine.empty() && rawLine.back() == '\r')
                    rawLine.pop_back();

                ++lineNo;
                bool isIncludeLine = false;
                const std::string clean = stripCommentsAndStrings(
                    rawLine, inBlockComment, inString, inChar, stringEscaped, charEscaped, isIncludeLine);
                const std::vector<std::string> candidates = extractCandidates(clean, isIncludeLine);

                std::unordered_set<std::string> seenOnLine;
                for (const std::string& candidate : candidates)
                {
                    if (!mightContain(candidate)) continue;
                    if (exactBlacklist_.count(candidate) == 0) continue;
                    if (!strictDsaLinter && !(enforceNetworkLock && isNetworkOrProcessToken(candidate)))
                        continue;
                    if (!seenOnLine.insert(candidate).second) continue;

                    const auto idIt = activeTokenToId_.find(candidate);
                    std::string reason = "Token is restricted by blacklist";
                    if (idIt != activeTokenToId_.end() && idIt->second < rules_.size())
                    {
                        reason = storage::readFixedString(rules_[idIt->second].reason, sizeof(BlacklistRecord::reason));
                    }
                    violations.push_back(LinterViolation{filename, lineNo, candidate, std::move(reason)});
                }

                if (newline == std::string::npos) break;
                pos = newline + 1;
            }

            return violations;
        }

        std::vector<LinterViolation> scanFiles(const std::vector<std::pair<std::string, std::string>>& files,
                                               bool strictDsaLinter,
                                               bool enforceNetworkLock) const
        {
            std::vector<LinterViolation> all;
            if (!strictDsaLinter && !enforceNetworkLock) return all;

            for (const auto& [filename, code] : files)
            {
                auto found = scanSourceCode(code, strictDsaLinter, enforceNetworkLock, filename);
                all.insert(all.end(), found.begin(), found.end());
            }
            return all;
        }

        bool addRule(const std::string& rawToken,
                     const std::string& rawReason,
                     BlacklistRecord& outRec,
                     std::string& errCode,
                     std::string& errMsg)
        {
            const std::string token = trimCopy(rawToken);
            const std::string reason = trimCopy(rawReason);

            if (token.empty() || token.size() >= sizeof(BlacklistRecord::token) || hasControlChars(token))
            {
                errCode = "VALIDATION_ERROR";
                errMsg = "Field 'token' must be 1-63 printable characters";
                return false;
            }
            if (reason.empty() || reason.size() >= sizeof(BlacklistRecord::reason) || hasControlChars(reason))
            {
                errCode = "VALIDATION_ERROR";
                errMsg = "Field 'reason' must be 1-127 printable characters";
                return false;
            }
            if (activeTokenToId_.count(token) > 0)
            {
                errCode = "CONFLICT";
                errMsg = "An active blacklist rule for this token already exists";
                return false;
            }

            BlacklistRecord rec{};
            rec.token_id = static_cast<uint32_t>(rules_.size());
            rec.is_active = 1;
            storage::copyFixedString(rec.token, sizeof(rec.token), token);
            storage::copyFixedString(rec.reason, sizeof(rec.reason), reason);

            try
            {
                storage::appendRecord<BlacklistRecord>(filePath_, rec);
            }
            catch (const std::exception&)
            {
                errCode = "INTERNAL_ERROR";
                errMsg = "Failed to persist blacklist rule";
                return false;
            }

            rules_.push_back(rec);
            const uint32_t tokenId = rec.token_id;
            insertIntoFilter(token, tokenId);
            outRec = rec;
            return true;
        }

        bool deactivateRule(uint32_t tokenId,
                            BlacklistRecord& outRec,
                            std::string& errCode,
                            std::string& errMsg)
        {
            if (tokenId >= rules_.size())
            {
                errCode = "NOT_FOUND";
                errMsg = "Blacklist rule not found";
                return false;
            }

            BlacklistRecord next = rules_[tokenId];
            next.is_active = 0;

            if (!storage::updateRecordAt<BlacklistRecord>(filePath_, tokenId, next))
            {
                errCode = "INTERNAL_ERROR";
                errMsg = "Failed to persist blacklist rule deactivation";
                return false;
            }

            rules_[tokenId] = next;
            rebuildFilter();
            outRec = next;
            return true;
        }

        static nlohmann::json ruleToJson(const BlacklistRecord& rec)
        {
            const uint32_t tokenId = rec.token_id;
            return nlohmann::json{
                {"token_id", tokenId},
                {"is_active", rec.is_active != 0},
                {"token", storage::readFixedString(rec.token, sizeof(rec.token))},
                {"reason", storage::readFixedString(rec.reason, sizeof(rec.reason))}
            };
        }

        nlohmann::json toRulesJson() const
        {
            nlohmann::json arr = nlohmann::json::array();
            for (const BlacklistRecord& rec : rules_)
            {
                arr.push_back(ruleToJson(rec));
            }
            return nlohmann::json{{"ok", true}, {"rules", std::move(arr)}};
        }

        const std::vector<BlacklistRecord>& getRules() const { return rules_; }
    };
}
