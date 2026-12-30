// room_transitions_test: StoryRoom and OriginalRoom (src/RoomTransitions.h), the game's
// CheckForRoomTransition and GetOriginalRoomNum (roomwarps.asm:286-338), on made-up tables and on
// the game's own (RoomTransitionLookup.h, the six releases' table): every entry whose room is the
// room so far and whose flag is set replaces it, in the table's order, the last winning; the
// original is the room of the last entry naming the variant, one step back. Needs no ROM or archive.
#include "Check.h"

#include "RoomTransitionLookup.h"
#include "RoomTransitions.h"

#include <cstdio>
#include <algorithm>
#include <vector>

namespace
{
    uint16_t Story(const RoomTransitions& table, uint16_t room, const std::vector<uint16_t>& set)
    {
        return StoryRoom(table, room, [&](uint16_t flag) { return std::find(set.begin(), set.end(), flag) != set.end(); });
    }

    const std::vector<std::vector<uint16_t>> SUBSETS_10_11 = {{}, {10}, {11}, {10, 11}};

    void TestMadeUp()
    {
        // No table: every room is its own
        CHECK_EQ(Story({}, 5, {1, 2}), 5);
        CHECK_EQ(OriginalRoom({}, 5), 5);
        // Two entries for one room: the first whose flag is set moves the room on, and the later one,
        // for the room it was, no longer matches (so the game lists 59 to 61 after 60 to 61, which
        // takes 59 to 60 to 61); several entries apply only along a chain, the last applied winning
        const RoomTransitions two{{1, 2, 10}, {1, 3, 11}};
        CHECK_EQ(Story(two, 1, {}), 1);
        CHECK_EQ(Story(two, 1, {10}), 2);
        CHECK_EQ(Story(two, 1, {11}), 3);
        CHECK_EQ(Story(two, 1, {10, 11}), 2);
        // A chain: 1 to 2 first, then 2 to 3, follows on; the other way round, the scan has passed
        // 2's entry by the time the room is 2
        const RoomTransitions chain{{1, 2, 10}, {2, 3, 11}};
        CHECK_EQ(Story(chain, 1, {10, 11}), 3);
        CHECK_EQ(Story(chain, 1, {11}), 1);
        CHECK_EQ(Story(chain, 2, {11}), 3);
        const RoomTransitions backwards{{2, 3, 11}, {1, 2, 10}};
        CHECK_EQ(Story(backwards, 1, {10, 11}), 2);
        // A variant that is also a key, and a cycle (660 and 661's shape): 1 to 2 on 10, then 2 back
        // to 1 on 11
        const RoomTransitions cycle{{1, 2, 10}, {2, 1, 11}};
        CHECK_EQ(Story(cycle, 1, {10}), 2);
        CHECK_EQ(Story(cycle, 1, {10, 11}), 1);
        CHECK_EQ(Story(cycle, 2, {11}), 1);
        CHECK_EQ(Story(cycle, 2, {10, 11}), 1);
        CHECK_EQ(OriginalRoom(cycle, 1), 2);
        CHECK_EQ(OriginalRoom(cycle, 2), 1);
        // The original: the room of the last entry naming the variant, whatever the flags, one step
        // back only (3's is 2, not 1)
        const RoomTransitions originals{{1, 3, 10}, {2, 3, 11}, {3, 4, 12}};
        CHECK_EQ(OriginalRoom(originals, 3), 2);
        CHECK_EQ(OriginalRoom(originals, 4), 3);
        CHECK_EQ(OriginalRoom(originals, 1), 1);
        // An entry no scan can apply (its room is gone by then) still decides the original (the
        // game's entry 68: 695 to 696, after 695 to 697 on the same flag)
        const RoomTransitions dead{{1, 3, 10}, {3, 2, 11}, {1, 2, 10}};
        for (const auto& flags : SUBSETS_10_11)
        {
            const RoomTransitions without{{1, 3, 10}, {3, 2, 11}};
            CHECK_EQ(Story(dead, 1, flags), Story(without, 1, flags));
        }
        CHECK_EQ(OriginalRoom(dead, 2), 1);
        CHECK_EQ(OriginalRoom({{1, 3, 10}, {3, 2, 11}}, 2), 3);
        // A room whose entry names itself: no change, but it is its own original
        CHECK_EQ(Story({{7, 7, 1}}, 7, {1}), 7);
        CHECK_EQ(OriginalRoom({{8, 7, 1}, {7, 7, 1}}, 7), 7);
    }

