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
