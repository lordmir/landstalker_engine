// The wall signs' census (button actions step 3): every room's heightmap cells whose floor type
// (the word's low byte & $3F, as CheckTalk reads Player_GroundType) is one of player_actions.yaml's
// sign banks, the dialogue slot each reads (PlayerActions::SignSlot, at the facing its bank wants),
// and whether the room the talk looks up (the room it stands in for: GetOriginalRoomNum, so a
// variant reads its original's characters) has a character for that slot (GetSpeakerCharacter;
// past the room's characters the sign says nothing).
//
// Usage: sign_census_test --expect PAIRS,RESOLVED ARCHIVE...
// counts the distinct (room, slot) pairs and those with a character, in every archive given, and
// checks them against PAIRS and RESOLVED (the US release's: 65 and 57, the same in all six). The
// silent pairs and the variants read through their originals are listed. The archives are the
// user's, given as arguments: not run by ctest.

#include "AssetSource.h"
#include "PlayerActions.h"
#include "RoomTransitions.h"

#include <cstdint>
#include <cstdio>
#include <exception>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace
{
struct Census
{
    int pairs = 0;
    int resolved = 0;
    std::vector<std::string> silent;
    std::vector<std::string> variants;
};

Census Count(const AssetSource& assets)
{
    const ActionRules::Signs& signs = assets.GetActionRules().signs;
    Census census;
    for (std::size_t index = 0; index < assets.GetRoomCount(); ++index)
    {
        const uint16_t room = static_cast<uint16_t>(index);
        const RoomGraphics graphics = assets.GetRoom(room);
        std::set<uint8_t> slots;
        for (const uint16_t word : graphics.map.heightmap)
        {
            const uint8_t floor = static_cast<uint8_t>(word & 0x3F);
            // The facing each bank reads at this type: below the split NE (0), from it on signs.facing
            for (const uint8_t facing : {uint8_t{0}, signs.facing})
            {
                if (const auto slot = PlayerActions::SignSlot(signs, floor, facing))
                {
                    slots.insert(*slot);
                }
            }
        }
        if (slots.empty())
        {
            continue;
        }
        const uint16_t original = OriginalRoom(assets.GetRoomTransitions(), room);
        const auto characters = assets.GetRoomCharacters(original);
        for (const uint8_t slot : slots)
        {
            ++census.pairs;
            const std::string name = "Room" + std::to_string(room) + " slot " + std::to_string(slot);
            if (original != room)
            {
                census.variants.push_back(name + " (through Room" + std::to_string(original) + ")");
            }
            if (characters && slot < characters->size())
            {
                ++census.resolved;
            }
            else
            {
                census.silent.push_back(name);
            }
        }
    }
    return census;
}

std::string Join(const std::vector<std::string>& names)
{
    std::string joined;
    for (const std::string& name : names)
    {
        joined += (joined.empty() ? "" : ", ") + name;
    }
    return joined.empty() ? "none" : joined;
}
} // namespace

int main(int argc, char** argv)
{
    int want_pairs = -1;
    int want_resolved = -1;
    std::vector<std::string> archives;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--expect" && i + 1 < argc && std::sscanf(argv[i + 1], "%d,%d", &want_pairs, &want_resolved) == 2)
        {
            ++i;
        }
        else
        {
            archives.push_back(arg);
        }
    }
    if (archives.empty() || want_pairs < 0)
    {
        std::fprintf(stderr, "usage: %s --expect PAIRS,RESOLVED ARCHIVE...\n", argv[0]);
        return 2;
    }
    int failed = 0;
    for (const std::string& path : archives)
    {
        try
        {
            const auto assets = OpenAssetSource(path);
            if (!assets->GetActionRulesError().empty() || !assets->GetRoomsError().empty())
            {
                std::printf("FAIL %s: %s%s\n", path.c_str(), assets->GetActionRulesError().c_str(), assets->GetRoomsError().c_str());
                ++failed;
                continue;
            }
            const Census census = Count(*assets);
            std::printf("%s: %d sign (room, slot) pairs, %d with a character\n  silent: %s\n  variants: %s\n", path.c_str(),
                        census.pairs, census.resolved, Join(census.silent).c_str(), Join(census.variants).c_str());
            if (census.pairs != want_pairs || census.resolved != want_resolved)
            {
                std::printf("FAIL %s: %d pairs and %d with a character, expected %d and %d\n", path.c_str(), census.pairs,
                            census.resolved, want_pairs, want_resolved);
                ++failed;
            }
        }
        catch (const std::exception& e)
        {
            std::printf("FAIL %s: %s\n", path.c_str(), e.what());
            ++failed;
        }
    }
    std::printf("sign_census_test: %zu archives, %d failed\n", archives.size(), failed);
    return failed == 0 ? 0 : 1;
}
