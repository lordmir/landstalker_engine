#ifndef _ASSET_EXPORTER_H_
#define _ASSET_EXPORTER_H_

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <landstalker/main/RomOffsets.h>

namespace Landstalker
{
class GameData;
}

// Converts a Landstalker ROM, or a build of the disassembly, into the files of an assets archive,
// as described in docs/assets_format.md.
class AssetExporter
{
public:
    // Called once for each file of the archive, with its path in the archive and its contents
    using FileSink = std::function<void(const std::string& path, const std::vector<uint8_t>& data)>;

    // Loads a ROM image or, given a .asm file, the disassembly it is the main file of.
    // Throws std::runtime_error if it can't be loaded, or isn't a Landstalker release it knows.
    explicit AssetExporter(const std::filesystem::path& input);
    ~AssetExporter();

    // e.g. "USA Release ROM (Build Date: 93/07/13 20:03)", or "USA disassembly (landstalker_us.asm)"
    const std::string& GetDescription() const { return description; }

    // Writes every file of the archive to `sink`. Throws std::runtime_error on data that the
    // archive format can't represent.
    void Export(const FileSink& sink) const;

    // Version of the archive format written (manifest.yaml's `version`)
    static constexpr int FORMAT_VERSION = 1;

private:
    void ExportManifest(const FileSink& sink) const;
    void ExportStrings(const FileSink& sink) const;
    void ExportGraphics(const FileSink& sink) const;
    void ExportRoomGraphics(const FileSink& sink) const;
    void ExportSprites(const FileSink& sink) const;
    void ExportPlayerPalettes(const FileSink& sink) const;
    void ExportRooms(const FileSink& sink) const;
    void ExportSound(const FileSink& sink) const;

    std::shared_ptr<Landstalker::GameData> game_data;
    bool from_rom = false;
    std::optional<std::string> build_date; // ROMs only
    Landstalker::RomOffsets::Region region = Landstalker::RomOffsets::Region::US;
    bool has_region_check = true; // Whether the game has the region-lockout screen (and its system strings)
    std::string description;
};

#endif // _ASSET_EXPORTER_H_
