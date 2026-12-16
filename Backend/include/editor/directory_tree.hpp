#pragma once

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "common/binary_records.hpp"
#include "json.hpp"
#include "storage/binary_manager.hpp"

namespace include::editor
{
    struct FolderNode
    {
        FileRecord meta{};
        uint64_t rolledLines = 0;
        uint64_t rolledBytes = 0;
        std::vector<std::unique_ptr<FolderNode>> children;
    };

    class DirectoryTree
    {
        private:
        std::string _filesBinPath;
        std::string _workSpaceDir;
        std::vector<FileRecord> _records;
        std::unique_ptr<FolderNode> _root;

        static uint64_t nowEpoch()
        {
            return static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::seconds>(
                    std::chrono::system_clock::now().time_since_epoch()
                ).count()
            );
        }

        static std::pair<uint32_t, uint32_t> measureContent(const std::string& content)
        {
            const uint32_t bytes = static_cast<uint32_t>(content.size());
            if (content.empty()) return {0, 0};
            const uint32_t newlines = static_cast<uint32_t>(std::count(content.begin(), content.end(), '\n'));
            const uint32_t lines = (content.back() == '\n') ? newlines : newlines + 1;
            return {bytes, lines};
        }

        static std::pair<uint32_t, uint32_t> measureFile(const std::filesystem::path& p)
        {
            std::ifstream in(p, std::ios::binary);
            if(!in.is_open()) return {0, 0};

            std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            return measureContent(content);
        }

        static bool isValidSegmentName(const std::string& name)
        {
            if (name.empty() || name.size() > 60 || name == "." || name == "..")
                return false;
            for (unsigned char ch : name)
            {
                const bool ok = std::isalnum(ch) || ch == '_' || ch == '.' || ch == '-';
                if (!ok) return false;
            }
            return true;
        }

        static bool hasAllowedSourceExtension(const std::string& name)
        {
            std::string ext = std::filesystem::path(name).extension().string();
            for (char& ch : ext)
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            return ext == ".cpp" || ext == ".cc" || ext == ".cxx" || ext == ".h" || ext == ".hpp";
        }

        bool isPathInsideWorkspace(const std::filesystem::path& targetPath) const
        {
            std::error_code ec1, ec2;
            const std::filesystem::path base = std::filesystem::weakly_canonical(_workSpaceDir, ec1);
            const std::filesystem::path target = std::filesystem::weakly_canonical(targetPath, ec2);
            if (ec1 || ec2) return false;

            const std::string baseStr = base.generic_string();
            const std::string targetStr = target.generic_string();
            if (baseStr.empty() || targetStr == baseStr) return false;
            if (targetStr.rfind(baseStr, 0) != 0) return false;
            return baseStr.back() == '/' || targetStr[baseStr.size()] == '/';
        }

        void seedDefaults()
        {
            const uint64_t now = nowEpoch();

            FileRecord root{};
            root.file_id = 0;
            root.parent_id = -1;
            root.is_folder = 1;
            root.is_deleted = 0;
            
            storage::copyFixedString(root.name, sizeof(root.name), "workspace");
            storage::copyFixedString(root.disk_rel_path, sizeof(root.disk_rel_path), "");
            root.updated_at_epoch = now;
            storage::appendRecord<FileRecord>(_filesBinPath, root);
            _records.push_back(root);

            std::filesystem::path helloPath = std::filesystem::path(_workSpaceDir) / "hello.cpp";
            if (!std::filesystem::exists(helloPath))
            {
                std::ofstream out(helloPath, std::ios::binary);
                out << "#include <iostream>\n\nint main() {\n    std::cout << \"Hello from CodeForge Workspace!\" << std::endl;\n    return 0;\n}\n";
            }
            auto [bytes, lines] = measureFile(helloPath);

            FileRecord hello{};
            hello.file_id = 1;
            hello.parent_id = 0;
            hello.is_folder = 0;
            hello.is_deleted = 0;

            storage::copyFixedString(hello.name, sizeof(hello.name), "hello.cpp");
            storage::copyFixedString(hello.disk_rel_path, sizeof(hello.disk_rel_path), "hello.cpp");
            hello.size_bytes = bytes;
            hello.line_count = lines;
            hello.updated_at_epoch = now;

            storage::appendRecord<FileRecord>(_filesBinPath, hello);
            _records.push_back(hello);
        }

        void postOrderComputeTotals(FolderNode* node)
        {
            if (!node) return;

            if (node->meta.is_folder == 0)
            {
                node->rolledLines = node->meta.line_count;
                node->rolledBytes = node->meta.size_bytes;
                return;
            }

            node->rolledLines = 0;
            node->rolledBytes = 0;
            for (auto& child : node->children)
            {
                postOrderComputeTotals(child.get());

                node->rolledLines += child->rolledLines;
                node->rolledBytes += child->rolledBytes;
            }
        }

