#ifndef _ASSET_EXPORTER_H_
#define _ASSET_EXPORTER_H_

#include <filesystem>
#include <landstalker/main/AssetExport.h>

// File-based entry point for the engine and extract_assets. The editor
// constructs the same archive directly from its open GameData.
class AssetExporter : public Landstalker::AssetExport
{
public:
    struct Options
    {
        // Load what can be loaded of a damaged ROM (e.g. a hack whose room table points outside
        // it): the files made from a part that couldn't be loaded throw when produced, instead of
        // the constructor throwing. The text and its fonts must still load.
        bool tolerate_damage = false;
    };

    // Loads a ROM image or, given a .asm file, the disassembly it is the main file of. Throws
    // RomValidationError for a file that isn't a Landstalker release it knows, or
    // std::runtime_error if it can't be loaded.
    explicit AssetExporter(const std::filesystem::path& input);
    AssetExporter(const std::filesystem::path& input, Options options);
};

#endif // _ASSET_EXPORTER_H_
