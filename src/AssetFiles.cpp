#include "AssetFiles.h"
#include "PngReader.h"

#include <landstalker/text/Charset.h>

#include <miniz.h>
#include <yaml-cpp/yaml.h>

#include <atomic>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <system_error>

namespace
{
    std::optional<std::vector<uint8_t>> ReadWholeFile(const std::filesystem::path& path)
    {
        std::ifstream file(path, std::ios::binary);
        if (!file)
        {
            return std::nullopt;
        }
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        if (file.bad())
        {
            return std::nullopt;
        }
        return bytes;
    }

    std::string PathString(const std::filesystem::path& path)
    {
        const auto utf8 = path.u8string();
        return std::string(utf8.begin(), utf8.end());
    }

    YAML::Node ParseYaml(const AssetFiles& files, const std::string& path)
    {
        try
        {
            return YAML::Load(files.ReadText(path));
        }
        catch (const YAML::Exception& e)
        {
            throw std::runtime_error(path + " in " + files.GetName() + " is not valid YAML: " + e.what());
        }
    }
}

std::vector<uint8_t> AssetFiles::ReadRequired(const std::string& path) const
{
    auto data = Read(path);
    if (!data)
    {
        throw std::runtime_error("There is no " + path + " in " + GetName());
    }
    return std::move(*data);
}

std::string AssetFiles::ReadText(const std::string& path) const
{
    const auto data = ReadRequired(path);
    return std::string(data.begin(), data.end());
}

FolderFiles::FolderFiles(std::filesystem::path folder)
    : folder(std::move(folder))
{
}

std::optional<std::vector<uint8_t>> FolderFiles::Read(const std::string& path) const
{
    const auto full = folder / std::filesystem::path(std::u8string(path.begin(), path.end()));
    std::error_code ec;
    if (!std::filesystem::is_regular_file(full, ec))
    {
        return std::nullopt;
    }
    return ReadWholeFile(full);
}

std::string FolderFiles::GetName() const
{
    return PathString(folder);
}

struct ZipFiles::Impl
{
    std::vector<uint8_t> data;
    mz_zip_archive zip{};
    bool open = false;
};

ZipFiles::ZipFiles(const std::filesystem::path& zip_path)
    : impl(std::make_unique<Impl>())
    , name("the archive") // Not its path: the browser's is a temporary file, meaningless to the user
{
    // Read it all first: miniz would open the file by a narrow name, which can't name every path on Windows
    auto data = ReadWholeFile(zip_path);
    if (!data)
    {
        throw std::runtime_error("Unable to read " + PathString(zip_path));
    }
    impl->data = std::move(*data);
    if (!mz_zip_reader_init_mem(&impl->zip, impl->data.data(), impl->data.size(), 0))
    {
        throw std::runtime_error(std::string("This is not a valid ZIP file (") +
            mz_zip_get_error_string(mz_zip_get_last_error(&impl->zip)) + ")");
    }
    impl->open = true;
}

ZipFiles::~ZipFiles()
{
    if (impl && impl->open)
    {
        mz_zip_reader_end(&impl->zip);
    }
}

std::optional<std::vector<uint8_t>> ZipFiles::Read(const std::string& path) const
{
    const int index = mz_zip_reader_locate_file(&impl->zip, path.c_str(), nullptr, 0);
    if (index < 0)
    {
        return std::nullopt;
    }
    mz_zip_archive_file_stat stat;
    if (!mz_zip_reader_file_stat(&impl->zip, static_cast<mz_uint>(index), &stat) || stat.m_is_directory)
    {
        return std::nullopt;
    }
    // Assets are small: refuse anything claiming to be huge rather than allocate it
    constexpr mz_uint64 MAX_FILE_SIZE = 64 * 1024 * 1024;
    if (stat.m_uncomp_size > MAX_FILE_SIZE)
    {
        throw std::runtime_error(path + " in " + name + " is too large");
    }
    std::vector<uint8_t> out(static_cast<std::size_t>(stat.m_uncomp_size));
    if (!mz_zip_reader_extract_to_mem(&impl->zip, static_cast<mz_uint>(index), out.data(), out.size(), 0))
    {
        throw std::runtime_error("Unable to read " + path + " from " + name + ": " +
            mz_zip_get_error_string(mz_zip_get_last_error(&impl->zip)));
    }
    return out;
}

