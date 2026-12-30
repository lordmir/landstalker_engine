#include "AssetExporter.h"
#include "RomValidation.h"

#include <landstalker/main/GameData.h>
#include <landstalker/main/Rom.h>
#include <landstalker/misc/Labels.h>
#include <algorithm>
#include <cctype>

namespace
{
Landstalker::AssetExport LoadProject(const std::filesystem::path& input_path, bool partial)
{
    using namespace Landstalker;
    // liblandstalker's built-in labels, which start out empty, give the room YAML its display_name
    // and the names in its comments (e.g. "Verla Mine/B1F/240 Revolving Spiked Ball Room")
    Landstalker::Labels::InitDefaults();
    // liblandstalker finds a disassembly's other files relative to the .asm file's folder, and
    // fails ("Read failed") when given a bare file name, whose folder is empty
    const std::filesystem::path input = std::filesystem::absolute(input_path);
    std::string ext = input.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (ext == ".asm")
    {
        if (!std::filesystem::exists(input))
        {
            throw std::runtime_error("Unable to open " + input.string());
        }
        return AssetExport(std::make_shared<GameData>(input), nullptr, partial);
    }
    ValidateLandstalkerRom(input);
    Rom rom(input.string());
    auto game = std::make_shared<GameData>();
    if (partial)
        game->OpenPartial(rom);
    else
        game->Open(rom);
    return AssetExport(game, &rom, partial);
}
}

AssetExporter::AssetExporter(const std::filesystem::path& input)
    : AssetExporter(input, Options{})
{
}

AssetExporter::AssetExporter(const std::filesystem::path& input, Options options)
    : Landstalker::AssetExport(LoadProject(input, options.tolerate_damage))
{
}
