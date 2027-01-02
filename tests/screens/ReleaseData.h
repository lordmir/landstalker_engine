#ifndef _TESTS_SCREENS_RELEASE_DATA_H_
#define _TESTS_SCREENS_RELEASE_DATA_H_

// The six releases' data the static screens' tests take (the user's, given as arguments): each
// retail ROM, and each release's build of the disassembly (landstalker_<release>.bin with its .lst
// and .sym, and its entry point landstalker_<release>.asm), checked by md5 before a test reads them,
// and labels' addresses from a build's listing.

#include <array>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace screens_test
{
    struct Release
    {
        const char* name;   // landstalker_<name>.*
        const char* retail; // The retail ROM's md5
        // The frames the island map's loads take at each of its places, and elsewhere: measured in an
        // emulator (BlastEm 1.0.0), by the game's VBlank counter from the screen's start to its loads' end
        std::array<int, 7> map_loading;
    };

    constexpr std::array<Release, 6> RELEASES = { {
        { "us", "04ae2b65f3a11a7504339e60735beed8", { 12, 11, 12, 12, 12, 12, 11 } },
        { "eur", "6397f7029f90f59881bdc4174eafb52f", { 8, 8, 8, 9, 8, 9, 7 } },
        { "de", "2b6ee5677a6233fd98f0b90b51684991", { 9, 8, 9, 9, 9, 9, 8 } },
        { "fr", "0bee733207842672479cc0f2775290ba", { 8, 8, 8, 9, 8, 9, 7 } },
        { "jp", "d9a7922681a126653dc16a0d907d7f32", { 11, 11, 11, 12, 11, 12, 11 } },
        { "beta", "8411ed74c77f2282bb0cd9398027cdee", { 12, 11, 12, 12, 12, 12, 11 } },
    } };

    // RFC 1321
    inline std::string Md5(const std::vector<uint8_t>& data)
    {
        static const uint32_t K[64] = {
            0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
            0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
            0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
            0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
            0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
            0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
            0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
            0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391 };
        static const int R[64] = { 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9,
            14, 20, 5, 9, 14, 20, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10,
            15, 21, 6, 10, 15, 21 };
        std::vector<uint8_t> msg = data;
        const uint64_t bits = static_cast<uint64_t>(data.size()) * 8;
        msg.push_back(0x80);
        while (msg.size() % 64 != 56)
        {
            msg.push_back(0);
        }
        for (int i = 0; i < 8; ++i)
        {
            msg.push_back(static_cast<uint8_t>(bits >> (8 * i)));
        }
        uint32_t h[4] = { 0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476 };
        for (std::size_t chunk = 0; chunk < msg.size(); chunk += 64)
        {
            uint32_t w[16];
            for (int i = 0; i < 16; ++i)
            {
                w[i] = static_cast<uint32_t>(msg[chunk + 4 * i]) | static_cast<uint32_t>(msg[chunk + 4 * i + 1]) << 8 |
                       static_cast<uint32_t>(msg[chunk + 4 * i + 2]) << 16 | static_cast<uint32_t>(msg[chunk + 4 * i + 3]) << 24;
            }
            uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
            for (int i = 0; i < 64; ++i)
            {
                uint32_t f = 0;
                int g = 0;
                if (i < 16) { f = (b & c) | (~b & d); g = i; }
                else if (i < 32) { f = (d & b) | (~d & c); g = (5 * i + 1) % 16; }
                else if (i < 48) { f = b ^ c ^ d; g = (3 * i + 5) % 16; }
                else { f = c ^ (b | ~d); g = (7 * i) % 16; }
                const uint32_t t = d;
                d = c;
                c = b;
                const uint32_t x = a + f + K[i] + w[g];
                b = b + ((x << R[i]) | (x >> (32 - R[i])));
                a = t;
            }
            h[0] += a;
            h[1] += b;
            h[2] += c;
            h[3] += d;
        }
        std::string hex;
        for (const uint32_t v : h)
        {
            for (int i = 0; i < 4; ++i)
            {
                char byte[3];
                std::snprintf(byte, sizeof(byte), "%02x", static_cast<unsigned>((v >> (8 * i)) & 0xFF));
                hex += byte;
            }
        }
        return hex;
    }

    inline std::vector<uint8_t> ReadFile(const std::filesystem::path& path)
    {
        std::ifstream in(path, std::ios::binary);
        return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }

    // Empty if the file is the release's retail ROM; else what is wrong
    inline std::string CheckRetail(const std::filesystem::path& path, const Release& release)
    {
        if (!std::filesystem::exists(path))
        {
            return path.string() + " is missing";
        }
        const std::string md5 = Md5(ReadFile(path));
        return md5 == release.retail ? std::string() : path.string() + " isn't the retail " + release.name + " ROM (md5 " + md5 + ")";
    }

    // Empty if the file is the release's build of the disassembly, which is the retail ROM; else what
    // is wrong
    inline std::string CheckBuild(const std::filesystem::path& path, const Release& release)
    {
        if (!std::filesystem::exists(path))
        {
            return path.string() + " is missing";
        }
        const std::string md5 = Md5(ReadFile(path));
        return md5 == release.retail ? std::string() : path.string() + " isn't the retail " + release.name + " build (md5 " + md5 + "): rebuild the disassembly";
    }

    // A label's address in a build's listing (landstalker_<release>.lst: "000389C0   DisplayLithograph:")
    inline std::optional<uint32_t> LabelAddress(const std::filesystem::path& lst, const std::string& label)
    {
        std::ifstream in(lst);
        std::string line;
        while (std::getline(in, line))
        {
            std::istringstream fields(line);
            std::string address;
            std::string name;
            if (fields >> address >> name && name == label + ":" && address.size() == 8 &&
                address.find_first_not_of("0123456789ABCDEFabcdef") == std::string::npos)
            {
                std::string rest;
                if (!(fields >> rest))
                {
                    return static_cast<uint32_t>(std::stoul(address, nullptr, 16));
                }
            }
        }
        return std::nullopt;
    }
}

#endif // _TESTS_SCREENS_RELEASE_DATA_H_
