#ifndef _ROM_VALIDATION_H_
#define _ROM_VALIDATION_H_

#include <filesystem>
#include <stdexcept>
#include <string>

// Thrown by ValidateLandstalkerRom, with a message for the user
class RomValidationError : public std::runtime_error
{
public:
    enum class Reason
    {
        UNREADABLE,      // The file can't be opened
        TOO_SMALL,       // Smaller than a ROM
        EXPANDED,        // Larger than a standard ROM: an expanded build of the disassembly
        UNKNOWN_RELEASE, // Not Landstalker, or a release liblandstalker doesn't know
    };

    RomValidationError(Reason reason, const std::string& message)
        : std::runtime_error(message), reason(reason)
    {
    }

    const Reason reason;
};

// Checks that a file is a ROM liblandstalker can read, before handing it to liblandstalker.
// liblandstalker reads a ROM from fixed addresses for each release, so it accepts any file of at
// least the right size and can crash on one laid out differently: a different game, or an expanded
// build of the disassembly (which keeps its release's build date, but moves the data). Throws
// RomValidationError if the file isn't a standard ROM of a release liblandstalker knows.
void ValidateLandstalkerRom(const std::filesystem::path& path);

#endif // _ROM_VALIDATION_H_