std::string ZipFiles::GetName() const
{
    return name;
}

bool ZipFiles::IsZipFile(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    char magic[4] = {};
    return file.read(magic, sizeof(magic)) && magic[0] == 'P' && magic[1] == 'K' && magic[2] == 3 && magic[3] == 4;
}

TileImages ReadTileImages(const AssetFiles& files, const std::string& base)
{
    const std::string yaml_path = base + ".yaml";
    const std::string png_path = base + ".png";
    const YAML::Node info = ParseYaml(files, yaml_path);
    TileImages out;
    int tiles = 0;
    int tiles_per_row = 0;
    try
    {
        out.width = info["tile_width"].as<int>();
        out.height = info["tile_height"].as<int>();
        out.bpp = info["bpp"].as<int>();
        tiles = info["tiles"].as<int>();
        tiles_per_row = info["tiles_per_row"].as<int>();
    }
    catch (const YAML::Exception&)
    {
        throw std::runtime_error(yaml_path + " in " + files.GetName() + " needs tile_width, tile_height, bpp, tiles and tiles_per_row");
    }
    if (out.width <= 0 || out.height <= 0 || out.width > 256 || out.height > 256 || tiles < 0 || tiles > 65536 ||
        tiles_per_row <= 0 || (out.bpp != 1 && out.bpp != 2 && out.bpp != 4 && out.bpp != 8))
    {
        throw std::runtime_error(yaml_path + " in " + files.GetName() + " has an unsupported tile layout");
    }

    const IndexedPng image = DecodeIndexedPng(files.ReadRequired(png_path), png_path + " in " + files.GetName());
    const std::size_t columns = static_cast<std::size_t>(tiles_per_row);
    const std::size_t rows = (static_cast<std::size_t>(tiles) + columns - 1) / columns;
    if (image.width % out.width != 0 || image.height % out.height != 0)
    {
        throw std::runtime_error(png_path + " in " + files.GetName() + " is not a whole number of " +
            std::to_string(out.width) + "x" + std::to_string(out.height) + " tiles");
    }
    if (tiles > 0 && (image.width < columns * out.width || image.height < rows * out.height))
    {
        throw std::runtime_error(png_path + " in " + files.GetName() + " is too small for " + std::to_string(tiles) + " tiles");
    }
    const int max_value = (1 << out.bpp) - 1;
    out.tiles.resize(tiles);
    for (int t = 0; t < tiles; ++t)
    {
        const std::size_t x0 = (t % columns) * out.width;
        const std::size_t y0 = (t / columns) * out.height;
        auto& tile = out.tiles[t];
        tile.reserve(static_cast<std::size_t>(out.width) * out.height);
        for (int y = 0; y < out.height; ++y)
        {
            for (int x = 0; x < out.width; ++x)
            {
                const uint8_t value = image.pixels[(y0 + y) * image.width + x0 + x];
                if (value > max_value)
                {
                    throw std::runtime_error(png_path + " in " + files.GetName() + " uses colour " + std::to_string(value) +
                        ", more than " + std::to_string(out.bpp) + "bpp tiles can hold");
                }
                tile.push_back(value);
            }
        }
    }
    return out;
}

Landstalker::Charset::Charsets ReadCharsets(const AssetFiles& files, const std::string& path)
{
    // liblandstalker only reads charsets from a file, so give it one
    static std::atomic<unsigned int> counter{0};
    const auto data = files.ReadRequired(path);
    std::error_code ec;
    const auto temp = std::filesystem::temp_directory_path(ec) /
        ("dds520_charset_" + std::to_string(reinterpret_cast<std::uintptr_t>(&files)) + "_" + std::to_string(counter++) + ".yaml");
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
        if (!out)
        {
            throw std::runtime_error("Unable to read " + path + " from " + files.GetName() + ": can't write a temporary file");
        }
    }
    Landstalker::Charset::Charsets charsets;
    const bool ok = Landstalker::Charset::LoadCharsetsFromYaml(temp, charsets);
    std::filesystem::remove(temp, ec);
    if (!ok)
    {
        throw std::runtime_error(path + " in " + files.GetName() + " is not a valid charset file");
    }
    if (charsets.main.empty())
    {
        throw std::runtime_error(path + " in " + files.GetName() + " has no Main charset");
    }
    return charsets;
}
