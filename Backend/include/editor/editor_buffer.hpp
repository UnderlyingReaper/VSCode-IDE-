#pragma once

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stack>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "editor/directory_tree.hpp"
#include "json.hpp"

// ============================================================================
// DSA #1 (2D Dynamic Array) & DSA #2 (Per-User Undo Stack)
// Owned by Person A (Abdullah Saeed)
// ============================================================================

namespace include::editor
{
    struct FileBuffer
    {
        uint32_t fileId = 0;
        uint64_t version = 1;
        std::string name;
        std::string diskRelPath;
        std::vector<std::string> lines;
    };

    struct EditDelta
    {
        uint32_t fileId = 0;
        size_t startRow = 0;
        std::vector<std::string> removedLines;
        size_t insertedCount = 0;
    };

    struct EditResult
    {
        bool ok = false;
        int httpStatus = 200;
        std::string errorCode;
        std::string errorMessage;
        nlohmann::json data = nlohmann::json::object();
    };

    class EditorBufferManager
    {
    public:
        static constexpr size_t MAX_UNDO_DEPTH = 50;

    private:
        std::unordered_map<uint32_t, FileBuffer> _buffers;
        std::unordered_map<std::string, std::unordered_map<uint32_t, std::stack<EditDelta>>> _undoStacks;

        static std::vector<std::string> readLinesFromDisk(const std::filesystem::path& path)
        {
            std::vector<std::string> lines;
            std::ifstream in(path, std::ios::binary);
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
            if (lines.empty())
                lines.push_back("");
            return lines;
        }

        static std::string joinLines(const std::vector<std::string>& lines)
        {
            std::string out;
            for (size_t i = 0; i < lines.size(); ++i)
            {
                out += lines[i];
                if (i + 1 < lines.size())
                    out += '\n';
            }
            return out;
        }

        static EditDelta computeLineDelta(uint32_t fileId,
                                          const std::vector<std::string>& oldLines,
                                          const std::vector<std::string>& newLines)
        {
            size_t prefix = 0;
            const size_t minSize = std::min(oldLines.size(), newLines.size());
            while (prefix < minSize && oldLines[prefix] == newLines[prefix])
            {
                ++prefix;
            }

            size_t suffix = 0;
            while (suffix < (oldLines.size() - prefix) &&
                   suffix < (newLines.size() - prefix) &&
                   oldLines[oldLines.size() - 1 - suffix] == newLines[newLines.size() - 1 - suffix])
            {
                ++suffix;
            }

            EditDelta delta;
            delta.fileId = fileId;
            delta.startRow = prefix;
            for (size_t i = prefix; i < oldLines.size() - suffix; ++i)
            {
                delta.removedLines.push_back(oldLines[i]);
            }
            delta.insertedCount = newLines.size() - prefix - suffix;
            return delta;
        }

        static std::vector<std::string> applyInverseDelta(const std::vector<std::string>& currentLines,
                                                          const EditDelta& delta)
        {
            std::vector<std::string> nextLines = currentLines;
            const size_t start = std::min(delta.startRow, nextLines.size());
            const size_t eraseEnd = std::min(start + delta.insertedCount, nextLines.size());
            nextLines.erase(nextLines.begin() + static_cast<std::ptrdiff_t>(start),
                            nextLines.begin() + static_cast<std::ptrdiff_t>(eraseEnd));
            nextLines.insert(nextLines.begin() + static_cast<std::ptrdiff_t>(start),
                             delta.removedLines.begin(),
                             delta.removedLines.end());
            if (nextLines.empty())
                nextLines.push_back("");
            return nextLines;
        }

        static void pushBounded(std::stack<EditDelta>& st, EditDelta delta)
        {
            st.push(std::move(delta));
            if (st.size() <= MAX_UNDO_DEPTH) return;

            std::vector<EditDelta> items;
            items.reserve(st.size());
            while (!st.empty())
            {
                items.push_back(std::move(st.top()));
                st.pop();
            }
            // items.back() is the oldest (bottom-most) entry; keep the newest MAX_UNDO_DEPTH entries.
            for (size_t i = MAX_UNDO_DEPTH; i > 0; --i)
            {
                st.push(std::move(items[i - 1]));
            }
        }