    // The game's table (research.md's tables, from the six ROMs)
    void TestGameTable()
    {
        const RoomTransitions& t = ROOM_TRANSITION_LOOKUP;
        CHECK_EQ(t.size(), 96u);
        // Mercator Castle's Entrance Hall: 145 the banquet, 191 back from Mir's Tower, 261 empty
        CHECK_EQ(Story(t, 55, {}), 55);
        CHECK_EQ(Story(t, 55, {145}), 56);
        CHECK_EQ(Story(t, 55, {191}), 57);
        CHECK_EQ(Story(t, 55, {145, 191}), 57);
        CHECK_EQ(Story(t, 55, {261}), 58);
        CHECK_EQ(Story(t, 55, {145, 191, 261}), 58);
        // The Main Hall's chain, 59 to 60 to 61 to 62
        CHECK_EQ(Story(t, 59, {145}), 60);
        CHECK_EQ(Story(t, 59, {145, 191}), 61);
        CHECK_EQ(Story(t, 59, {145, 191, 261}), 62);
        CHECK_EQ(OriginalRoom(t, 62), 59);
        // Gumi: 601 goes to 603 straight on 21
        CHECK_EQ(Story(t, 601, {20}), 602);
        CHECK_EQ(Story(t, 601, {21}), 603);
        CHECK_EQ(Story(t, 601, {20, 21}), 603);
        // The wholesaler's B1F: 660 to 661 on 160, and 661 back to 660 on 305
        CHECK_EQ(Story(t, 660, {160}), 661);
        CHECK_EQ(Story(t, 660, {305}), 660);
        CHECK_EQ(Story(t, 660, {160, 305}), 660);
        CHECK_EQ(Story(t, 661, {305}), 660);
        CHECK_EQ(OriginalRoom(t, 660), 661);
        CHECK_EQ(OriginalRoom(t, 661), 660);
        // The Special Shop: 695 to 697 on 340, 697 to 696 on 339; entry 68 (695 to 696 on 340) never
        // applies, but makes 696's original 695 (697 without it)
        CHECK_EQ(Story(t, 695, {340}), 697);
        CHECK_EQ(Story(t, 695, {339}), 695);
        CHECK_EQ(Story(t, 695, {339, 340}), 696);
        CHECK(t[68] == (RoomTransition{695, 696, 340}));
        CHECK_EQ(OriginalRoom(t, 696), 695);
        RoomTransitions without_68 = t;
        without_68.erase(without_68.begin() + 68);
        CHECK_EQ(OriginalRoom(without_68, 696), 697);
        for (const std::vector<uint16_t>& flags : std::vector<std::vector<uint16_t>>{{}, {339}, {340}, {339, 340}})
        {
            CHECK_EQ(Story(t, 695, flags), Story(without_68, 695, flags));
        }
        // Thieves' Hideout drained (3), the Mercator town centre (160, 261), Verla (320)
        CHECK_EQ(Story(t, 192, {3}), 193);
        CHECK_EQ(Story(t, 630, {160}), 631);
        CHECK_EQ(Story(t, 630, {261}), 632);
        CHECK_EQ(Story(t, 630, {160, 261}), 632);
        CHECK_EQ(Story(t, 713, {320}), 714);
    }
}

int main()
{
    TestMadeUp();
    TestGameTable();
    std::printf("%d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
