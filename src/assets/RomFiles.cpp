#include "RomFiles.h"
#include "AssetExporter.h"
#include "ZipWriter.h"

#include <stdexcept>

RomFiles::RomFiles(const std::filesystem::path& path)
    : exporter(std::make_unique<AssetExporter>(path, AssetExporter::Options{ .tolerate_damage = true })),
      name(path.filename().string())
{
}

RomFiles::~RomFiles() = default;

std::optional<std::vector<uint8_t>> RomFiles::Read(const std::string& path) const
{
    std::lock_guard<std::mutex> guard(lock);
    if (const auto it = made.find(path); it != made.end())
    {
        return it->second;
    }
    // A file is made with the others that come from the same data (e.g. all of a map's CSV files),
    // so keep them all: they are likely to be read next
    std::map<std::string, std::vector<uint8_t>> produced;
    try
    {
        if (!exporter->Produce(path, [&produced](const std::string& file, const std::vector<uint8_t>& data)
            {
                produced[file] = data;
            }))
        {
            return std::nullopt;
        }
    }
    catch (const std::exception& e)
    {
        throw std::runtime_error(path + " can't be made from " + name + ": " + e.what());
    }
    made.merge(produced);
    if (const auto it = made.find(path); it != made.end())
    {
        return it->second;
    }
    return std::nullopt;
}

std::vector<uint8_t> RomFiles::MakeArchive() const
{
    std::lock_guard<std::mutex> guard(lock);
    ZipWriter zip;
    // What it leaves out is in its manifest, and in this source's: AssetSource::GetArchiveWarning
    static_cast<void>(exporter->Export([&zip](const std::string& file, const std::vector<uint8_t>& data) { zip.Add(file, data); }));
    return zip.FinishInMemory();
}

std::string RomFiles::GetName() const
{
    return name;
}

const std::string& RomFiles::GetDescription() const
{
    return exporter->GetDescription();
}