        void adjustOtherUsersStacks(uint32_t fileId,
                                    const std::string& actingUser,
                                    size_t editRow,
                                    int64_t lineDelta)
        {
            if (lineDelta == 0) return;

            for (auto& [user, fileMap] : _undoStacks)
            {
                if (user == actingUser) continue;
                auto stackIt = fileMap.find(fileId);
                if (stackIt == fileMap.end() || stackIt->second.empty()) continue;

                std::stack<EditDelta>& st = stackIt->second;
                std::vector<EditDelta> items;
                items.reserve(st.size());
                while (!st.empty())
                {
                    items.push_back(std::move(st.top()));
                    st.pop();
                }

                for (auto& d : items)
                {
                    if (lineDelta > 0)
                    {
                        if (d.startRow >= editRow)
                            d.startRow += static_cast<size_t>(lineDelta);
                    }
                    else
                    {
                        const size_t removed = static_cast<size_t>(-lineDelta);
                        if (d.startRow >= editRow + removed)
                            d.startRow -= removed;
                        else if (d.startRow > editRow)
                            d.startRow = editRow;
                    }
                }

                for (size_t i = items.size(); i > 0; --i)
                {
                    st.push(std::move(items[i - 1]));
                }
            }
        }

        FileBuffer* getOrLoadBuffer(uint32_t fileId, const DirectoryTree& tree)
        {
            const FileRecord* rec = tree.findRecord(fileId);
            if (!rec || rec->is_folder != 0)
                return nullptr;

            auto it = _buffers.find(fileId);
            if (it != _buffers.end())
                return &it->second;

            FileBuffer buf;
            buf.fileId = fileId;
            buf.version = 1;
            buf.name = storage::readFixedString(rec->name, sizeof(rec->name));
            buf.diskRelPath = storage::readFixedString(rec->disk_rel_path, sizeof(rec->disk_rel_path));
            buf.lines = readLinesFromDisk(tree.resolveFilePath(fileId));

            auto [insertedIt, _] = _buffers.emplace(fileId, std::move(buf));
            return &insertedIt->second;
        }

        bool flushLinesToDisk(uint32_t fileId,
                              const std::vector<std::string>& linesToWrite,
                              DirectoryTree& tree,
                              uint32_t& outBytes)
        {
            const std::filesystem::path path = tree.resolveFilePath(fileId);
            if (path.empty()) return false;

            std::error_code ec;
            if (std::filesystem::is_directory(path, ec)) return false;

            bool hadOriginal = false;
            std::string originalContent;
            if (std::filesystem::exists(path, ec))
            {
                std::ifstream prev(path, std::ios::binary);
                if (prev.is_open())
                {
                    originalContent.assign(std::istreambuf_iterator<char>(prev),
                                           std::istreambuf_iterator<char>());
                    hadOriginal = true;
                }
            }

            const std::string content = joinLines(linesToWrite);
            {
                std::ofstream out(path, std::ios::binary | std::ios::trunc);
                if (!out.is_open()) return false;
                if (!content.empty())
                    out.write(content.data(), static_cast<std::streamsize>(content.size()));
                out.flush();
                if (!out.good()) return false;
            }

            outBytes = static_cast<uint32_t>(content.size());
            if (!tree.updateFileStats(fileId, static_cast<uint32_t>(linesToWrite.size()), outBytes))
            {
                if (hadOriginal)
                {
                    std::ofstream rollback(path, std::ios::binary | std::ios::trunc);
                    if (rollback.is_open())
                    {
                        if (!originalContent.empty())
                            rollback.write(originalContent.data(), static_cast<std::streamsize>(originalContent.size()));
                        rollback.flush();
                    }
                }
                return false;
            }

            return true;
        }

    public:
        void initFromTree(const DirectoryTree& tree)
        {
            _buffers.clear();
            for (const auto& rec : tree.getAllRecords())
            {
                if (rec.is_deleted == 0 && rec.is_folder == 0)
                    getOrLoadBuffer(rec.file_id, tree);
            }
        }

        const std::unordered_map<uint32_t, FileBuffer>& getAllBuffers() const
        {
            return _buffers;
        }

