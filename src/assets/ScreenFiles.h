#ifndef _SCREEN_FILES_H_
#define _SCREEN_FILES_H_

// The static screens' files (docs/assets_format.md: screens/, graphics/pictures/ and the palettes they
// name), read into their rules, pictures and colours (screens/ScreenRules.h)

#include "ArchiveRules.h"
#include "AssetFiles.h"
#include "SineTable.h"
#include "screens/Screen.h"
#include "screens/ScreenRules.h"

#include <optional>
#include <string>
#include <vector>

namespace ScreenFiles
{

constexpr const char* SINE_TABLE = "graphics/effects/SineTable.yaml";

// These throw std::runtime_error, naming the file, if it is missing or not what it must be.

SineTable ReadSineTable(const AssetFiles& files);

// graphics/pictures/<name>.yaml and .png
screens::Picture ReadPicture(const AssetFiles& files, const std::string& name);

// Everything the static screens have, each screen whose data isn't all there and right left off, with why
// (ScreenData). left_out: the screens the archive says it was made without, and why: a screen of these
// with no rules has that as its error. sine: nullopt if the table can't be read (sine_error says why): no island map. Never
// throws for what the files hold.
screens::ScreenData Read(const AssetFiles& files, const std::optional<SineTable>& sine, const std::string& sine_error,
                         const std::vector<ArchiveRules::LeftOutScreen>& left_out = {});

// What whoever makes an archive is told of the screens it has but the engine can't use (each that is off
// in data and isn't in left_out), a warning each: their code is known, but a value in it, which the
// library writes as it is, isn't one the engine takes.
std::vector<std::string> RefusedWarnings(const screens::ScreenData& data, const std::vector<ArchiveRules::LeftOutScreen>& left_out);
// The same of an archive's files, read for it
std::vector<std::string> RefusedWarnings(const AssetFiles& files, const std::vector<ArchiveRules::LeftOutScreen>& left_out);

} // namespace ScreenFiles

#endif // _SCREEN_FILES_H_
