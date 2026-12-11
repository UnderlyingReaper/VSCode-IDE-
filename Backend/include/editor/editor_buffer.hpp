#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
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
        std::vector<std::string> previousLines;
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

        bool flushToDisk(const FileBuffer& buf, DirectoryTree& tree, uint32_t& outBytes)
        {
            const std::filesystem::path path = tree.resolveFilePath(buf.fileId);
            if (path.empty()) return false;

            const std::string content = joinLines(buf.lines);
            std::ofstream out(path, std::ios::binary | std::ios::trunc);
            if (!out.is_open()) return false;
            if (!content.empty())
                out.write(content.data(), static_cast<std::streamsize>(content.size()));
            out.flush();
            if (!out.good()) return false;

            outBytes = static_cast<uint32_t>(content.size());
            return tree.updateFileStats(buf.fileId, static_cast<uint32_t>(buf.lines.size()), outBytes);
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
                    nextLines[static_cast<size_t>(row)] = std::move(text);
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
                    nextLines.erase(nextLines.begin() + row);
                    if (nextLines.empty())
                        nextLines.push_back("");
                }
            }
            else
            {
                res.httpStatus = 400;
                res.errorCode = "VALIDATION_ERROR";
                res.errorMessage = "Unsupported edit op";
                return res;
            }

            _undoStacks[username][fileId].push(EditDelta{fileId, buf->lines});
            buf->lines = std::move(nextLines);
            buf->version += 1;

            uint32_t sizeBytes = 0;
            if (!flushToDisk(*buf, tree, sizeBytes))
            {
                res.httpStatus = 500;
                res.errorCode = "INTERNAL_ERROR";
                res.errorMessage = "Failed to flush buffer to disk";
                return res;
            }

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

            EditDelta delta = std::move(userIt->second[fileId].top());
            userIt->second[fileId].pop();

            buf->lines = std::move(delta.previousLines);
            buf->version += 1;

            uint32_t sizeBytes = 0;
            if (!flushToDisk(*buf, tree, sizeBytes))
            {
                res.httpStatus = 500;
                res.errorCode = "INTERNAL_ERROR";
                res.errorMessage = "Failed to flush undo state to disk";
                return res;
            }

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