        void evictFile(uint32_t fileId)
        {
            _buffers.erase(fileId);
            for (auto& [user, fileMap] : _undoStacks)
            {
                (void)user;
                fileMap.erase(fileId);
            }
        }

        EditResult getState(uint32_t fileId, const DirectoryTree& tree)
        {
            EditResult res;
            FileBuffer* buf = getOrLoadBuffer(fileId, tree);
            if (!buf)
            {
                res.httpStatus = 404;
                res.errorCode = "NOT_FOUND";
                res.errorMessage = "File not found";
                return res;
            }

            res.ok = true;
            res.data = nlohmann::json{
                {"ok", true},
                {"file_id", buf->fileId},
                {"name", buf->name},
                {"version", buf->version},
                {"lines", buf->lines},
                {"cursors", nlohmann::json::array()}
            };
            return res;
        }

        EditResult applyEdit(uint32_t fileId,
                             const std::string& username,
                             const nlohmann::json& payload,
                             DirectoryTree& tree)
        {
            EditResult res;
            FileBuffer* buf = getOrLoadBuffer(fileId, tree);
            if (!buf)
            {
                res.httpStatus = 404;
                res.errorCode = "NOT_FOUND";
                res.errorMessage = "File not found";
                return res;
            }

            if (!payload.is_object() || !payload.contains("op") || !payload.at("op").is_string())
            {
                res.httpStatus = 400;
                res.errorCode = "VALIDATION_ERROR";
                res.errorMessage = "Field 'op' (string) is required";
                return res;
            }

            const std::string op = payload.at("op").get<std::string>();
            std::vector<std::string> nextLines = buf->lines;
            EditDelta delta;
            delta.fileId = fileId;

            if (op == "REPLACE_FILE_LINES")
            {
                if (!payload.contains("lines") || !payload.at("lines").is_array())
                {
                    res.httpStatus = 400;
                    res.errorCode = "VALIDATION_ERROR";
                    res.errorMessage = "Field 'lines' (array of strings) is required";
                    return res;
                }
                nextLines.clear();
                for (const auto& item : payload.at("lines"))
                {
                    if (!item.is_string())
                    {
                        res.httpStatus = 400;
                        res.errorCode = "VALIDATION_ERROR";
                        res.errorMessage = "All elements in 'lines' must be strings";
                        return res;
                    }
                    nextLines.push_back(item.get<std::string>());
                }
                if (nextLines.empty())
                    nextLines.push_back("");
                delta = computeLineDelta(fileId, buf->lines, nextLines);
            }
            else if (op == "SET_LINE" || op == "INSERT_LINE" || op == "DELETE_LINE")
            {
                if (!payload.contains("row") || !payload.at("row").is_number_integer())
                {
                    res.httpStatus = 400;
                    res.errorCode = "VALIDATION_ERROR";
                    res.errorMessage = "Field 'row' (integer) is required";
                    return res;
                }
                const int64_t row = payload.at("row").get<int64_t>();

                auto extractText = [&](std::string& outText) -> bool {
                    if (payload.contains("text") && payload.at("text").is_string())
                    {
                        outText = payload.at("text").get<std::string>();
                        return true;
                    }
                    if (payload.contains("lines") && payload.at("lines").is_array() &&
                        !payload.at("lines").empty() && payload.at("lines")[0].is_string())
                    {
                        outText = payload.at("lines")[0].get<std::string>();
                        return true;
                    }
                    return false;
                };

                if (op == "SET_LINE")
                {
                    std::string text;
                    if (row < 0 || static_cast<size_t>(row) >= nextLines.size() || !extractText(text))
                    {
                        res.httpStatus = 400;
                        res.errorCode = "VALIDATION_ERROR";
                        res.errorMessage = "Invalid 'row' or missing 'text'";
                        return res;
                    }
                    const size_t r = static_cast<size_t>(row);
                    delta.startRow = r;
                    delta.removedLines = {nextLines[r]};
                    delta.insertedCount = 1;
                    nextLines[r] = std::move(text);
                }
                else if (op == "INSERT_LINE")
                {
                    std::string text;
                    if (row < 0 || static_cast<size_t>(row) > nextLines.size() || !extractText(text))
                    {
                        res.httpStatus = 400;
                        res.errorCode = "VALIDATION_ERROR";
                        res.errorMessage = "Invalid 'row' or missing 'text'";
                        return res;
                    }
                    const size_t r = static_cast<size_t>(row);
                    delta.startRow = r;
                    delta.removedLines.clear();
                    delta.insertedCount = 1;
                    nextLines.insert(nextLines.begin() + row, std::move(text));
                }
                else
                {
                    if (row < 0 || static_cast<size_t>(row) >= nextLines.size())
                    {
                        res.httpStatus = 400;
                        res.errorCode = "VALIDATION_ERROR";
                        res.errorMessage = "Invalid 'row' for DELETE_LINE";
                        return res;
                    }
                    const size_t r = static_cast<size_t>(row);
                    delta.startRow = r;
                    delta.removedLines = {nextLines[r]};
                    nextLines.erase(nextLines.begin() + row);
                    if (nextLines.empty())
                    {
                        nextLines.push_back("");
                        delta.insertedCount = 1;
                    }
                    else
                    {
                        delta.insertedCount = 0;
                    }
                }
            }
            else
            {
                res.httpStatus = 400;
                res.errorCode = "VALIDATION_ERROR";
                res.errorMessage = "Unsupported edit op";
                return res;
            }

            // Write-first: persist workspace file + files.bin BEFORE mutating RAM, version, or undo stack.
            uint32_t sizeBytes = 0;
            if (!flushLinesToDisk(fileId, nextLines, tree, sizeBytes))
            {
                res.httpStatus = 500;
                res.errorCode = "INTERNAL_ERROR";
                res.errorMessage = "Failed to flush buffer to disk";
                return res;
            }

            const size_t editRow = delta.startRow;
            const int64_t lineDelta =
                static_cast<int64_t>(nextLines.size()) - static_cast<int64_t>(buf->lines.size());

            pushBounded(_undoStacks[username][fileId], std::move(delta));
            adjustOtherUsersStacks(fileId, username, editRow, lineDelta);
            buf->lines = std::move(nextLines);
            buf->version += 1;

            res.ok = true;
            res.data = nlohmann::json{
                {"ok", true},
                {"file_id", buf->fileId},
                {"version", buf->version},
                {"line_count", static_cast<uint32_t>(buf->lines.size())},
                {"size_bytes", sizeBytes}
            };
            return res;
        }

