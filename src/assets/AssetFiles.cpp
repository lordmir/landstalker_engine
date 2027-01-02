#include "AssetFiles.h"
#include "ImagePixels.h"

#include <landstalker/text/Charset.h>

#include <miniz.h>
#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <set>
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

std::vector<uint8_t> AssetFiles::MakeArchive() const
{
    throw std::runtime_error(GetName() + " can't be saved as an assets archive");
}

std::optional<std::size_t> AssetFiles::Size(const std::string& path) const
{
    const auto data = Read(path);
    return data ? std::optional<std::size_t>(data->size()) : std::nullopt;
}

std::optional<std::vector<std::string>> AssetFiles::List(const std::string&) const
{
    return std::nullopt;
}

bool AssetFiles::IsContained(const std::string&) const
{
    return true;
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

namespace
{
    // folder's file or folder at path (relative, '/'-separated), or nullopt if path has a root:
    // appended, an absolute path ("/etc", and on Windows "C:/x", "C:x", "//server/share",
    // "\\\\?\\x") would replace the folder rather than name something in it
    std::optional<std::filesystem::path> InFolder(const std::filesystem::path& folder, const std::string& path)
    {
        const std::filesystem::path relative(std::u8string(path.begin(), path.end()));
        if (relative.has_root_name() || relative.has_root_directory())
        {
            return std::nullopt;
        }
        return folder / relative;
    }
}

std::optional<std::vector<uint8_t>> FolderFiles::Read(const std::string& path) const
{
    const auto in = InFolder(folder, path);
    if (!in)
    {
        return std::nullopt;
    }
    const std::filesystem::path& full = *in;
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

std::optional<std::size_t> FolderFiles::Size(const std::string& path) const
{
    const auto in = InFolder(folder, path);
    if (!in)
    {
        return std::nullopt;
    }
    const std::filesystem::path& full = *in;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(full, ec))
    {
        return std::nullopt;
    }
    const auto size = std::filesystem::file_size(full, ec);
    return ec ? std::nullopt : std::optional<std::size_t>(static_cast<std::size_t>(size));
}

namespace
{
    bool WindowsSpecial(const std::string& part);
}

std::optional<std::vector<std::string>> FolderFiles::List(const std::string& path) const
{
    const auto in = path.empty() ? std::optional<std::filesystem::path>(folder) : InFolder(folder, path);
    if (!in)
    {
        return std::nullopt;
    }
    const std::filesystem::path& full = *in;
    std::error_code ec;
    if (!std::filesystem::is_directory(full, ec))
    {
        return std::nullopt;
    }
    std::vector<std::string> names;
    for (std::filesystem::directory_iterator it(full, ec), end; !ec && it != end; it.increment(ec))
    {
        const std::u8string name = it->path().filename().u8string();
        std::string text(name.begin(), name.end());
        if (it->is_symlink(ec) || text.empty() || text[0] == '.' || text.find_first_of(":\\") != std::string::npos ||
            WindowsSpecial(text))
        {
            continue; // a link may lead out of the folder; dot files are the system's; no path names
                      // the rest (IsContained)
        }
        names.push_back(it->is_directory(ec) ? text + "/" : text);
    }
    std::sort(names.begin(), names.end());
    return names;
}

namespace
{
    // A part of a path that names a device on Windows, whatever its case and extension (CON, PRN,
    // AUX, NUL, COM0-9, LPT0-9, CONIN$, CONOUT$: reading one waits on the console), spaces before
    // the extension too ("con .txt" is the console as Windows reads it), or that Windows would
    // change (a trailing '.' or space). Refused on every platform, so a mod reads the same
    // everywhere.
    bool WindowsSpecial(const std::string& part)
    {
        if (part.empty() || part.back() == '.' || part.back() == ' ')
        {
            return true;
        }
        std::string stem = part.substr(0, part.find('.'));
        while (!stem.empty() && stem.back() == ' ')
        {
            stem.pop_back();
        }
        for (char& c : stem)
        {
            c = (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c;
        }
        if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL" || stem == "CONIN$" || stem == "CONOUT$")
        {
            return true;
        }
        if (stem.size() == 4 && (stem.starts_with("COM") || stem.starts_with("LPT")) && stem[3] >= '0' && stem[3] <= '9')
        {
            return true;
        }
        // COM and LPT with a superscript digit (UTF-8 C2 B9, C2 B2, C2 B3)
        return stem.size() == 5 && (stem.starts_with("COM") || stem.starts_with("LPT")) && static_cast<unsigned char>(stem[3]) == 0xC2 &&
               (static_cast<unsigned char>(stem[4]) == 0xB9 || static_cast<unsigned char>(stem[4]) == 0xB2 ||
                static_cast<unsigned char>(stem[4]) == 0xB3);
    }
}

bool FolderFiles::IsContained(const std::string& path) const
{
    // A mod's folder may have been unpacked with its symbolic links (lua/data -> ~/.ssh): no part of
    // path may be one (even to a file inside: one simple rule), nor a Windows device's name, nor
    // have a ':' (a drive) or '\\', and the whole must stay under the folder
    std::error_code ec;
    const auto root = std::filesystem::canonical(folder, ec);
    if (ec)
    {
        return false;
    }
    if (path.empty())
    {
        return true; // the folder itself
    }
    std::filesystem::path at = folder;
    std::size_t start = 0;
    while (start <= path.size())
    {
        const std::size_t slash = path.find('/', start);
        const std::string part = path.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
        // ':' and '\\' neither: on Windows a part "C:" names a drive (appended, "C:/x" replaces the
        // folder; the loop's "C:" adds nothing to it, so the parts alone would look contained), and
        // '\\' separates parts that this loop wouldn't check one by one
        if (part.empty() || part == "." || part == ".." || part.find_first_of(":\\") != std::string::npos || WindowsSpecial(part))
        {
            return false;
        }
        at /= std::filesystem::path(std::u8string(part.begin(), part.end()));
        if (std::filesystem::is_symlink(std::filesystem::symlink_status(at, ec)))
        {
            return false;
        }
        if (slash == std::string::npos)
        {
            break;
        }
        start = slash + 1;
    }
    const auto full = std::filesystem::weakly_canonical(at, ec);
    if (ec)
    {
        return false;
    }
    const auto relative = full.lexically_relative(root);
    return !relative.empty() && *relative.begin() != "..";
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

std::vector<uint8_t> ZipFiles::MakeArchive() const
{
    return impl->data;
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

std::optional<std::size_t> ZipFiles::Size(const std::string& path) const
{
    const int index = mz_zip_reader_locate_file(&impl->zip, path.c_str(), nullptr, 0);
    mz_zip_archive_file_stat stat;
    if (index < 0 || !mz_zip_reader_file_stat(&impl->zip, static_cast<mz_uint>(index), &stat) || stat.m_is_directory)
    {
        return std::nullopt;
    }
    return static_cast<std::size_t>(stat.m_uncomp_size);
}

std::optional<std::vector<std::string>> ZipFiles::List(const std::string& folder) const
{
    const std::string prefix = folder.empty() ? std::string() : folder + "/";
    std::set<std::string> names;
    bool found = folder.empty();
    const mz_uint count = mz_zip_reader_get_num_files(&impl->zip);
    for (mz_uint i = 0; i < count; ++i)
    {
        char text[1024];
        const mz_uint length = mz_zip_reader_get_filename(&impl->zip, i, text, sizeof text);
        if (length <= 1)
        {
            continue;
        }
        const std::string path(text, length - 1);
        if (path.compare(0, prefix.size(), prefix) != 0 || path.size() == prefix.size())
        {
            continue;
        }
        found = true;
        const std::string rest = path.substr(prefix.size());
        const std::size_t slash = rest.find('/');
        names.insert(slash == std::string::npos ? rest : rest.substr(0, slash + 1));
    }
    if (!found)
    {
        return std::nullopt;
    }
    return std::vector<std::string>(names.begin(), names.end());
}

bool ZipFiles::IsZipFile(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    char magic[4] = {};
    return file.read(magic, sizeof(magic)) && magic[0] == 'P' && magic[1] == 'K' && magic[2] == 3 && magic[3] == 4;
}

bool IsAssetName(const std::string& name)
{
    if (name.empty() || name.front() == '.')
    {
        return false;
    }
    for (const char c : name)
    {
        const bool alnum = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        if (!alnum && c != '_' && c != '-' && c != '.')
        {
            return false;
        }
    }
    return true;
}

TileImages ReadTileImages(const AssetFiles& files, const std::string& base, AllowedColours allowed)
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

    std::optional<std::string> colours;
    if (const YAML::Node key = info["colours"])
    {
        colours = key.IsScalar() ? key.Scalar() : std::string("(a list or map)");
    }
    const ImagePixels image(files, png_path, colours, yaml_path + " in " + files.GetName(), allowed);
    out.colours = image.GetColours();
    const std::size_t columns = static_cast<std::size_t>(tiles_per_row);
    const std::size_t rows = (static_cast<std::size_t>(tiles) + columns - 1) / columns;
    if (image.GetWidth() % out.width != 0 || image.GetHeight() % out.height != 0)
    {
        throw std::runtime_error(png_path + " in " + files.GetName() + " is not a whole number of " +
            std::to_string(out.width) + "x" + std::to_string(out.height) + " tiles");
    }
    if (tiles > 0 && (image.GetWidth() < columns * out.width || image.GetHeight() < rows * out.height))
    {
        throw std::runtime_error(png_path + " in " + files.GetName() + " is too small for " + std::to_string(tiles) + " tiles");
    }
    // The code's colours: all the depth holds, of the line's 16 (a reader of nothing else takes what the
    // depth holds, as it always has)
    const int depth_values = 1 << out.bpp;
    const int code_values = allowed == AllowedColours::SLOTS ? depth_values : std::min(depth_values, 16);
    const std::string rule = ", more than " + std::to_string(out.bpp) + "bpp tiles can hold";
    out.tiles.reserve(static_cast<std::size_t>(tiles));
    for (std::size_t t = 0; t < static_cast<std::size_t>(tiles); ++t)
    {
        ImagePixels::Cell cell = image.GetCell((t % columns) * out.width, (t / columns) * out.height, out.width, out.height, code_values,
            rule, out.own);
        out.tiles.push_back(std::move(cell.values));
        if (out.colours == ImageColours::RGB)
        {
            out.rgba.push_back(std::move(cell.rgba));
        }
    }
    return out;
}

Landstalker::Charset::Charsets ReadCharsets(const AssetFiles& files, const std::string& path)
{
    const std::string text = files.ReadText(path);
    Landstalker::Charset::Charsets charsets;
    const bool ok = Landstalker::Charset::LoadCharsetsFromYamlText(text, charsets);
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
