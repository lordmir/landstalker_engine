#ifndef _TESTS_REFERENCE_RAM_STORY_H_
#define _TESTS_REFERENCE_RAM_STORY_H_

// What the reference model keeps of the story besides its RAM's flags (StateRam::flagRam), for a
// Lua condition's reads (RamWorld, ram_world.h): copied from the engine's new game, so an input, not
// behaviour; and the scripts' declared values, which the model undoes with a looping tick's writes.
// Free of the engine's and Lua's headers, so the model's driver (scenario/ModelDriver.h) holds it.

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace reference
{
    struct Story
    {
        uint32_t flag_count = 0;  // the engine's state's (GameStateRules)
        uint32_t item_count = 0;  // likewise
        int64_t gold = 0, health = 0, max_health = 0;
        uint16_t room = 0;        // g_CurrentRoom
        uint16_t playback = 0;    // g_ControllerPlayback ($FF12DE: buttons << 8 | timer)
        // g_Inventory's bytes ($FF1040, ram.inc:484): two items a byte, an even id in the low nibble,
        // each its count + 1 (0 never carried)
        std::vector<uint8_t> inventory;
        // g_ChestOpenFlags' bytes ($FF1080, ram.inc:485): a bit per chest index (CheckIfChestOpened,
        // openchest.asm:24-32). Only the action button (:31, which the model doesn't run) opens a
        // chest, so the new game's are the model's for the whole scenario.
        std::vector<uint8_t> chests;
        std::map<std::string, int64_t, std::less<>> values[3]; // by world::Lifetime
        bool operator==(const Story&) const = default;
    };
}

#endif // _TESTS_REFERENCE_RAM_STORY_H_
