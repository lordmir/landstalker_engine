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
        RgbaPng rgba;
        std::vector<uint8_t> bytes;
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
        png_colorp plte = nullptr;
        int plte_count = 0;
        if (png_get_PLTE(png, info, &plte, &plte_count) == PNG_INFO_PLTE)
        {
            png_bytep alpha = nullptr;
            int alpha_count = 0;
            if (!png_get_tRNS(png, info, &alpha, &alpha_count, nullptr))
            {
                alpha = nullptr;
                alpha_count = 0;
            }
            for (int i = 0; i < plte_count; ++i)
            {
                const uint32_t a = alpha && i < alpha_count ? alpha[i] : 0xFF;
                state->image.palette.push_back(static_cast<uint32_t>(plte[i].red) << 24 | static_cast<uint32_t>(plte[i].green) << 16 |
                                               static_cast<uint32_t>(plte[i].blue) << 8 | a);
            }
        }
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

    // As ReadPng, for any colour type: decoded to 8-bit RGBA
    bool ReadRgbaPng(png_structp png, png_infop info, ReadState* state)
    {
        if (setjmp(png_jmpbuf(png)))
        {
            return false;
        }
        png_set_read_fn(png, state, OnRead);
        png_read_info(png, info);
        const png_uint_32 width = png_get_image_width(png, info);
        const png_uint_32 height = png_get_image_height(png, info);
        if (width == 0 || height == 0 || width > MAX_SIDE || height > MAX_SIDE)
        {
            png_error(png, "bad image size");
        }
        state->rgba.width = width;
        state->rgba.height = height;
        state->rgba.colour_type = png_get_color_type(png, info);
        state->rgba.bit_depth = png_get_bit_depth(png, info);
        png_set_expand(png);   // Palette to RGB, grey to 8 bits, tRNS to alpha
        png_set_strip_16(png);
        png_set_gray_to_rgb(png);
        png_set_add_alpha(png, 0xFF, PNG_FILLER_AFTER);
        if (png_set_interlace_handling(png) < 1)
        {
            png_error(png, "bad interlace");
        }
        png_read_update_info(png, info);
        if (png_get_rowbytes(png, info) != static_cast<std::size_t>(width) * 4)
        {
            png_error(png, "unexpected row size");
        }
        state->bytes.resize(static_cast<std::size_t>(width) * height * 4);
        state->rows.resize(height);
        for (png_uint_32 y = 0; y < height; ++y)
        {
            state->rows[y] = state->bytes.data() + static_cast<std::size_t>(y) * width * 4;
        }
        png_read_image(png, state->rows.data());
        png_read_end(png, nullptr);
        return true;
    }

    // Runs read on a fresh libpng reader over data, naming what in its errors
    void Decode(const std::vector<uint8_t>& data, const std::string& what, ReadState& state,
                bool (*read)(png_structp, png_infop, ReadState*))
    {
        if (data.size() < 8 || png_sig_cmp(data.data(), 0, 8) != 0)
        {
            throw std::runtime_error(what + " is not a PNG file");
        }
        state.data = data.data();
        state.size = data.size();
        png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, &state, OnError, OnWarning);
        if (!png)
        {
            throw std::runtime_error("Unable to read " + what + ": out of memory");
        }
        png_infop info = png_create_info_struct(png);
        const bool ok = info && read(png, info, &state);
        png_destroy_read_struct(&png, info ? &info : nullptr, nullptr);
        if (!ok)
        {
            throw std::runtime_error("Unable to read " + what + ": " + (state.error.empty() ? "out of memory" : state.error));
        }
    }
}

RgbaPng DecodePng(const std::vector<uint8_t>& data, const std::string& what)
{
    ReadState state;
    Decode(data, what, state, ReadRgbaPng);
    RgbaPng image = std::move(state.rgba);
    image.pixels.resize(image.width * image.height);
    for (std::size_t i = 0; i < image.pixels.size(); ++i)
    {
        const uint8_t* p = state.bytes.data() + 4 * i;
        image.pixels[i] = static_cast<uint32_t>(p[0]) << 24 | static_cast<uint32_t>(p[1]) << 16 | static_cast<uint32_t>(p[2]) << 8 | p[3];
    }
    return image;
}

IndexedPng DecodeIndexedPng(const std::vector<uint8_t>& data, const std::string& what)
{
    ReadState state;
    Decode(data, what, state, ReadPng);
    if (!state.indexed)
    {
        throw std::runtime_error(what + " is not an indexed (palette) PNG");
    }
    return std::move(state.image);
}
