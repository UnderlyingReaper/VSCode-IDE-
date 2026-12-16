#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <list>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

#include "common/binary_records.hpp"
#include "json.hpp"
#include "proctoring/crypto_utils.hpp"
#include "storage/binary_manager.hpp"

namespace include::proctoring
{
    struct AuditVerifyResult
    {
        bool integrity_valid = true;
        size_t checked_nodes = 0;
        int64_t tampered_event_id = -1;
    };

    class AuditChain
    {
    private:
        std::string filePath_;
        std::list<AuditRecord> chain_;

        static uint64_t currentEpochSeconds()
        {
            const auto now = std::chrono::system_clock::now();
            return static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count());
        }

        static uint64_t expectedFileSize(const CFRGHeader& hdr)
        {
            return sizeof(CFRGHeader) + static_cast<uint64_t>(hdr.record_count) * sizeof(AuditRecord);
        }

        static bool readDiskHeader(std::ifstream& file, CFRGHeader& hdr)
        {
            const auto size = file.tellg();
            file.seekg(0);
            return file.read(reinterpret_cast<char*>(&hdr), sizeof(hdr)) &&
                   storage::isValidHeader(hdr) &&
                   size == static_cast<std::streamoff>(expectedFileSize(hdr));
        }

        template <size_t N>
        static void copyCanonicalString(char (&dest)[N], const std::string& src)
        {
            storage::copyFixedString(dest, N, src.substr(0, src.find('\0')));
        }

        template <size_t N>
        static bool hasCanonicalPadding(const char (&field)[N])
        {
            const char* end = field + N;
            const char* terminator = std::find(field, end, '\0');
            return terminator != end && std::all_of(terminator, end, [](char byte) { return byte == '\0'; });
        }

    public:
        static std::string genesisHash()
        {
            return std::string(64, '0');
        }

        static std::string computeRecordHash(const AuditRecord& rec)
        {
            const std::string prevHash = storage::readFixedString(rec.prev_hash, sizeof(rec.prev_hash));
            const uint32_t eventId = rec.event_id;
            const uint64_t ts = rec.timestamp_epoch;
            const std::string actor = storage::readFixedString(rec.actor, sizeof(rec.actor));
            const std::string eventType = storage::readFixedString(rec.event_type, sizeof(rec.event_type));
            const std::string details = storage::readFixedString(rec.details, sizeof(rec.details));
            const std::string input = prevHash + "|" + std::to_string(eventId) + "|" + std::to_string(ts) +
                                      "|" + actor + "|" + eventType + "|" + details;
            return crypto::sha256Hex(input);
        }

        void init(const std::string& path)
        {
            filePath_ = path;
            chain_.clear();

            try
            {
                std::error_code ec;
                const auto size = std::filesystem::file_size(filePath_, ec);
                // The storage initializer would rewrite an existing zero-byte file.
                if (ec == std::errc::no_such_file_or_directory || (!ec && size >= sizeof(CFRGHeader)))
                {
                    const CFRGHeader hdr = storage::initOrLoadHeader(filePath_);
                    if (hdr.record_count != 0 && size == expectedFileSize(hdr))
                    {
                        const auto records = storage::readAllRecords<AuditRecord>(filePath_);
                        chain_.assign(records.begin(), records.end());
                    }
                }
            }
            catch (const std::runtime_error&)
            {
                // Verification reads the original file and reports invalid storage.
            }
            storage::setPrivateFilePermissions(filePath_);
        }

