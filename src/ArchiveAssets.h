#ifndef _ARCHIVE_ASSETS_H_
#define _ARCHIVE_ASSETS_H_

#include "AssetSource.h"

class AssetFiles;

// Assets read from an assets archive: the ZIP file extract_assets makes from a ROM or the
// disassembly (docs/assets_format.md), which can be edited and loaded in its place
class ArchiveAssets : public AssetSource
{
public:
    // The newest archive format version this reads
    static constexpr int FORMAT_VERSION = 1;

    // Throws if the file isn't an assets archive this can read, or lacks a file the engine needs
    explicit ArchiveAssets(const std::filesystem::path& zip_path);
    // The same, from files already open (e.g. a folder laid out like an archive)
    explicit ArchiveAssets(std::unique_ptr<AssetFiles> files);
    ~ArchiveAssets() override;

    std::string GetDescription() const override;
    bool IsEnglish() const override;
    TileImages GetTileImages(const std::string& name) const override;
    std::vector<uint16_t> GetPalette(const std::string& name) const override;
    TilemapData GetTextboxTilemap(const std::string& name) const override;

private:
    std::vector<GameText> ReadStrings(const std::string& path) const;
    std::vector<uint8_t> ReadTalkSfx() const;

    std::unique_ptr<AssetFiles> files;
    std::string description;
    bool english = false;
};

#endif // _ARCHIVE_ASSETS_H_
