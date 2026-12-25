#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <queue>
#include <set>
#include <stack>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "editor/directory_tree.hpp"
#include "editor/editor_buffer.hpp"
#include "json.hpp"

// ============================================================================
// DSA #6 (BFS Blast-Radius) & DSA #7 (DFS Cycle + Safe-Delete Guard)
// Owned by Person A (Abdullah Saeed)
// ============================================================================

namespace include::editor
{
    class DependencyGraph
    {
    private:
        std::unordered_map<std::string, std::vector<std::string>> _includesAdj;
        std::unordered_map<std::string, std::vector<std::string>> _reverseAdj;
        std::unordered_map<std::string, uint32_t> _relToId;
        std::unordered_map<uint32_t, std::string> _idToRel;

        static std::vector<std::string> loadFileLines(const FileRecord& rec,
                                                      const DirectoryTree& tree,
                                                      const EditorBufferManager& editor)
        {
            const auto& buffers = editor.getAllBuffers();
            auto it = buffers.find(rec.file_id);
            if (it != buffers.end())
                return it->second.lines;

            std::vector<std::string> lines;
            const std::filesystem::path p = tree.resolveFilePath(rec.file_id);
            std::ifstream in(p, std::ios::binary);
            if (in.is_open())
            {
                std::string line;
                while (std::getline(in, line))
                {
                    if (!line.empty() && line.back() == '\r')
                        line.pop_back();
                    lines.push_back(std::move(line));
                }
            }
            return lines;
        }

        static std::string normalizeRel(const std::string& raw)
        {
            std::filesystem::path p(raw);
            std::string norm = p.lexically_normal().generic_string();
            while (norm.size() >= 2 && norm[0] == '.' && norm[1] == '/')
                norm = norm.substr(2);
            return norm;
        }

        static std::vector<std::string> extractLocalIncludes(const std::vector<std::string>& lines)
        {
            std::vector<std::string> includes;
            bool inBlockComment = false;

            for (const std::string& raw : lines)
            {
                std::string clean;
                clean.reserve(raw.size());
                size_t i = 0;
                while (i < raw.size())
                {
                    const char ch = raw[i];
                    const char next = (i + 1 < raw.size()) ? raw[i + 1] : '\0';
                    if (inBlockComment)
                    {
                        if (ch == '*' && next == '/')
                        {
                            inBlockComment = false;
                            i += 2;
                        }
                        else
                        {
                            ++i;
                        }
                        continue;
                    }
                    if (ch == '/' && next == '/')
                        break;
                    if (ch == '/' && next == '*')
                    {
                        inBlockComment = true;
                        i += 2;
                        continue;
                    }
                    clean.push_back(ch);
                    ++i;
                }

                size_t pos = 0;
                while (pos < clean.size() && std::isspace(static_cast<unsigned char>(clean[pos])))
                    ++pos;
                if (pos >= clean.size() || clean[pos] != '#') continue;
                ++pos;
                while (pos < clean.size() && std::isspace(static_cast<unsigned char>(clean[pos])))
                    ++pos;
                if (clean.compare(pos, 7, "include") != 0) continue;
                pos += 7;
                if (pos < clean.size() &&
                    (std::isalnum(static_cast<unsigned char>(clean[pos])) || clean[pos] == '_'))
                {
                    continue;
                }
                while (pos < clean.size() && std::isspace(static_cast<unsigned char>(clean[pos])))
                    ++pos;
                if (pos >= clean.size() || clean[pos] != '"') continue;

                const size_t startQuote = pos + 1;
                const size_t endQuote = clean.find('"', startQuote);
                if (endQuote == std::string::npos || endQuote == startQuote) continue;
                includes.push_back(clean.substr(startQuote, endQuote - startQuote));
            }
            return includes;
        }

        std::string resolveTarget(const std::string& fromRel, const std::string& rawInclude) const
        {
            const std::filesystem::path fromParent = std::filesystem::path(fromRel).parent_path();
            if (!fromParent.empty())
            {
                const std::string candidate = normalizeRel((fromParent / rawInclude).generic_string());
                if (_relToId.count(candidate) > 0)
                    return candidate;
            }

            const std::string direct = normalizeRel(rawInclude);
            if (_relToId.count(direct) > 0)
                return direct;

            const std::string targetName = std::filesystem::path(rawInclude).filename().generic_string();
            std::string matched;
            int matches = 0;
            for (const auto& [rel, id] : _relToId)
            {
                (void)id;
                if (std::filesystem::path(rel).filename().generic_string() == targetName)
                {
                    matched = rel;
                    ++matches;
                }
            }
            return (matches == 1) ? matched : "";
        }

    public:
        void rebuild(const DirectoryTree& tree, const EditorBufferManager& editor)
        {
            _includesAdj.clear();
            _reverseAdj.clear();
            _relToId.clear();
            _idToRel.clear();

            std::vector<FileRecord> activeFiles;
            for (const FileRecord& rec : tree.getAllRecords())
            {
                if (rec.is_deleted != 0 || rec.is_folder != 0) continue;
                const std::string rel = normalizeRel(
                    storage::readFixedString(rec.disk_rel_path, sizeof(rec.disk_rel_path)));
                if (rel.empty()) continue;

                _relToId[rel] = rec.file_id;
                _idToRel[rec.file_id] = rel;
                _includesAdj[rel] = {};
                _reverseAdj[rel] = {};
                activeFiles.push_back(rec);
            }

            for (const FileRecord& rec : activeFiles)
            {
                const std::string fromRel = _idToRel[rec.file_id];
                const auto lines = loadFileLines(rec, tree, editor);
                const auto rawIncludes = extractLocalIncludes(lines);

                std::set<std::string> uniqueTargets;
                for (const std::string& rawInc : rawIncludes)
                {
                    const std::string target = resolveTarget(fromRel, rawInc);
                    if (!target.empty())
                        uniqueTargets.insert(target);
                }

                for (const std::string& target : uniqueTargets)
                {
                    _includesAdj[fromRel].push_back(target);
                    _reverseAdj[target].push_back(fromRel);
                }
            }

            for (auto& [k, list] : _reverseAdj)
            {
                (void)k;
                std::sort(list.begin(), list.end());
            }
        }

