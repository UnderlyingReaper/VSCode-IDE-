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

        static std::pair<uint32_t, uint32_t> measureFile(const std::filesystem::path& p)
        {
            std::ifstream in(p, std::ios::binary);
            if(!in.is_open()) return {0, 0};

            std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            uint32_t bytes = static_cast<uint32_t>(content.size());
            uint32_t lines = content.empty() ? 0 : 1 + static_cast<uint32_t>(std::count(content.begin(), content.end(), '\n'));

            return {bytes, lines};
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

    };
}
