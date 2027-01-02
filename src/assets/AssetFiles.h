#ifndef _ASSET_FILES_H_
#define _ASSET_FILES_H_

#include "TileImages.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Landstalker::Charset
{
    struct Charsets;
}

// The files of an assets archive (docs/assets_format.md), or of a folder laid out the same way, such
// as the engine's own assets/: read by their path within it, e.g. "strings/main.txt"
class AssetFiles
{
public:
    virtual ~AssetFiles() = default;

    // nullopt if there is no such file
    virtual std::optional<std::vector<uint8_t>> Read(const std::string& path) const = 0;
    // Where the files come from, for error messages
    virtual std::string GetName() const = 0;

    // The files as an assets archive (a ZIP file), to save and edit. Throws std::runtime_error if
    // they can't be: by default, files that aren't an archive or a ROM.
    virtual std::vector<uint8_t> MakeArchive() const;

    // A file's size, nullopt if there is no such file (by default, by reading it)
    virtual std::optional<std::size_t> Size(const std::string& path) const;
    // The names in a folder ("" the top; no trailing '/'), sorted, a folder's ending in '/';
    // nullopt if there is no such folder, or the files can't be listed (by default: a ROM's)
    virtual std::optional<std::vector<std::string>> List(const std::string& folder) const;
    // Whether path ("" the top), read, stays within the files: a folder's has no symbolic link on
    // any part of it, no part that is a Windows device's name or has a ':' (a drive) or '\', and
    // stays under the folder. By default true (a ZIP's entries are found by name).
    virtual bool IsContained(const std::string& path) const;

    // Throw, naming the file, if it is missing
    std::vector<uint8_t> ReadRequired(const std::string& path) const;
    std::string ReadText(const std::string& path) const;
};

// A folder's files. A path with a root ("/x", and on Windows "C:/x", "C:x", "//server/share") names
// none of them: appended to the folder it would replace it. List leaves out the names no contained
// path can name (links, dot files, a Windows device's, one with ':' or '\\': IsContained).
class FolderFiles : public AssetFiles
{
public:
    explicit FolderFiles(std::filesystem::path folder);
    std::optional<std::vector<uint8_t>> Read(const std::string& path) const override;
    std::string GetName() const override;
    std::optional<std::size_t> Size(const std::string& path) const override;
    std::optional<std::vector<std::string>> List(const std::string& folder) const override;
    bool IsContained(const std::string& path) const override;

private:
    std::filesystem::path folder;
};

// A ZIP file's files (stored or deflated), read into memory when opened
class ZipFiles : public AssetFiles
{
public:
    // Throws if the file can't be read as a ZIP file
    explicit ZipFiles(const std::filesystem::path& zip_path);
    ~ZipFiles() override;
    std::optional<std::vector<uint8_t>> Read(const std::string& path) const override;
    std::string GetName() const override;
    std::optional<std::size_t> Size(const std::string& path) const override;
    std::optional<std::vector<std::string>> List(const std::string& folder) const override;
    // The ZIP file itself
    std::vector<uint8_t> MakeArchive() const override;

    // Whether a file starts like a ZIP file
    static bool IsZipFile(const std::filesystem::path& path);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
    std::string name;
};

// Whether name is a single file name (no folder, not hidden): names in the archive's YAML files become
// paths within it
bool IsAssetName(const std::string& name);

// A bitmap: <base>.png, an indexed PNG holding the tiles in a grid, and <base>.yaml, describing them
// (docs/assets_format.md, Bitmaps). Throws, naming the file, if it can't be read, or if it is true
// colour or uses colours that allowed doesn't let it.
TileImages ReadTileImages(const AssetFiles& files, const std::string& base, AllowedColours allowed = AllowedColours::SLOTS);
// A charset YAML file (liblandstalker's charset_*.yaml format)
Landstalker::Charset::Charsets ReadCharsets(const AssetFiles& files, const std::string& path);

#endif // _ASSET_FILES_H_