         nlohmann::json preOrderToJson(const FolderNode* node) const
        {
            if (!node) return nlohmann::json::object();

            const uint32_t fileId = node->meta.file_id;
            const int32_t parentId = node->meta.parent_id;
            const uint64_t updated = node->meta.updated_at_epoch;

            nlohmann::json childrenJson = nlohmann::json::array();
            for (const auto& child : node->children)
                childrenJson.push_back(preOrderToJson(child.get()));

            return nlohmann::json{
                {"file_id", fileId},
                {"parent_id", parentId},
                {"name", storage::readFixedString(node->meta.name, sizeof(node->meta.name))},
                {"is_folder", node->meta.is_folder != 0},
                {"total_lines", node->rolledLines},
                {"total_bytes", node->rolledBytes},
                {"updated_at_epoch", updated},
                {"children", std::move(childrenJson)}
            };
        }

        void rebuildTree()
        {
            _root.reset();
            std::unordered_map<uint32_t, std::unique_ptr<FolderNode>> nodes;
            std::unordered_map<uint32_t, FolderNode*> rawLookup;

            for (const auto& rec : _records)
            {
                if (rec.is_deleted != 0) continue;
                auto node = std::make_unique<FolderNode>();
                node->meta = rec;
                rawLookup[rec.file_id] = node.get();
                nodes[rec.file_id] = std::move(node);
            }

            for (const auto& rec : _records)
            {
                if (rec.is_deleted != 0) continue;
                auto nodeIt = nodes.find(rec.file_id);
                if (nodeIt == nodes.end()) continue;

                if (rec.parent_id < 0)
                {
                    _root = std::move(nodeIt->second);
                }
                else
                {
                    auto parentIt = rawLookup.find(static_cast<uint32_t>(rec.parent_id));
                    if (parentIt != rawLookup.end())
                        parentIt->second->children.push_back(std::move(nodeIt->second));
                }
            }

            postOrderComputeTotals(_root.get());
        }

        public:
        struct CreateResult
        {
            bool ok = false;
            int httpStatus = 200;
            std::string errorCode;
            std::string errorMessage;
            nlohmann::json fileJson = nlohmann::json::object();
        };

        void init(const std::string& filesBinPath, const std::string& workspaceDir)
        {
            _filesBinPath = filesBinPath;
            _workSpaceDir = workspaceDir;

            std::filesystem::create_directories(_workSpaceDir);

            _records = storage::readAllRecords<FileRecord>(_filesBinPath);
            if (_records.empty())
                seedDefaults();

            rebuildTree();
        }

        nlohmann::json toTreeJson() const
        {
            return nlohmann::json{{"ok", true}, {"root", preOrderToJson(_root.get())}};
        }

        const FileRecord* findRecord(uint32_t fileId) const
        {
            if (fileId >= _records.size() || _records[fileId].is_deleted != 0) return nullptr;
            return &_records[fileId];
        }

        const std::vector<FileRecord>& getAllRecords() const { return _records; }

        const std::string& workspaceDir() const { return _workSpaceDir; }

        std::filesystem::path resolveFilePath(uint32_t fileId) const
        {
            const FileRecord* rec = findRecord(fileId);
            if (!rec || rec->is_folder != 0) return {};
            const std::string rel = storage::readFixedString(rec->disk_rel_path, sizeof(rec->disk_rel_path));
            if (rel.empty()) return {};
            return std::filesystem::path(_workSpaceDir) / rel;
        }

