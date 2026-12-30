#ifndef _ZIP_WRITER_H_
#define _ZIP_WRITER_H_

#include <cstdint>
#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <vector>

// Writes a ZIP file, or builds one in memory. A file is built under a temporary name and only moved
// into place by Finish(), so a failed run never leaves a partial archive behind. Every entry gets
// the same fixed timestamp, so the same input always gives a byte-identical archive.
class ZipWriter
{
public:
    // Writes the file at path
    explicit ZipWriter(const std::filesystem::path& path);
    // Builds the archive in memory, for FinishInMemory
    ZipWriter();
    ~ZipWriter();

    ZipWriter(const ZipWriter&) = delete;
    ZipWriter& operator=(const ZipWriter&) = delete;

    void Add(const std::string& name, const std::vector<uint8_t>& data);
    void Add(const std::string& name, const std::string& text);
    void Finish();
    // The archive, for a ZipWriter built in memory
    std::vector<uint8_t> FinishInMemory();

    std::size_t GetEntryCount() const { return names.size(); }

private:
    struct Archive;
    std::unique_ptr<Archive> archive;
    std::filesystem::path path;
    std::filesystem::path temp_path;
    std::set<std::string> names;
    bool in_memory = false;
    bool finished = false;
};

#endif // _ZIP_WRITER_H_
