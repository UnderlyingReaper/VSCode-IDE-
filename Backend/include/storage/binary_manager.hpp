#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

#ifndef _WIN32
#include <sys/stat.h>
#endif

#include "common/binary_records.hpp"

namespace include::storage
{
    inline constexpr char CFRG_MAGIC[4] = {'C', 'F', 'R', 'G'};
    inline constexpr uint32_t CFRG_VERSION = 1;

    inline void copyFixedString(char* dest, size_t destSize, const std::string& src)
    {
        if (!dest || destSize == 0) return;
        std::memset(dest, 0, destSize);
        const size_t copyLen = std::min(src.size(), destSize - 1);
        if (copyLen > 0)
        {
            std::memcpy(dest, src.data(), copyLen);
        }
        dest[destSize - 1] = '\0';
    }

    inline std::string readFixedString(const char* src, size_t maxLen)
    {
        if (!src || maxLen == 0) return "";
        size_t len = 0;
        while (len < maxLen && src[len] != '\0')
        {
            ++len;
        }
        return std::string(src, len);
    }

    inline void setPrivateFilePermissions(const std::string& path)
    {
#ifndef _WIN32
        ::chmod(path.c_str(), S_IRUSR | S_IWUSR);
#else
        (void)path;
#endif
    }

    inline bool isValidHeader(const CFRGHeader& hdr)
    {
        return std::memcmp(hdr.magic, CFRG_MAGIC, 4) == 0 && hdr.version == CFRG_VERSION;
    }

    inline CFRGHeader initOrLoadHeader(const std::string& path)
    {
        std::filesystem::path fsPath(path);
        if (fsPath.has_parent_path())
        {
            std::filesystem::create_directories(fsPath.parent_path());
        }

        std::error_code ec;
        const bool exists = std::filesystem::exists(fsPath, ec);
        const uintmax_t fileSize = exists ? std::filesystem::file_size(fsPath, ec) : 0;

        if (!exists || fileSize == 0)
        {
            CFRGHeader hdr{};
            std::memcpy(hdr.magic, CFRG_MAGIC, 4);
            hdr.version = CFRG_VERSION;
            hdr.record_count = 0;

            std::ofstream out(path, std::ios::binary | std::ios::trunc);
            if (!out.is_open())
            {
                throw std::runtime_error("Failed to create binary file: " + path);
            }
            out.write(reinterpret_cast<const char*>(&hdr), sizeof(CFRGHeader));
            out.flush();
            if (!out.good())
            {
                throw std::runtime_error("Failed to write CFRG header to: " + path);
            }
            return hdr;
        }

        if (fileSize < sizeof(CFRGHeader))
        {
            throw std::runtime_error("Corrupt binary file (truncated header): " + path);
        }

        std::ifstream in(path, std::ios::binary);
        if (!in.is_open())
        {
            throw std::runtime_error("Failed to open binary file: " + path);
        }

        CFRGHeader hdr{};
        in.read(reinterpret_cast<char*>(&hdr), sizeof(CFRGHeader));
        if (!in.good() || !isValidHeader(hdr))
        {
            throw std::runtime_error("Invalid CFRG magic or version in: " + path);
        }

        return hdr;
    }

    template <typename T>
    uint32_t appendRecord(const std::string& path, const T& record)
    {
        static_assert(std::is_trivially_copyable_v<T>, "Binary record must be trivially copyable");

        initOrLoadHeader(path);

        std::fstream file(path, std::ios::binary | std::ios::in | std::ios::out);
        if (!file.is_open())
        {
            throw std::runtime_error("Failed to open binary file for append: " + path);
        }

        CFRGHeader hdr{};
        file.read(reinterpret_cast<char*>(&hdr), sizeof(CFRGHeader));
        if (!file.good() || !isValidHeader(hdr))
        {
            throw std::runtime_error("Invalid CFRG header during append: " + path);
        }

        if (hdr.record_count == std::numeric_limits<uint32_t>::max())
        {
            throw std::runtime_error("Binary record count overflow in: " + path);
        }

        const uint32_t index = hdr.record_count;
        const std::streamoff offset =
            static_cast<std::streamoff>(sizeof(CFRGHeader)) +
            static_cast<std::streamoff>(index) * static_cast<std::streamoff>(sizeof(T));

        file.seekp(offset, std::ios::beg);
        file.write(reinterpret_cast<const char*>(&record), sizeof(T));

        uint32_t newCount = index + 1;
        file.seekp(static_cast<std::streamoff>(offsetof(CFRGHeader, record_count)), std::ios::beg);
        file.write(reinterpret_cast<const char*>(&newCount), sizeof(uint32_t));
        file.flush();

        if (!file.good())
        {
            throw std::runtime_error("Failed to append record to: " + path);
        }

        return index;
    }