        CreateResult createEntry(int32_t parentId,
                                 const std::string& name,
                                 bool isFolder,
                                 const std::string& initialContent)
        {
            CreateResult res;

            if (!isValidSegmentName(name))
            {
                res.httpStatus = 400;
                res.errorCode = "VALIDATION_ERROR";
                res.errorMessage = "Invalid file or folder name";
                return res;
            }

            if (!isFolder && !hasAllowedSourceExtension(name))
            {
                res.httpStatus = 400;
                res.errorCode = "VALIDATION_ERROR";
                res.errorMessage = "Only .cpp, .cc, .cxx, .h, .hpp files are allowed";
                return res;
            }

            if (parentId < 0)
            {
                res.httpStatus = 404;
                res.errorCode = "NOT_FOUND";
                res.errorMessage = "Parent folder not found";
                return res;
            }

            const FileRecord* parent = findRecord(static_cast<uint32_t>(parentId));
            if (!parent)
            {
                res.httpStatus = 404;
                res.errorCode = "NOT_FOUND";
                res.errorMessage = "Parent folder not found";
                return res;
            }

            if (parent->is_folder == 0)
            {
                res.httpStatus = 400;
                res.errorCode = "VALIDATION_ERROR";
                res.errorMessage = "Parent must be a folder";
                return res;
            }

            for (const auto& existing : _records)
            {
                if (existing.is_deleted == 0 &&
                    existing.parent_id == parentId &&
                    storage::readFixedString(existing.name, sizeof(existing.name)) == name)
                {
                    res.httpStatus = 409;
                    res.errorCode = "CONFLICT";
                    res.errorMessage = "An entry with that name already exists in this folder";
                    return res;
                }
            }

            const std::string parentRel =
                storage::readFixedString(parent->disk_rel_path, sizeof(parent->disk_rel_path));
            const std::string relPath = parentRel.empty() ? name : (parentRel + "/" + name);
            if (relPath.size() >= sizeof(FileRecord::disk_rel_path))
            {
                res.httpStatus = 400;
                res.errorCode = "VALIDATION_ERROR";
                res.errorMessage = "Relative path exceeds maximum length";
                return res;
            }

            const std::filesystem::path fullPath = std::filesystem::path(_workSpaceDir) / relPath;
            if (!isPathInsideWorkspace(fullPath))
            {
                res.httpStatus = 400;
                res.errorCode = "VALIDATION_ERROR";
                res.errorMessage = "Target path escapes workspace";
                return res;
            }

            std::error_code ec;
            if (isFolder)
            {
                std::filesystem::create_directories(fullPath, ec);
                if (ec)
                {
                    res.httpStatus = 500;
                    res.errorCode = "INTERNAL_ERROR";
                    res.errorMessage = "Failed to create directory on disk";
                    return res;
                }
            }
            else
            {
                if (fullPath.has_parent_path())
                {
                    std::filesystem::create_directories(fullPath.parent_path(), ec);
                }
                std::ofstream out(fullPath, std::ios::binary | std::ios::trunc);
                if (!out.is_open())
                {
                    res.httpStatus = 500;
                    res.errorCode = "INTERNAL_ERROR";
                    res.errorMessage = "Failed to create file on disk";
                    return res;
                }
                if (!initialContent.empty())
                {
                    out.write(initialContent.data(), static_cast<std::streamsize>(initialContent.size()));
                }
                out.flush();
                if (!out.good())
                {
                    res.httpStatus = 500;
                    res.errorCode = "INTERNAL_ERROR";
                    res.errorMessage = "Failed to write initial content";
                    return res;
                }
            }

            const auto [bytes, lines] = isFolder
                ? std::pair<uint32_t, uint32_t>{0, 0}
                : measureContent(initialContent);

            FileRecord rec{};
            rec.file_id = static_cast<uint32_t>(_records.size());
            rec.parent_id = parentId;
            rec.is_folder = isFolder ? 1 : 0;
            rec.is_deleted = 0;
            storage::copyFixedString(rec.name, sizeof(rec.name), name);
            storage::copyFixedString(rec.disk_rel_path, sizeof(rec.disk_rel_path), relPath);
            rec.size_bytes = bytes;
            rec.line_count = lines;
            rec.updated_at_epoch = nowEpoch();

            storage::appendRecord<FileRecord>(_filesBinPath, rec);
            _records.push_back(rec);
            rebuildTree();

            const uint32_t newId = rec.file_id;
            const int32_t newParentId = rec.parent_id;
            res.ok = true;
            res.httpStatus = 201;
            res.fileJson = nlohmann::json{
                {"file_id", newId},
                {"parent_id", newParentId},
                {"name", name},
                {"is_folder", isFolder},
                {"disk_rel_path", relPath},
                {"total_lines", lines},
                {"total_bytes", bytes}
            };
            return res;
        }

        bool softDeleteEntry(uint32_t fileId, std::string* errorMessage = nullptr)
        {
            if (fileId == 0)
            {
                if (errorMessage) *errorMessage = "Cannot delete the root folder";
                return false;
            }
            if (fileId >= _records.size())
            {
                if (errorMessage) *errorMessage = "File or folder not found";
                return false;
            }

            const FileRecord& current = _records[fileId];
            if (current.is_deleted != 0)
            {
                if (errorMessage) *errorMessage = "Entry is already deleted";
                return false;
            }

            if (current.is_folder != 0)
            {
                for (const auto& child : _records)
                {
                    if (child.is_deleted == 0 && child.parent_id >= 0 &&
                        static_cast<uint32_t>(child.parent_id) == fileId)
                    {
                        if (errorMessage) *errorMessage = "Cannot delete a non-empty folder";
                        return false;
                    }
                }
            }

            FileRecord rec = current;
            rec.is_deleted = 1;
            rec.updated_at_epoch = nowEpoch();
            if (!storage::updateRecordAt<FileRecord>(_filesBinPath, fileId, rec))
            {
                if (errorMessage) *errorMessage = "Failed to persist deletion";
                return false;
            }

            _records[fileId] = rec;
            rebuildTree();
            return true;
        }

        bool updateFileStats(uint32_t fileId, uint32_t lineCount, uint32_t sizeBytes)
        {
            const FileRecord* current = findRecord(fileId);
            if (!current || current->is_folder != 0) return false;

            FileRecord rec = *current;
            rec.line_count = lineCount;
            rec.size_bytes = sizeBytes;
            rec.updated_at_epoch = nowEpoch();

            if (!storage::updateRecordAt<FileRecord>(_filesBinPath, fileId, rec))
                return false;

            _records[fileId] = rec;
            rebuildTree();
            return true;
        }

    };
}