        EditResult undoLastEdit(uint32_t fileId, const std::string& username, DirectoryTree& tree)
        {
            EditResult res;
            FileBuffer* buf = getOrLoadBuffer(fileId, tree);
            if (!buf)
            {
                res.httpStatus = 404;
                res.errorCode = "NOT_FOUND";
                res.errorMessage = "File not found";
                return res;
            }

            auto userIt = _undoStacks.find(username);
            if (userIt == _undoStacks.end() ||
                userIt->second.find(fileId) == userIt->second.end() ||
                userIt->second[fileId].empty())
            {
                res.httpStatus = 400;
                res.errorCode = "VALIDATION_ERROR";
                res.errorMessage = "Nothing to undo for this user on this file";
                return res;
            }

            std::stack<EditDelta>& userStack = userIt->second[fileId];
            const EditDelta& delta = userStack.top();
            std::vector<std::string> nextLines = applyInverseDelta(buf->lines, delta);

            // Write-first: persist workspace file + files.bin BEFORE popping stack or updating RAM/version.
            uint32_t sizeBytes = 0;
            if (!flushLinesToDisk(fileId, nextLines, tree, sizeBytes))
            {
                res.httpStatus = 500;
                res.errorCode = "INTERNAL_ERROR";
                res.errorMessage = "Failed to flush undo state to disk";
                return res;
            }

            const size_t editRow = delta.startRow;
            const int64_t lineDelta =
                static_cast<int64_t>(nextLines.size()) - static_cast<int64_t>(buf->lines.size());

            userStack.pop();
            adjustOtherUsersStacks(fileId, username, editRow, lineDelta);
            buf->lines = std::move(nextLines);
            buf->version += 1;

            res.ok = true;
            res.data = nlohmann::json{
                {"ok", true},
                {"file_id", buf->fileId},
                {"version", buf->version},
                {"lines", buf->lines}
            };
            return res;
        }
    };
} // namespace include::editor