        bool appendEvent(const std::string& actor, const std::string& eventType, const std::string& details)
        {
            {
                // Protect malformed files and keep disk indices aligned with the loaded chain.
                std::ifstream file(filePath_, std::ios::binary | std::ios::ate);
                CFRGHeader hdr{};
                if (!readDiskHeader(file, hdr) || hdr.record_count != chain_.size()) return false;
            }

            AuditRecord rec{};
            rec.event_id = static_cast<uint32_t>(chain_.size());
            rec.timestamp_epoch = currentEpochSeconds();
            copyCanonicalString(rec.actor, actor);
            copyCanonicalString(rec.event_type, eventType);
            copyCanonicalString(rec.details, details);

            const std::string prevHash = chain_.empty()
                ? genesisHash()
                : storage::readFixedString(chain_.back().curr_hash, sizeof(chain_.back().curr_hash));
            storage::copyFixedString(rec.prev_hash, sizeof(rec.prev_hash), prevHash);
            const std::string currHash = computeRecordHash(rec);
            storage::copyFixedString(rec.curr_hash, sizeof(rec.curr_hash), currHash);

            try
            {
                storage::appendRecord<AuditRecord>(filePath_, rec);
            }
            catch (const std::runtime_error&)
            {
                return false;
            }
            chain_.push_back(rec);
            return true;
        }

        AuditVerifyResult verifyIntegrity() const
        {
            std::ifstream file(filePath_, std::ios::binary | std::ios::ate);
            CFRGHeader hdr{};
            if (!readDiskHeader(file, hdr)) return {false, 0, 0};

            std::list<AuditRecord> records;
            for (uint32_t i = 0; i < hdr.record_count; ++i)
            {
                AuditRecord rec{};
                if (!file.read(reinterpret_cast<char*>(&rec), sizeof(rec))) return {false, 0, 0};
                records.push_back(rec);
            }

            size_t checked = 0;
            std::string expectedPrevHash = genesisHash();
            for (const AuditRecord& rec : records)
            {
                const size_t expectedIndex = checked++;
                const std::string prevHash = storage::readFixedString(rec.prev_hash, sizeof(rec.prev_hash));
                const std::string currHash = storage::readFixedString(rec.curr_hash, sizeof(rec.curr_hash));
                if (rec.event_id != expectedIndex ||
                    !hasCanonicalPadding(rec.actor) || !hasCanonicalPadding(rec.event_type) ||
                    !hasCanonicalPadding(rec.details) || !hasCanonicalPadding(rec.prev_hash) ||
                    !hasCanonicalPadding(rec.curr_hash) || prevHash != expectedPrevHash ||
                    currHash != computeRecordHash(rec))
                {
                    return {false, checked, static_cast<int64_t>(expectedIndex)};
                }
                expectedPrevHash = currHash;
            }
            if (records.size() != chain_.size())
            {
                return {false, checked, static_cast<int64_t>(std::min(records.size(), chain_.size()))};
            }
            if (!chain_.empty() &&
                storage::readFixedString(records.back().curr_hash, sizeof(records.back().curr_hash)) !=
                storage::readFixedString(chain_.back().curr_hash, sizeof(chain_.back().curr_hash)))
            {
                return {false, checked, static_cast<int64_t>(chain_.size() - 1)};
            }
            return {true, checked, -1};
        }

        nlohmann::json toEventsJson() const
        {
            nlohmann::json events = nlohmann::json::array();
            for (const AuditRecord& rec : chain_)
            {
                const uint32_t eventId = rec.event_id;
                const uint64_t timestamp = rec.timestamp_epoch;
                events.push_back({
                    {"event_id", eventId},
                    {"timestamp_epoch", timestamp},
                    {"actor", storage::readFixedString(rec.actor, sizeof(rec.actor))},
                    {"event_type", storage::readFixedString(rec.event_type, sizeof(rec.event_type))},
                    {"details", storage::readFixedString(rec.details, sizeof(rec.details))},
                    {"prev_hash", storage::readFixedString(rec.prev_hash, sizeof(rec.prev_hash))},
                    {"curr_hash", storage::readFixedString(rec.curr_hash, sizeof(rec.curr_hash))}
                });
            }
            return {{"ok", true}, {"events", std::move(events)}};
        }

        nlohmann::json toVerifyJson() const
        {
            const AuditVerifyResult result = verifyIntegrity();
            return {
                {"ok", true},
                {"integrity_valid", result.integrity_valid},
                {"checked_nodes", result.checked_nodes},
                {"tampered_event_id", result.tampered_event_id}
            };
        }
    };
}