        // DSA #7: Iterative 3-color DFS using std::stack to detect circular #include cycles.
        bool detectCycleDFS(std::vector<std::string>& outCyclePath) const
        {
            outCyclePath.clear();
            std::vector<std::string> nodes;
            nodes.reserve(_includesAdj.size());
            for (const auto& [rel, _] : _includesAdj)
            {
                (void)_;
                nodes.push_back(rel);
            }
            std::sort(nodes.begin(), nodes.end());

            // 0 = UNVISITED, 1 = VISITING, 2 = VISITED
            std::unordered_map<std::string, int> color;
            struct Frame
            {
                std::string node;
                size_t nextIdx = 0;
            };

            for (const std::string& start : nodes)
            {
                if (color[start] != 0) continue;

                std::stack<Frame> st;
                std::vector<std::string> activePath;

                color[start] = 1;
                activePath.push_back(start);
                st.push(Frame{start, 0});

                while (!st.empty())
                {
                    Frame& top = st.top();
                    auto adjIt = _includesAdj.find(top.node);
                    if (adjIt != _includesAdj.end() && top.nextIdx < adjIt->second.size())
                    {
                        const std::string& nextNode = adjIt->second[top.nextIdx++];
                        const int c = color[nextNode];
                        if (c == 1)
                        {
                            auto pos = std::find(activePath.begin(), activePath.end(), nextNode);
                            if (pos != activePath.end())
                            {
                                outCyclePath.assign(pos, activePath.end());
                            }
                            outCyclePath.push_back(nextNode);
                            return true;
                        }
                        if (c == 0)
                        {
                            color[nextNode] = 1;
                            activePath.push_back(nextNode);
                            st.push(Frame{nextNode, 0});
                        }
                    }
                    else
                    {
                        color[top.node] = 2;
                        activePath.pop_back();
                        st.pop();
                    }
                }
            }
            return false;
        }

        // DFS / reverse-edge safe-delete check for DELETE /api/files/:id
        std::vector<std::string> findDeleteBlockers(uint32_t fileId, const DirectoryTree& tree) const
        {
            const FileRecord* rec = tree.findRecord(fileId);
            if (!rec || rec->is_folder != 0) return {};

            const auto idIt = _idToRel.find(fileId);
            if (idIt == _idToRel.end()) return {};

            auto revIt = _reverseAdj.find(idIt->second);
            if (revIt == _reverseAdj.end()) return {};

            std::vector<std::string> blockers;
            for (const std::string& dep : revIt->second)
            {
                if (dep != idIt->second)
                    blockers.push_back(dep);
            }
            return blockers;
        }

        // DSA #6: BFS using std::queue to compute N-hop #include blast-radius.
        bool computeBlastRadiusBFS(uint32_t fileId,
                                   int maxHops,
                                   const DirectoryTree& tree,
                                   std::string& outSourceFile,
                                   std::vector<std::string>& outAffected) const
        {
            outSourceFile.clear();
            outAffected.clear();

            const FileRecord* rec = tree.findRecord(fileId);
            if (!rec || rec->is_folder != 0) return false;

            const auto idIt = _idToRel.find(fileId);
            if (idIt == _idToRel.end()) return false;

            outSourceFile = idIt->second;
            const int cappedHops = std::clamp(maxHops, 1, 10);

            std::queue<std::pair<std::string, int>> q;
            std::unordered_set<std::string> visited;
            q.push({outSourceFile, 0});
            visited.insert(outSourceFile);

            while (!q.empty())
            {
                auto [curr, depth] = q.front();
                q.pop();
                if (depth >= cappedHops) continue;

                auto revIt = _reverseAdj.find(curr);
                if (revIt == _reverseAdj.end()) continue;

                for (const std::string& dep : revIt->second)
                {
                    if (visited.insert(dep).second)
                    {
                        outAffected.push_back(dep);
                        q.push({dep, depth + 1});
                    }
                }
            }
            return true;
        }

        // Collect target file + all local headers transitively included by it (via BFS).
        std::vector<std::string> collectTransitiveIncludesBFS(const std::string& startRel) const
        {
            std::vector<std::string> result;
            if (_relToId.count(startRel) == 0) return result;

            std::queue<std::string> q;
            std::unordered_set<std::string> visited;
            q.push(startRel);
            visited.insert(startRel);

            while (!q.empty())
            {
                const std::string curr = q.front();
                q.pop();
                result.push_back(curr);

                auto it = _includesAdj.find(curr);
                if (it == _includesAdj.end()) continue;
                for (const std::string& next : it->second)
                {
                    if (visited.insert(next).second)
                        q.push(next);
                }
            }
            return result;
        }

        bool getRelPathById(uint32_t fileId, std::string& outRel) const
        {
            auto it = _idToRel.find(fileId);
            if (it == _idToRel.end()) return false;
            outRel = it->second;
            return true;
        }
    };
} // namespace include::editor
