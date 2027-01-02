#ifndef _TESTS_SCREENS_PNG_WRITER_H_
#define _TESTS_SCREENS_PNG_WRITER_H_

// PNGs of any kind made in a test: one filter-0 row after another, stored (not compressed)

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

namespace screens_test
{
    struct Png
    {
        int width = 0, height = 0;
        int bit_depth = 8;
        int colour_type = 3; // 0 grey, 2 RGB, 3 indexed, 4 grey + alpha, 6 RGBA
        std::vector<uint8_t> rows; // Each row's bytes, packed as PNG has them (no filter bytes)
        std::vector<uint32_t> palette; // 0xRRGGBB
        std::vector<uint8_t> trns;

        std::string Make() const
        {
            std::string out("\x89PNG\r\n\x1a\n", 8);
            std::string ihdr = Big(static_cast<uint32_t>(width)) + Big(static_cast<uint32_t>(height));
            for (const int value : {bit_depth, colour_type, 0, 0, 0})
            {
                ihdr += static_cast<char>(value);
            }
            Chunk(out, "IHDR", ihdr);
            if (!palette.empty())
            {
                std::string plte;
                for (const uint32_t colour : palette)
                {
                    plte += Big(colour).substr(1);
                }
                Chunk(out, "PLTE", plte);
            }
            if (!trns.empty())
            {
                Chunk(out, "tRNS", std::string(trns.begin(), trns.end()));
            }
            std::string raw;
            const std::size_t stride = rows.size() / static_cast<std::size_t>(height);
            for (std::size_t y = 0; y < static_cast<std::size_t>(height); ++y)
            {
                raw += '\0';
                raw.append(rows.begin() + static_cast<std::ptrdiff_t>(y * stride), rows.begin() + static_cast<std::ptrdiff_t>((y + 1) * stride));
            }
            std::string idat("\x78\x01", 2);
            for (std::size_t at = 0; at < raw.size(); at += 0xFFFF)
            {
                const std::string block = raw.substr(at, 0xFFFF);
                const auto size = static_cast<uint16_t>(block.size());
                idat += static_cast<char>(at + 0xFFFF >= raw.size());
                for (const uint16_t word : {size, static_cast<uint16_t>(~size)})
                {
                    idat += static_cast<char>(word & 0xFF);
                    idat += static_cast<char>(word >> 8);
                }
                idat += block;
            }
            uint32_t a = 1, b = 0;
            for (const char c : raw)
            {
                a = (a + static_cast<uint8_t>(c)) % 65521;
                b = (b + a) % 65521;
            }
            Chunk(out, "IDAT", idat + Big(b << 16 | a));
            Chunk(out, "IEND", "");
            return out;
        }

    private:
        static std::string Big(uint32_t value)
        {
            std::string out;
            for (int shift = 24; shift >= 0; shift -= 8)
            {
                out += static_cast<char>(value >> shift & 0xFF);
            }
            return out;
        }
        static void Chunk(std::string& out, const std::string& type, const std::string& data)
        {
            uint32_t crc = 0xFFFFFFFF;
            for (const char c : type + data)
            {
                crc ^= static_cast<uint8_t>(c);
                for (int bit = 0; bit < 8; ++bit)
                {
                    crc = crc >> 1 ^ (crc & 1 ? 0xEDB88320 : 0);
                }
            }
            out += Big(static_cast<uint32_t>(data.size())) + type + data + Big(~crc);
        }
    };
}

#endif // _TESTS_SCREENS_PNG_WRITER_H_
