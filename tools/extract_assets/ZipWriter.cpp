#include "ZipWriter.h"

#include <miniz.h>

#include <ctime>
#include <stdexcept>
#include <system_error>

struct ZipWriter::Archive
{
    mz_zip_archive zip{};
};

namespace
{
    // Fixed entry timestamp (2000-01-01 00:00 local time), for reproducible archives
    std::time_t FixedTimestamp()
    {
        std::tm tm{};
        tm.tm_year = 100;
        tm.tm_mday = 1;
        tm.tm_isdst = -1;
        return std::mktime(&tm);
    }

    std::string ZipError(mz_zip_archive& zip)
    {
        return mz_zip_get_error_string(mz_zip_get_last_error(&zip));
    }
}

ZipWriter::ZipWriter(const std::filesystem::path& path)
    : archive(std::make_unique<Archive>()),
      path(path),
      temp_path(std::filesystem::path(path).concat(".partial"))
{
    if (!mz_zip_writer_init_file(&archive->zip, temp_path.string().c_str(), 0))
    {
        throw std::runtime_error("Unable to create " + temp_path.string() + ": " + ZipError(archive->zip));
    }
}

ZipWriter::~ZipWriter()
{
    if (!finished)
    {
        mz_zip_writer_end(&archive->zip);
        std::error_code ec;
        std::filesystem::remove(temp_path, ec);
    }
}

void ZipWriter::Add(const std::string& name, const std::vector<uint8_t>& data)
{
    if (!names.insert(name).second)
    {
        throw std::runtime_error("Duplicate archive entry " + name);
    }
    std::time_t timestamp = FixedTimestamp();
    if (!mz_zip_writer_add_mem_ex_v2(&archive->zip, name.c_str(), data.data(), data.size(), nullptr, 0,
        MZ_DEFAULT_COMPRESSION, 0, 0, &timestamp, nullptr, 0, nullptr, 0))
    {
        throw std::runtime_error("Unable to add " + name + " to the archive: " + ZipError(archive->zip));
    }
}

void ZipWriter::Add(const std::string& name, const std::string& text)
{
    Add(name, std::vector<uint8_t>(text.begin(), text.end()));
}

void ZipWriter::Finish()
{
    if (!mz_zip_writer_finalize_archive(&archive->zip))
    {
        throw std::runtime_error("Unable to write the archive: " + ZipError(archive->zip));
    }
    if (!mz_zip_writer_end(&archive->zip))
    {
        throw std::runtime_error("Unable to write the archive: " + ZipError(archive->zip));
    }
    finished = true;
    std::filesystem::rename(temp_path, path);
}