    template <typename T>
    bool readRecordAt(const std::string& path, uint32_t index, T& outRecord)
    {
        static_assert(std::is_trivially_copyable_v<T>, "Binary record must be trivially copyable");

        std::ifstream file(path, std::ios::binary);
        if (!file.is_open()) return false;

        CFRGHeader hdr{};
        file.read(reinterpret_cast<char*>(&hdr), sizeof(CFRGHeader));
        if (!file.good() || !isValidHeader(hdr)) return false;
        if (index >= hdr.record_count) return false;

        const std::streamoff offset =
            static_cast<std::streamoff>(sizeof(CFRGHeader)) +
            static_cast<std::streamoff>(index) * static_cast<std::streamoff>(sizeof(T));

        file.seekg(offset, std::ios::beg);
        file.read(reinterpret_cast<char*>(&outRecord), sizeof(T));
        return file.good();
    }

    template <typename T>
    bool updateRecordAt(const std::string& path, uint32_t index, const T& record)
    {
        static_assert(std::is_trivially_copyable_v<T>, "Binary record must be trivially copyable");

        // Never open with ios::out alone — always include ios::in to preserve file contents.
        std::fstream file(path, std::ios::binary | std::ios::in | std::ios::out);
        if (!file.is_open()) return false;

        CFRGHeader hdr{};
        file.read(reinterpret_cast<char*>(&hdr), sizeof(CFRGHeader));
        if (!file.good() || !isValidHeader(hdr)) return false;
        if (index >= hdr.record_count) return false;

        const std::streamoff offset =
            static_cast<std::streamoff>(sizeof(CFRGHeader)) +
            static_cast<std::streamoff>(index) * static_cast<std::streamoff>(sizeof(T));

        file.seekp(offset, std::ios::beg);
        file.write(reinterpret_cast<const char*>(&record), sizeof(T));
        file.flush();
        return file.good();
    }

    template <typename T>
    std::vector<T> readAllRecords(const std::string& path)
    {
        static_assert(std::is_trivially_copyable_v<T>, "Binary record must be trivially copyable");

        const CFRGHeader hdr = initOrLoadHeader(path);
        if (hdr.record_count == 0)
        {
            return {};
        }

        const uint64_t expectedBytes =
            static_cast<uint64_t>(sizeof(CFRGHeader)) +
            static_cast<uint64_t>(hdr.record_count) * static_cast<uint64_t>(sizeof(T));
        const uintmax_t actualSize = std::filesystem::file_size(path);
        if (actualSize < expectedBytes)
        {
            throw std::runtime_error("Corrupt CFRG file (record_count exceeds file size): " + path);
        }

        std::ifstream file(path, std::ios::binary);
        if (!file.is_open())
        {
            throw std::runtime_error("Failed to open binary file for read: " + path);
        }

        file.seekg(static_cast<std::streamoff>(sizeof(CFRGHeader)), std::ios::beg);
        std::vector<T> records(hdr.record_count);
        file.read(reinterpret_cast<char*>(records.data()),
                  static_cast<std::streamsize>(hdr.record_count) * static_cast<std::streamsize>(sizeof(T)));
        if (!file.good())
        {
            throw std::runtime_error("Failed while reading records from: " + path);
        }

        return records;
    }
}
