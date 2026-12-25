#pragma once

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "editor/directory_tree.hpp"
#include "editor/editor_buffer.hpp"
#include "json.hpp"

// ============================================================================
// DSA #5 — BST Live C++ IntelliSense (std::set<std::string> + lower_bound)
// Owned by Person A (Abdullah Saeed)
// ============================================================================

namespace include::editor
{
    class IntellisenseBST
    {
    private:
        std::set<std::string> _baseSymbols;
        std::set<std::string> _workspaceSymbols;
        std::set<std::string> _allSymbols;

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

        void rebuildMergedSet()
        {
            _allSymbols = _baseSymbols;
            _allSymbols.insert(_workspaceSymbols.begin(), _workspaceSymbols.end());
        }

        static void extractTokensFromLines(const std::vector<std::string>& lines,
                                           std::set<std::string>& outSymbols)
        {
            bool inBlockComment = false;
            for (const std::string& raw : lines)
            {
                bool inString = false;
                bool inChar = false;
                bool escaped = false;
                std::string clean;
                clean.reserve(raw.size());

                for (size_t i = 0; i < raw.size(); ++i)
                {
                    const char ch = raw[i];
                    const char next = (i + 1 < raw.size()) ? raw[i + 1] : '\0';

                    if (inBlockComment)
                    {
                        if (ch == '*' && next == '/')
                        {
                            inBlockComment = false;
                            ++i;
                        }
                        clean.push_back(' ');
                        continue;
                    }
                    if (inString)
                    {
                        if (escaped) escaped = false;
                        else if (ch == '\\') escaped = true;
                        else if (ch == '"') inString = false;
                        clean.push_back(' ');
                        continue;
                    }
                    if (inChar)
                    {
                        if (escaped) escaped = false;
                        else if (ch == '\\') escaped = true;
                        else if (ch == '\'') inChar = false;
                        clean.push_back(' ');
                        continue;
                    }
                    if (ch == '/' && next == '/') break;
                    if (ch == '/' && next == '*')
                    {
                        inBlockComment = true;
                        clean.push_back(' ');
                        ++i;
                        continue;
                    }
                    if (ch == '"')
                    {
                        inString = true;
                        clean.push_back(' ');
                        continue;
                    }
                    if (ch == '\'')
                    {
                        inChar = true;
                        clean.push_back(' ');
                        continue;
                    }
                    clean.push_back(ch);
                }

                size_t i = 0;
                const size_t n = clean.size();
                while (i < n)
                {
                    if (isIdentStart(clean[i]))
                    {
                        const size_t start = i;
                        size_t cur = i;
                        while (true)
                        {
                            while (cur < n && isIdentChar(clean[cur]))
                                ++cur;
                            if (cur + 2 < n && clean[cur] == ':' && clean[cur + 1] == ':' &&
                                isIdentStart(clean[cur + 2]))
                            {
                                cur += 2;
                                continue;
                            }
                            break;
                        }
                        const std::string tok = clean.substr(start, cur - start);
                        if (tok.size() >= 2)
                        {
                            outSymbols.insert(tok);
                        }
                        i = cur;
                    }
                    else
                    {
                        ++i;
                    }
                }
            }
        }

    public:
        IntellisenseBST()
        {
            seedCppKeywords();
        }

        void seedCppKeywords()
        {
            static const char* const kKeywordsAndStl[] = {
                "#define", "#endif", "#ifdef", "#ifndef", "#include", "#pragma once",
                "auto", "bool", "break", "case", "catch", "char", "class", "const",
                "constexpr", "continue", "default", "delete", "do", "double", "else",
                "enum", "explicit", "extern", "false", "float", "for", "friend", "goto",
                "if", "inline", "int", "int32_t", "int64_t", "long", "main", "mutable",
                "namespace", "new", "noexcept", "nullptr", "operator", "override",
                "private", "protected", "public", "return", "short", "signed", "size_t",
                "sizeof", "static", "static_assert", "static_cast", "struct", "switch",
                "template", "this", "throw", "true", "try", "typedef", "typename",
                "uint32_t", "uint64_t", "union", "unsigned", "using", "virtual", "void",
                "volatile", "while",
                "std::array", "std::bitset", "std::cin", "std::cout", "std::deque",
                "std::endl", "std::exception", "std::filesystem", "std::fstream",
                "std::function", "std::future", "std::getline", "std::ifstream",
                "std::iostream", "std::list", "std::lock_guard", "std::lower_bound",
                "std::make_pair", "std::make_shared", "std::make_unique", "std::map",
                "std::max", "std::min", "std::move", "std::mutex", "std::ofstream",
                "std::pair", "std::priority_queue", "std::promise", "std::queue",
                "std::runtime_error", "std::set", "std::shared_ptr", "std::sort",
                "std::stable_sort", "std::stack", "std::string", "std::stringstream",
                "std::thread", "std::to_string", "std::unique_lock", "std::unique_ptr",
                "std::unordered_map", "std::unordered_set", "std::upper_bound",
                "std::vector"
            };

            _baseSymbols.clear();
            for (const char* kw : kKeywordsAndStl)
            {
                _baseSymbols.insert(kw);
            }
            rebuildMergedSet();
        }

        void reindex(const DirectoryTree& tree, const EditorBufferManager& editor)
        {
            _workspaceSymbols.clear();
            const auto& buffers = editor.getAllBuffers();
            for (const FileRecord& rec : tree.getAllRecords())
            {
                if (rec.is_deleted != 0 || rec.is_folder != 0) continue;
                auto bufIt = buffers.find(rec.file_id);
                if (bufIt != buffers.end())
                {
                    extractTokensFromLines(bufIt->second.lines, _workspaceSymbols);
                }
            }
            rebuildMergedSet();
        }

        std::vector<std::string> autocomplete(const std::string& prefix, size_t limit = 15) const
        {
            const size_t cappedLimit = std::clamp<size_t>(limit, 1, 50);
            std::vector<std::string> results;
            results.reserve(cappedLimit);

            auto it = _allSymbols.lower_bound(prefix);
            while (it != _allSymbols.end() &&
                   it->rfind(prefix, 0) == 0 &&
                   results.size() < cappedLimit)
            {
                results.push_back(*it);
                ++it;
            }
            return results;
        }

        nlohmann::json toAutocompleteJson(const std::string& prefix, size_t limit = 15) const
        {
            return nlohmann::json{
                {"ok", true},
                {"prefix", prefix},
                {"suggestions", autocomplete(prefix, limit)}
            };
        }

        size_t size() const { return _allSymbols.size(); }
    };
} // namespace include::editor
