#ifndef _ROM_FILES_H_
#define _ROM_FILES_H_

#include "AssetFiles.h"

#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

class AssetExporter;

// The files of the assets archive extract_assets would make from a ROM (or the disassembly), made
// from it as they are first read: so a ROM loads as an archive does, through the same code.
// A part of a damaged ROM that can't be read throws when a file made from it is read.
class RomFiles : public AssetFiles
{
public:
    // Throws RomValidationError if the file isn't a Landstalker release this knows, or
    // std::runtime_error if it can't be read
    explicit RomFiles(const std::filesystem::path& path);
    ~RomFiles() override;

    std::optional<std::vector<uint8_t>> Read(const std::string& path) const override;
    std::string GetName() const override;
    // Every file, as extract_assets writes them (Export: its checks too), in a ZIP file
    std::vector<uint8_t> MakeArchive() const override;

    // e.g. "USA Release ROM (Build Date: 93/07/13 20:03)"
    const std::string& GetDescription() const;

private:
    std::unique_ptr<AssetExporter> exporter;
    std::string name;
    mutable std::mutex lock;
    mutable std::map<std::string, std::vector<uint8_t>> made; // Path -> contents, for every file made so far
};

#endif // _ROM_FILES_H_
