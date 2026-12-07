#pragma once

#include <array>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <random>
#include <sstream>
#include <string>
#include <vector>

namespace include::proctoring::crypto
{
    inline uint32_t rotr32(uint32_t x, uint32_t n)
    {
        return (x >> n) | (x << (32 - n));
    }

    inline std::string bytesToHex(const uint8_t* data, size_t len)
    {
        static constexpr char HEX[] = "0123456789abcdef";
        std::string out;
        out.resize(len * 2);
        for (size_t i = 0; i < len; ++i)
        {
            out[2 * i] = HEX[(data[i] >> 4) & 0x0F];
            out[2 * i + 1] = HEX[data[i] & 0x0F];
        }
        return out;
    }

    inline std::string sha256Hex(const std::string& input)
    {
        static constexpr std::array<uint32_t, 64> K = {
            0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
            0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
            0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
            0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
            0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
            0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
            0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
            0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
            0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
            0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
            0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
            0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
            0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
            0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
            0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
            0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
        };

        std::array<uint32_t, 8> h = {
            0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
            0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
        };

        std::vector<uint8_t> msg(input.begin(), input.end());
        const uint64_t bitLen = static_cast<uint64_t>(msg.size()) * 8ULL;

        msg.push_back(0x80u);
        while ((msg.size() % 64) != 56)
        {
            msg.push_back(0x00u);
        }
        for (int shift = 56; shift >= 0; shift -= 8)
        {
            msg.push_back(static_cast<uint8_t>((bitLen >> shift) & 0xFFu));
        }

        for (size_t offset = 0; offset < msg.size(); offset += 64)
        {
            std::array<uint32_t, 64> w{};
            for (size_t i = 0; i < 16; ++i)
            {
                const size_t idx = offset + i * 4;
                w[i] = (static_cast<uint32_t>(msg[idx]) << 24) |
                       (static_cast<uint32_t>(msg[idx + 1]) << 16) |
                       (static_cast<uint32_t>(msg[idx + 2]) << 8) |
                       static_cast<uint32_t>(msg[idx + 3]);
            }
            for (size_t i = 16; i < 64; ++i)
            {
                const uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
                const uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
                w[i] = w[i - 16] + s0 + w[i - 7] + s1;
            }

            uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
            uint32_t e = h[4], f = h[5], g = h[6], hh = h[7];

            for (size_t i = 0; i < 64; ++i)
            {
                const uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
                const uint32_t ch = (e & f) ^ ((~e) & g);
                const uint32_t temp1 = hh + S1 + ch + K[i] + w[i];
                const uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
                const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
                const uint32_t temp2 = S0 + maj;

                hh = g;
                g = f;
                f = e;
                e = d + temp1;
                d = c;
                c = b;
                b = a;
                a = temp1 + temp2;
            }

            h[0] += a; h[1] += b; h[2] += c; h[3] += d;
            h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
        }

        std::array<uint8_t, 32> digest{};
        for (size_t i = 0; i < 8; ++i)
        {
            digest[i * 4 + 0] = static_cast<uint8_t>((h[i] >> 24) & 0xFFu);
            digest[i * 4 + 1] = static_cast<uint8_t>((h[i] >> 16) & 0xFFu);
            digest[i * 4 + 2] = static_cast<uint8_t>((h[i] >> 8) & 0xFFu);
            digest[i * 4 + 3] = static_cast<uint8_t>(h[i] & 0xFFu);
        }
        return bytesToHex(digest.data(), digest.size());
    }

    inline std::string randomHexBytes(size_t numBytes)
    {
        std::vector<uint8_t> buf(numBytes, 0);
        bool filled = false;

        std::ifstream urandom("/dev/urandom", std::ios::binary);
        if (urandom.is_open())
        {
            urandom.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(numBytes));
            filled = urandom.good();
        }

        if (!filled)
        {
            std::random_device rd;
            for (size_t i = 0; i < numBytes; ++i)
            {
                buf[i] = static_cast<uint8_t>(rd() & 0xFFu);
            }
        }

        return bytesToHex(buf.data(), buf.size());
    }

    inline std::string generateSessionToken()
    {
        return "tok_" + randomHexBytes(32);
    }

    inline bool constantTimeEquals(const std::string& a, const std::string& b)
    {
        if (a.size() != b.size()) return false;
        unsigned char diff = 0;
        for (size_t i = 0; i < a.size(); ++i)
        {
            diff |= static_cast<unsigned char>(a[i] ^ b[i]);
        }
        return diff == 0;
    }

    inline std::string computeSaltedDigest48(const std::string& salt16,
                                             const std::string& username,
                                             const std::string& password)
    {
        std::string digest = sha256Hex(salt16 + "|" + username + "|" + password);
        for (int iter = 1; iter < 1000; ++iter)
        {
            digest = sha256Hex(salt16 + "|" + digest);
        }
        return digest.substr(0, 48);
    }

    inline std::string hashPassword(const std::string& username, const std::string& password)
    {
        const std::string salt = randomHexBytes(8); // 16 hex chars
        return salt + computeSaltedDigest48(salt, username, password);
    }

    inline bool verifyPassword(const std::string& username,
                               const std::string& password,
                               const std::string& storedHash)
    {
        if (storedHash.size() != 64) return false;
        const std::string salt = storedHash.substr(0, 16);
        const std::string expected = salt + computeSaltedDigest48(salt, username, password);
        return constantTimeEquals(storedHash, expected);
    }
}
