#include "RomValidation.h"

#include <landstalker/main/RomOffsets.h>

#include <fstream>
#include <system_error>

void ValidateLandstalkerRom(const std::filesystem::path& path)
{
    using Landstalker::RomOffsets;
    using Reason = RomValidationError::Reason;

    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec)
    {
        throw RomValidationError(Reason::UNREADABLE, "Unable to open ROM file \"" + path.string() + "\".");
    }
    if (size < RomOffsets::EXPECTED_SIZE)
    {
        throw RomValidationError(Reason::TOO_SMALL, "This file is too small to be a Landstalker ROM (" +
            std::to_string(size) + " bytes, expected " + std::to_string(RomOffsets::EXPECTED_SIZE) + ").");
    }
    if (size > RomOffsets::EXPECTED_SIZE)
    {
        throw RomValidationError(Reason::EXPANDED, "This ROM is larger than a standard Landstalker ROM (" +
            std::to_string(size) + " bytes, expected " + std::to_string(RomOffsets::EXPECTED_SIZE) +
            "): it looks like an expanded build, which can't be read. Use a standard ROM instead.");
    }

    // A release's build date, from the cartridge header
    std::ifstream file(path, std::ios::binary);
    std::string build_date(RomOffsets::BUILD_DATE_LENGTH, '\0');
    if (!file.seekg(RomOffsets::BUILD_DATE_BEGIN) || !file.read(build_date.data(), build_date.size()))
    {
        throw RomValidationError(Reason::UNREADABLE, "Unable to read ROM file \"" + path.string() + "\".");
    }
    if (!RomOffsets::GetRegionFromReleaseDate(build_date))
    {
        throw RomValidationError(Reason::UNKNOWN_RELEASE,
            "This is not a Landstalker ROM, or not a release this engine recognises.");
    }
}
