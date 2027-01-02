// extract_assets: converts a Landstalker ROM, or the disassembly, into an assets archive (a ZIP
// file, see docs/assets_format.md) that the engine can load instead of a ROM.

#include "AssetExporter.h"
#include "AssetFiles.h"
#include "RomValidation.h"
#include "ScreenFiles.h"
#include "ZipWriter.h"

#include <cstring>
#include <exception>
#include <filesystem>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

namespace
{
    void PrintUsage(const char* program)
    {
        std::cerr << "Usage: " << program << " [--force] <input> <output.zip>\n"
                  << "\n"
                  << "Extracts the game's assets into an assets archive for the engine.\n"
                  << "\n"
                  << "  <input>       A Landstalker ROM, or the main .asm file of a landstalker_disasm\n"
                  << "                checkout (e.g. landstalker_us.asm)\n"
                  << "  <output.zip>  The archive to write\n"
                  << "  --force       Overwrite <output.zip> if it already exists\n";
    }
}

int main(int argc, char** argv)
{
    bool force = false;
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--force") == 0 || std::strcmp(argv[i], "-f") == 0)
        {
            force = true;
        }
        else if (std::strcmp(argv[i], "--help") == 0 || std::strcmp(argv[i], "-h") == 0)
        {
            PrintUsage(argv[0]);
            return 0;
        }
        else
        {
            args.emplace_back(argv[i]);
        }
    }
    if (args.size() != 2)
    {
        PrintUsage(argv[0]);
        return 2;
    }
    const std::filesystem::path input = args[0];
    const std::filesystem::path output = args[1];

    try
    {
        if (std::filesystem::exists(output) && !force)
        {
            std::cerr << "Error: " << output.string() << " already exists (use --force to overwrite it)\n";
            return 1;
        }
        std::cout << "Loading " << input.string() << "...\n";
        const AssetExporter exporter(input);
        std::cout << "Extracting assets from " << exporter.GetDescription() << "\n";

        ZipWriter zip(output);
        std::size_t bytes = 0;
        auto warnings = exporter.Export([&](const std::string& path, const std::vector<uint8_t>& data)
        {
            zip.Add(path, data);
            bytes += data.size();
        });
        zip.Finish();
        std::cout << "Wrote " << output.string() << ": " << zip.GetEntryCount() << " files, "
                  << (bytes + 1023) / 1024 << " KiB uncompressed, "
                  << (std::filesystem::file_size(output) + 1023) / 1024 << " KiB compressed\n";
        // And the screens it has that the engine won't take
        for (std::string& refused : ScreenFiles::RefusedWarnings(ZipFiles(output), exporter.GetLeftOutScreens()))
        {
            warnings.push_back(std::move(refused));
        }
        for (const std::string& warning : warnings)
        {
            std::cerr << "Warning: " << warning << "\n";
        }
    }
    catch (const RomValidationError& e)
    {
        std::cerr << "Error: " << input.string() << ": " << e.what() << "\n";
        if (e.reason == RomValidationError::Reason::EXPANDED)
        {
            // Expanded builds only come from the disassembly, which can be read instead
            std::cerr << "This looks like an expanded build of the disassembly, which can't be read. Use the "
                "disassembly's .asm file instead (e.g. landstalker_us_expanded.asm), which gives the same assets.\n";
        }
        return 1;
    }
    catch (const std::exception& e)
    {
        std::cerr << "Error: " << e.what() << "\n";
        return 1;
    }
    return 0;
}
