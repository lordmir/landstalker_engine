#include "IndexedPng.h"

#include <png.h>

#include <csetjmp>
#include <cstring>
#include <stdexcept>
#include <string>

namespace
{
    constexpr std::size_t MAX_SIDE = 16384;

    struct ReadState
    {
        const uint8_t* data = nullptr;
        std::size_t size = 0;
        std::size_t pos = 0;
        std::string error;
        bool indexed = false;
        IndexedPng image;
        std::vector<png_bytep> rows;
    };

    // libpng reports errors by longjmp-ing back to the setjmp in ReadPng (it is C, so C++ exceptions
    // must not pass through it)
    void OnError(png_structp png, png_const_charp message)
    {
        auto* state = static_cast<ReadState*>(png_get_error_ptr(png));
        state->error = message ? message : "unknown error";
        png_longjmp(png, 1);
    }

    void OnWarning(png_structp, png_const_charp)
    {
    }

    void OnRead(png_structp png, png_bytep out, png_size_t length)
    {
        auto* state = static_cast<ReadState*>(png_get_io_ptr(png));
        if (length > state->size - state->pos)
        {
            png_error(png, "unexpected end of file");
        }
        std::memcpy(out, state->data + state->pos, length);
        state->pos += length;
    }

    // Everything that can longjmp happens here; the C++ objects it touches live in `state`, which
    // outlives it, so a longjmp skips no destructors
    bool ReadPng(png_structp png, png_infop info, ReadState* state)
    {
        if (setjmp(png_jmpbuf(png)))
        {
            return false;
        }
        png_set_read_fn(png, state, OnRead);
        png_read_info(png, info);
        if (png_get_color_type(png, info) != PNG_COLOR_TYPE_PALETTE)
        {
            return true; // Decodes, but isn't indexed
        }
        state->indexed = true;
        const png_uint_32 width = png_get_image_width(png, info);
        const png_uint_32 height = png_get_image_height(png, info);
        if (width == 0 || height == 0 || width > MAX_SIDE || height > MAX_SIDE)
        {
            png_error(png, "bad image size");
        }
        state->image.width = width;
        state->image.height = height;
        state->image.bit_depth = png_get_bit_depth(png, info);
        png_set_packing(png); // One byte per pixel, whatever the bit depth
        if (png_set_interlace_handling(png) < 1)
        {
            png_error(png, "bad interlace");
        }
        png_read_update_info(png, info);
        if (png_get_rowbytes(png, info) != width)
        {
            png_error(png, "unexpected row size");
        }
        state->image.pixels.resize(static_cast<std::size_t>(width) * height);
        state->rows.resize(height);
        for (png_uint_32 y = 0; y < height; ++y)
        {
            state->rows[y] = state->image.pixels.data() + static_cast<std::size_t>(y) * width;
        }
        png_read_image(png, state->rows.data());
        png_read_end(png, nullptr);
        return true;
    }
}

IndexedPng DecodeIndexedPng(const std::vector<uint8_t>& data, const std::string& what)
{
    if (data.size() < 8 || png_sig_cmp(data.data(), 0, 8) != 0)
    {
        throw std::runtime_error(what + " is not a PNG file");
    }
    ReadState state;
    state.data = data.data();
    state.size = data.size();
    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, &state, OnError, OnWarning);
    if (!png)
    {
        throw std::runtime_error("Unable to read " + what + ": out of memory");
    }
    png_infop info = png_create_info_struct(png);
    const bool ok = info && ReadPng(png, info, &state);
    png_destroy_read_struct(&png, info ? &info : nullptr, nullptr);
    if (!ok)
    {
        throw std::runtime_error("Unable to read " + what + ": " + (state.error.empty() ? "out of memory" : state.error));
    }
    if (!state.indexed)
    {
        throw std::runtime_error(what + " is not an indexed (palette) PNG");
    }
    return std::move(state.image);
}

namespace
{
    struct WriteState
    {
        std::vector<uint8_t>* out;
        char error[256];
    };

    // libpng reports errors by longjmp-ing back to the setjmp in WritePng (it is C, so C++
    // exceptions mustn't be thrown through it). Keep the message for the exception thrown after.
    void OnWriteError(png_structp png, png_const_charp message)
    {
        auto* state = static_cast<WriteState*>(png_get_error_ptr(png));
        std::strncpy(state->error, message, sizeof(state->error) - 1);
        png_longjmp(png, 1);
    }

    void OnWriteWarning(png_structp, png_const_charp)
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

    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, &state, OnWriteError, OnWriteWarning);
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
