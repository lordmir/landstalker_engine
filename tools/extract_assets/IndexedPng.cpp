#include "IndexedPng.h"

#include <png.h>

#include <csetjmp>
#include <cstring>
#include <stdexcept>
#include <string>

namespace
{
    struct WriteState
    {
        std::vector<uint8_t>* out;
        char error[256];
    };

    // libpng reports errors by longjmp-ing back to the setjmp in WritePng (it is C, so C++
    // exceptions mustn't be thrown through it). Keep the message for the exception thrown after.
    void OnError(png_structp png, png_const_charp message)
    {
        auto* state = static_cast<WriteState*>(png_get_error_ptr(png));
        std::strncpy(state->error, message, sizeof(state->error) - 1);
        png_longjmp(png, 1);
    }

    void OnWarning(png_structp, png_const_charp)
    {
    }

    void OnWrite(png_structp png, png_bytep data, png_size_t length)
    {
        auto* state = static_cast<WriteState*>(png_get_io_ptr(png));
        state->out->insert(state->out->end(), data, data + length);
    }

    void OnFlush(png_structp)
    {
    }

    // Only C calls between setjmp and returning, so a longjmp skips no C++ destructors
    bool WritePng(png_structp png, png_infop info, WriteState* state, std::size_t width, std::size_t height,
        const uint8_t* pixels, png_color* plte, int plte_size, int bit_depth)
    {
        if (setjmp(png_jmpbuf(png)))
        {
            return false;
        }
        png_set_write_fn(png, state, OnWrite, OnFlush);
        png_set_IHDR(png, info, static_cast<png_uint_32>(width), static_cast<png_uint_32>(height), bit_depth,
            PNG_COLOR_TYPE_PALETTE, PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
        png_set_PLTE(png, info, plte, plte_size);
        png_byte transparent = 0; // Index 0 is transparent, as on the Mega Drive
        png_set_tRNS(png, info, &transparent, 1, nullptr);
        png_write_info(png, info);
        png_set_packing(png); // Rows are one byte per pixel; pack them to bit_depth
        for (std::size_t y = 0; y < height; ++y)
        {
            png_write_row(png, pixels + y * width);
        }
        png_write_end(png, nullptr);
        return true;
    }
}

std::vector<uint8_t> EncodeIndexedPng(std::size_t width, std::size_t height, const std::vector<uint8_t>& pixels,
    const std::vector<uint32_t>& palette, int bit_depth)
{
    if (bit_depth != 1 && bit_depth != 2 && bit_depth != 4 && bit_depth != 8)
    {
        throw std::runtime_error("PNG encoding failed: unsupported bit depth " + std::to_string(bit_depth));
    }
    if (width == 0 || height == 0 || pixels.size() != width * height || palette.empty()
        || palette.size() > (1u << bit_depth))
    {
        throw std::runtime_error("PNG encoding failed: bad image dimensions or palette");
    }
    for (const uint8_t p : pixels)
    {
        if (p >= palette.size())
        {
            throw std::runtime_error("PNG encoding failed: pixel value " + std::to_string(p) + " has no palette entry");
        }
    }

    std::vector<png_color> plte;
    for (const uint32_t rgb : palette)
    {
        plte.push_back({ static_cast<png_byte>(rgb >> 16), static_cast<png_byte>(rgb >> 8), static_cast<png_byte>(rgb) });
    }
    std::vector<uint8_t> out;
    WriteState state{ &out, {} };

    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, &state, OnError, OnWarning);
    png_infop info = png ? png_create_info_struct(png) : nullptr;
    const bool ok = info && WritePng(png, info, &state, width, height, pixels.data(), plte.data(),
        static_cast<int>(plte.size()), bit_depth);
    png_destroy_write_struct(&png, info ? &info : nullptr);
    if (!ok)
    {
        throw std::runtime_error(std::string("PNG encoding failed: ") + (state.error[0] ? state.error : "out of memory"));
    }
    return out;
}
