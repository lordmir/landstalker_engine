#include "ArchiveAssets.h"
#include "AssetFiles.h"

#include <landstalker/2d_maps/Tilemap2DRLE.h>
#include <landstalker/palettes/Palette.h>
#include <landstalker/text/Charset.h>

#include <yaml-cpp/yaml.h>

#include <stdexcept>

namespace
{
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

    std::string GetString(const YAML::Node& node, const char* key)
    {
        try
        {
            return node[key] ? node[key].as<std::string>() : std::string{};
        }
        catch (const YAML::Exception&)
        {
            return {};
        }
    }

    // A file's lines, without line endings or a UTF-8 byte order mark
    std::vector<std::string> SplitLines(const std::string& text)
    {
        std::vector<std::string> lines;
        std::size_t pos = text.rfind("\xEF\xBB\xBF", 0) == 0 ? 3 : 0;
        while (pos < text.size())
        {
            std::size_t end = text.find('\n', pos);
            if (end == std::string::npos)
            {
                end = text.size();
            }
            std::string line = text.substr(pos, end - pos);
            if (!line.empty() && line.back() == '\r')
            {
                line.pop_back();
            }
            lines.push_back(std::move(line));
            pos = end + 1;
        }
        return lines;
    }
}

ArchiveAssets::ArchiveAssets(const std::filesystem::path& zip_path)
    : ArchiveAssets(std::make_unique<ZipFiles>(zip_path))
{
}

ArchiveAssets::ArchiveAssets(std::unique_ptr<AssetFiles> archive_files)
    : files(std::move(archive_files))
{
    if (!files->Read("manifest.yaml"))
    {
        throw std::runtime_error("This ZIP file is not a Landstalker assets archive: it has no manifest.yaml");
    }
    const YAML::Node manifest = ParseYaml(*files, "manifest.yaml");
    if (!manifest.IsMap() || GetString(manifest, "format") != "landstalker-assets")
    {
        throw std::runtime_error("This ZIP file is not a Landstalker assets archive: its manifest.yaml is not for one");
    }
    int version = 0;
    try
    {
        version = manifest["version"].as<int>();
    }
    catch (const YAML::Exception&)
    {
        throw std::runtime_error("The archive's manifest.yaml has no format version");
    }
    if (version < 1 || version > FORMAT_VERSION)
    {
        throw std::runtime_error("This is a version " + std::to_string(version) +
            " assets archive: this engine reads up to version " + std::to_string(FORMAT_VERSION));
    }

    const std::string language = GetString(manifest, "language");
    const YAML::Node source = manifest["source"];
    const std::string region = source && source.IsMap() ? GetString(source, "region") : std::string{};
    const std::string source_type = source && source.IsMap() ? GetString(source, "type") : std::string{};
    const std::string build_date = source && source.IsMap() ? GetString(source, "build_date") : std::string{};
    // The demo's string ids are the US release's, which the UK release shares
    english = language == "en" && (region == "USA" || region == "UK");
    description = "Assets archive (" + (region.empty() ? std::string("unknown") : region) + " release";
    if (source_type == "rom" && !build_date.empty())
    {
        description += ", from the ROM built " + build_date;
    }
    else if (source_type == "disassembly")
    {
        description += ", from the disassembly";
    }
    description += ")";

    encoding = std::make_unique<TextEncoding>(ReadCharsets(*files, "strings/charset.yaml"), GetSpaceAdvance(language == "jp"));
    strings.main = ReadStrings("strings/main.txt");
    strings.character_names = ReadStrings("strings/character_names.txt");
    strings.special_names = ReadStrings("strings/special_character_names.txt");
    const auto default_name = ReadStrings("strings/default_name.txt");
    if (!default_name.empty())
    {
        strings.default_name = default_name.front();
    }
    strings.item_names = ReadStrings("strings/item_names.txt");
    strings.menu = ReadStrings("strings/menu.txt");
    strings.talk_sfx = ReadTalkSfx();
}

ArchiveAssets::~ArchiveAssets() = default;

std::vector<GameText> ArchiveAssets::ReadStrings(const std::string& path) const
{
    // One string per line, in liblandstalker's text form for the archive's charset
    std::vector<GameText> out;
    for (const auto& line : SplitLines(files->ReadText(path)))
    {
        out.push_back(encoding->Decode(Utf8ToUtf32(line)));
    }
    return out;
}

std::vector<uint8_t> ArchiveAssets::ReadTalkSfx() const
{
    // SpecialCharTalkSfx: special character index -> sound effect (StringData::ExportSpecialCharTalkSfxYaml)
    const std::string path = "strings/talk_sfx.yaml";
    std::vector<uint8_t> out(strings.special_names.size(), 0);
    const YAML::Node table = ParseYaml(*files, path)["SpecialCharTalkSfx"];
    if (!table || !table.IsMap())
    {
        throw std::runtime_error(path + " in " + files->GetName() + " has no SpecialCharTalkSfx table");
    }
    for (const auto& entry : table)
    {
        try
        {
            const int index = entry.first.as<int>();
            const int sfx = entry.second.as<int>();
            if (index >= 0 && static_cast<std::size_t>(index) < out.size() && sfx >= 0 && sfx <= 0xFF)
            {
                out[index] = static_cast<uint8_t>(sfx);
            }
        }
        catch (const YAML::Exception&)
        {
            throw std::runtime_error(path + " in " + files->GetName() + " has an entry that isn't a number");
        }
    }
    return out;
}

std::string ArchiveAssets::GetDescription() const
{
    return description;
}

bool ArchiveAssets::IsEnglish() const
{
    return english;
}

TileImages ArchiveAssets::GetTileImages(const std::string& name) const
{
    for (const char* folder : {"graphics/fonts/", "graphics/tilesets/"})
    {
        const std::string base = folder + name;
        if (files->Read(base + ".yaml"))
        {
            return ReadTileImages(*files, base);
        }
    }
    throw std::runtime_error("There is no " + name + " in " + files->GetName() + " (graphics/fonts/ or graphics/tilesets/" + name + ".png)");
}

std::vector<uint16_t> ArchiveAssets::GetPalette(const std::string& name) const
{
    // The colours of the palette's slots, as "#RRGGBB", in the Mega Drive's colour steps
    const std::string path = "graphics/palettes/" + name + ".yaml";
    const YAML::Node colours = ParseYaml(*files, path)["colours"];
    if (!colours || !colours.IsSequence())
    {
        throw std::runtime_error(path + " in " + files->GetName() + " has no colours");
    }
    std::vector<uint16_t> out;
    for (const auto& node : colours)
    {
        const std::string text = node.IsScalar() ? node.Scalar() : std::string{};
        if (text.size() != 7 || text[0] != '#' || text.find_first_not_of("0123456789abcdefABCDEF", 1) != std::string::npos)
        {
            throw std::runtime_error(path + " in " + files->GetName() + " has a colour that isn't \"#RRGGBB\": \"" + text + "\"");
        }
        Landstalker::Palette::Colour colour;
        colour.FromRGB(static_cast<uint32_t>(std::stoul(text.substr(1), nullptr, 16)));
        out.push_back(colour.GetGenesis());
    }
    return out;
}

TilemapData ArchiveAssets::GetTextboxTilemap(const std::string& name) const
{
    const std::string path = "graphics/tilemaps/" + name + ".csv";
    const std::string csv = files->ReadText(path);
    try
    {
        return ToTilemapData(Landstalker::Tilemap2D::FromCsv(csv));
    }
    catch (const std::exception& e)
    {
        throw std::runtime_error(path + " in " + files->GetName() + " is not a valid tilemap: " + e.what());
    }
}
