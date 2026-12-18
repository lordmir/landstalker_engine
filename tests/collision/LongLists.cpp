// Lists past the game's 15 sprites. The fuzz (Fuzz.cpp) shows each routine is the game's for the
// player and up to 15 sprites. Here, the engine against itself: (1) any list, with sprites that touch
// nothing inserted anywhere after the player, gives the same results for the original sprites, so
// a sprite's place in the list (2nd or 40th) changes nothing but the order of the scans; (2) hand-
// made rooms where the 20th entity blocks, carries, supports, hits and falls exactly as the 2nd does
// in a short list; (3) every one of 40 entities falls.

#include "Check.h"
#include "CollisionTests.h"
#include "ModelBridge.h"
#include "RandomWorld.h"

#include <cstdio>
#include <string>
#include <vector>

namespace
{
    // A sprite far from everything (its own cell, 64 sixteenths apart, beyond any room's), solid and
    // without gravity: it touches nothing, so it must change nothing
    SpriteBody Bystander(int n)
    {
        SpriteBody body;
        body.centre_x = static_cast<uint16_t>(0x2000 + 64 * n);
        body.centre_y = static_cast<uint16_t>(0x2000 + 64 * n);
        body.size = 8;
        body.height = 16;
        body.box = {static_cast<uint16_t>(body.centre_x - 7), static_cast<uint16_t>(body.centre_x + 7),
                    static_cast<uint16_t>(body.centre_y - 7), static_cast<uint16_t>(body.centre_y + 7), 32, 47};
        body.fall_rate = 0x80;
        body.attack_strength = 0x0500;
        body.interact = (n % 2) ? SpriteBody::IF_HOSTILE : SpriteBody::IF_LIFTABLE;
        return body;
    }

    // The list with bystanders inserted at random after the player, and where each original went
    struct Padded
    {
        SpriteList list;
        std::vector<int> map;            // original index -> padded index
        std::vector<bool> bystander;     // by padded index
    };

    Padded Pad(fuzz::Gen& gen, const SpriteList& original, int bystanders)
    {
        Padded padded;
        std::vector<int> before(original.size(), 0); // bystanders before each original (after the player)
        for (int n = 0; n < bystanders; ++n)
        {
            if (original.size() > 1)
            {
                ++before[static_cast<std::size_t>(gen.Int(1, static_cast<int>(original.size()) - 1))];
            }
        }
        int extra_at_end = bystanders;
        for (int count : before)
        {
            extra_at_end -= count;
        }
        int n = 0;
        for (std::size_t i = 0; i < original.size(); ++i)
        {
            for (int k = 0; k < before[i]; ++k)
            {
                padded.list.push_back(Bystander(n++));
            }
            padded.map.push_back(static_cast<int>(padded.list.size()));
            padded.list.push_back(original[i]);
        }
        for (int k = 0; k < extra_at_end; ++k)
        {
            padded.list.push_back(Bystander(n++));
        }
        padded.bystander.assign(padded.list.size(), true);
        for (int index : padded.map)
        {
            padded.bystander[static_cast<std::size_t>(index)] = false;
            int& underneath = padded.list[static_cast<std::size_t>(index)].underneath;
            if (underneath >= 0)
            {
                underneath = padded.map[static_cast<std::size_t>(underneath)];
            }
        }
        return padded;
    }

    int Map(const Padded& padded, int index)
    {
        return index < 0 ? -1 : padded.map[static_cast<std::size_t>(index)];
    }

    // Where the original list and its padded copy differ, the bystanders included (which must not move)
    std::string Differ(const SpriteList& original, const PendingHit& original_hit, const Padded& padded,
                       const PendingHit& padded_hit)
    {
        for (std::size_t i = 0; i < original.size(); ++i)
        {
            const SpriteBody& a = original[i];
            const SpriteBody& b = padded.list[static_cast<std::size_t>(padded.map[i])];
            if (a.box.z != b.box.z || a.box.z_end != b.box.z_end || a.fall_rate != b.fall_rate ||
                a.jump_rate != b.jump_rate || a.floor_height != b.floor_height || a.action != b.action ||
                Map(padded, a.underneath) != b.underneath)
            {
                return "sprite " + std::to_string(i) + " (at " + std::to_string(padded.map[i]) + ")";
            }
        }
        for (std::size_t i = 0; i < padded.list.size(); ++i)
        {
            const SpriteBody& b = padded.list[i];
            if (padded.bystander[i] && (b.box.z != 32 || b.box.z_end != 47 || b.underneath != -1))
            {
                return "bystander at " + std::to_string(i);
            }
        }
        if (original_hit.pending != padded_hit.pending || original_hit.strength != padded_hit.strength ||
            Map(padded, original_hit.attacker) != padded_hit.attacker)
        {
            return "pending hit";
        }
        return {};
    }

    long padded_cases = 0;
    long longest = 0;

    // (1) One random list, padded: every routine gives the same for the original sprites
    void PaddedCase(uint64_t seed, const CollisionRules& rules)
    {
        fuzz::Gen gen(seed);
        const int count = gen.Int(1, bridge::MODEL_SLOTS);
        const bridge::World world = fuzz::RandomWorld(gen, count, rules);
        const HeightmapCells cells = world.Cells();
        const Padded start = Pad(gen, world.list, gen.Int(1, 48));
        longest = std::max<long>(longest, static_cast<long>(start.list.size()));
        ++padded_cases;
        const int self = gen.Int(0, count - 1);
        const int padded_self = start.map[static_cast<std::size_t>(self)];
        const std::string where = " (seed " + std::to_string(seed) + ")";

        // The tests
        CHECK_MSG(Map(start, CollisionDetect(world.list, self, world.list[static_cast<std::size_t>(self)].box)) ==
                      CollisionDetect(start.list, padded_self, start.list[static_cast<std::size_t>(padded_self)].box),
                  "CollisionDetect" + where);
        CHECK_MSG(Map(start, CheckForCollision(world.list, self, world.list[static_cast<std::size_t>(self)].box)) ==
                      CheckForCollision(start.list, padded_self, start.list[static_cast<std::size_t>(padded_self)].box),
                  "CheckForCollision" + where);
        CHECK_MSG(Map(start, CollisionDetectNonHostile(world.list, world.list[0].box, rules)) ==
                      CollisionDetectNonHostile(start.list, start.list[0].box, rules),
                  "CollisionDetectNonHostile" + where);
        {
            SpriteList list = world.list;
            Padded padded = start;
            PendingHit hit = world.hit, padded_hit = world.hit;
            if (hit.attacker >= 0)
            {
                padded_hit.attacker = Map(padded, hit.attacker);
            }
            const bool collided = gen.Chance(40);
            const int found = CheckPlayerStep(list, list[0].box, false, collided, rules, hit);
            const int padded_found = CheckPlayerStep(padded.list, padded.list[0].box, false, collided, rules, padded_hit);
            CHECK_MSG(Map(padded, found) == padded_found && Differ(list, hit, padded, padded_hit).empty(),
                      "CheckPlayerStep" + where);
        }
        CHECK_MSG(GetSpriteFloorUnder(world.list, self) == GetSpriteFloorUnder(start.list, padded_self),
                  "GetSpriteFloorUnder" + where);
        CHECK_MSG(GetClearanceAbove(world.list, self) == GetClearanceAbove(start.list, padded_self),
                  "GetClearanceAbove" + where);
        CHECK_MSG(Map(start, FindSpriteUnderneath(world.list, self)) == FindSpriteUnderneath(start.list, padded_self),
                  "FindSpriteUnderneath" + where);
        {
            SpriteList list = world.list;
            Padded padded = start;
            const uint16_t fallen = ApplyGravity(list, self, cells, world.min_height, rules);
            const uint16_t padded_fallen = ApplyGravity(padded.list, padded_self, cells, world.min_height, rules);
            CHECK_MSG(fallen == padded_fallen && Differ(list, {}, padded, {}).empty(), "ApplyGravity" + where);
        }

        // Frames of the sprites' steps, from links that make sense (FindSpritesUnderneath first)
        SpriteList list = world.list;
        Padded padded = start;
        for (int frame = 0; frame < 10; ++frame)
        {
            PendingHit hit, padded_hit;
            if (gen.Chance(30))
            {
                const auto rise_frame = static_cast<uint8_t>(gen.Int(0, 11));
                if (HandleJumpRise(list, 0, rise_frame, rules).rise != 0)
                {
                    list[0].action |= SpriteBody::ACT_JUMP;
                }
                if (HandleJumpRise(padded.list, 0, rise_frame, rules).rise != 0)
                {
                    padded.list[0].action |= SpriteBody::ACT_JUMP;
                }
            }
            ClearSpriteActions(list);
            ClearSpriteActions(padded.list);
            FindSpritesUnderneath(list, hit);
            FindSpritesUnderneath(padded.list, padded_hit);
            ResetSpriteActions(list, cells, world.min_height, rules);
            ResetSpriteActions(padded.list, cells, world.min_height, rules);
            ValidateSpritesUnderneath(list, hit);
            ValidateSpritesUnderneath(padded.list, padded_hit);
            const int moved = MoveWithPlatformZ(list, cells);
            const int padded_moved = MoveWithPlatformZ(padded.list, cells);
            MoveSpritesWithPlatformsZ(list);
            MoveSpritesWithPlatformsZ(padded.list);
            const std::string differ = Differ(list, hit, padded, padded_hit);
            CHECK_MSG(moved == padded_moved && differ.empty(),
                      "frame " + std::to_string(frame) + where + ": " + differ);
            list[0].action &= 0x1000;
            padded.list[0].action &= 0x1000;
        }
    }

    // (2) A room for the hand-made cases: level 1 floor everywhere near (432-447, 432-447), the
    // player standing at its middle
    struct Room
    {
        bridge::World world;
        CollisionRules rules = bridge::MakeRules(true, true);

        Room()
        {
            for (int y = 22; y <= 33; ++y)
            {
                for (int x = 22; x <= 33; ++x)
                {
                    world.grid.set(x, y, 0x01);
                }
            }
        }
        HeightmapCells Cells() const { return world.Cells(); }

        SpriteBody Player(int cx, int cy, int z) const
        {
            SpriteBody player;
            player.box.z = static_cast<uint16_t>(z);
            InitPlayerBody(player, rules);
            CalcSpriteHitbox(player, cx >> 4, cy >> 4, cx & 15, cy & 15, Cells(), rules);
            player.moved_dir_flags = 0x0F;
            return player;
        }
        SpriteBody Entity(int cx, int cy, int z, int size, int height) const
        {
            SpriteBody body;
            body.size = static_cast<uint8_t>(size);
            body.height = static_cast<uint8_t>(height);
            body.box.z = static_cast<uint16_t>(z);
            CalcSpriteHitbox(body, cx >> 4, cy >> 4, cx & 15, cy & 15, Cells(), rules);
            return body;
        }
    };

    // The player, then fillers (bystanders) up to index, then the given entity at index
    SpriteList WithEntityAt(const SpriteBody& player, const SpriteBody& entity, int index)
    {
        SpriteList list{player};
        for (int n = 1; n < index; ++n)
        {
            list.push_back(Bystander(n));
        }
        list.push_back(entity);
        return list;
    }

    // A frame of the sprites' steps (:33-:41)
    void Frame(SpriteList& list, PendingHit& hit, const HeightmapCells& cells, const CollisionRules& rules)
    {
        hit = {};
        ClearSpriteActions(list);
        FindSpritesUnderneath(list, hit);
        ResetSpriteActions(list, cells, 0, rules);
        ValidateSpritesUnderneath(list, hit);
        MoveWithPlatformZ(list, cells);
        MoveSpritesWithPlatformsZ(list);
    }

    void TwentiethEntity()
    {
        const Room room;
        const HeightmapCells cells = room.Cells();
        const SpriteBody player = room.Player(440, 440, 16); // head 46

        // A liftable crate dropped on the player's head (design A-S2): it falls to 47, and rides
        for (int index : {2, 20})
        {
            SpriteBody crate = room.Entity(440, 440, 48, 8, 16);
            crate.interact = SpriteBody::IF_LIFTABLE;
            SpriteList list = WithEntityAt(player, crate, index);
            PendingHit hit;
            const std::string at = "entity " + std::to_string(index);
            Frame(list, hit, cells, room.rules);
            CHECK_MSG(list[static_cast<std::size_t>(index)].box.z == 47, at + " falls onto the head");
            CHECK_MSG(list[static_cast<std::size_t>(index)].action == SpriteBody::ACT_FALL, at + " has FALL");
            CHECK_MSG(list[static_cast<std::size_t>(index)].underneath == -1, at + " not linked on frame 0");
            Frame(list, hit, cells, room.rules);
            CHECK_MSG(list[static_cast<std::size_t>(index)].box.z == 47, at + " stays");
            CHECK_MSG(list[static_cast<std::size_t>(index)].underneath == 0, at + " rides the player from frame 1");
            CHECK_MSG(GetClearanceAbove(list, 0) == 0, at + " leaves the player no headroom");
            // The player rises 4 (a jump): the crate goes up with them
            list[0].box.z = static_cast<uint16_t>(list[0].box.z + 4);
            list[0].box.z_end = static_cast<uint16_t>(list[0].box.z_end + 4);
            list[0].action = SpriteBody::ACT_JUMP;
            MoveSpritesWithPlatformsZ(list);
            CHECK_MSG(list[static_cast<std::size_t>(index)].box.z == 51, at + " is carried up");
        }

        // A hostile entity in the player's way north-east: it blocks the step and hits
        for (int index : {2, 20})
        {
            SpriteBody enemy = room.Entity(440, 424, 16, 8, 32);
            enemy.interact = SpriteBody::IF_HOSTILE;
            enemy.attack_strength = 0x0200;
            const SpriteList list = WithEntityAt(player, enemy, index);
            PendingHit hit;
            SpriteBox probe = list[0].box;
            probe.y_start = static_cast<uint16_t>(probe.y_start - 2); // 433 -> 431 = the enemy's y_end
            probe.y_end = static_cast<uint16_t>(probe.y_end - 2);
            const std::string at = "entity " + std::to_string(index);
            CHECK_MSG(CheckPlayerStep(list, probe, false, false, room.rules, hit) == index, at + " blocks the step");
            CHECK_MSG(hit.pending && hit.strength == 0x0200 && hit.attacker == index, at + " hits");
            SpriteBox clear = list[0].box;
            clear.y_start = static_cast<uint16_t>(clear.y_start - 1); // 432: not yet touching
            clear.y_end = static_cast<uint16_t>(clear.y_end - 1);
            PendingHit none;
            CHECK_MSG(CheckPlayerStep(list, clear, false, false, room.rules, none) == -1 && !none.pending,
                      at + " not touched a step short");
        }

        // The player standing on an entity that falls: they ride it down, as far as they can drop
        for (int index : {2, 20})
        {
            SpriteBody platform = room.Entity(440, 440, 32, 8, 16); // top 47
            platform.behaviour_param = 1;
            platform.fall_rate = 0;
            const SpriteBody rider = room.Player(440, 440, 48);
            SpriteList list = WithEntityAt(rider, platform, index);
            PendingHit hit;
            const std::string at = "entity " + std::to_string(index);
            CHECK_MSG(GetSpriteFloorUnder(list, 0) == 48, at + " is the player's floor");
            std::vector<int> zs;
            for (int frame = 0; frame < 6; ++frame)
            {
                Frame(list, hit, cells, room.rules);
                zs.push_back(list[0].box.z);
                CHECK_MSG(list[0].underneath == index, at + " carries the player");
            }
            // The platform falls 1 1 1 2 2 2 (its floor is 16): the player keeps just above it
            const std::vector<int> expected{47, 46, 45, 43, 41, 39};
            CHECK_MSG(zs == expected, at + " lets the player down as it falls");
        }

        // The player standing on a hostile entity: a hit every frame (ValidateSpritesUnderneath)
        for (int index : {2, 20})
        {
            SpriteBody spikes = room.Entity(440, 440, 16, 8, 16); // top 31
            spikes.interact = SpriteBody::IF_HOSTILE;
            spikes.attack_strength = 0x0100;
            spikes.fall_rate = 0x80;
            SpriteList list = WithEntityAt(room.Player(440, 440, 32), spikes, index);
            PendingHit hit;
            Frame(list, hit, cells, room.rules);
            const std::string at = "entity " + std::to_string(index);
            CHECK_MSG(list[0].underneath == index && hit.pending && hit.attacker == index && hit.strength == 0x0100,
                      at + " under the player hits");
        }

        // Two colliders: the first in list order wins, wherever they are
        {
            SpriteBody a = room.Entity(440, 440, 16, 8, 16), b = a;
            a.attack_strength = 1;
            b.attack_strength = 2;
            SpriteList list = WithEntityAt(player, a, 17);
            for (int n = 18; n < 25; ++n)
            {
                list.push_back(Bystander(n));
            }
            list.push_back(b);
            CHECK_EQ(CheckForCollision(list, 0, list[0].box), 17);
            CHECK_EQ(FindSpriteUnderneath(list, 0), -1);
        }
    }

    // (3) No cap: 40 entities above the floor, each falls the same
    void FortyFall()
    {
        const Room room;
        const HeightmapCells cells = room.Cells();
        SpriteList list{room.Player(360, 360, 16)};
        for (int n = 0; n < 40; ++n)
        {
            list.push_back(room.Entity(400 + (n % 8) * 8, 400 + (n / 8) * 8, 64, 2, 8));
        }
        for (int frame = 0; frame < 3; ++frame)
        {
            PendingHit hit;
            Frame(list, hit, cells, room.rules);
        }
        int fell = 0;
        for (std::size_t i = 1; i < list.size(); ++i)
        {
            fell += list[i].box.z == 61 && list[i].fall_rate == 3 ? 1 : 0; // 1 + 1 + 1, count 3
        }
        CHECK_EQ(fell, 40);
    }
}

int RunLongLists(long cases, uint64_t seed)
{
    const int failed_before = check::failed;
    TwentiethEntity();
    FortyFall();
    const auto releases = bridge::Releases();
    for (long n = 0; n < cases; ++n)
    {
        PaddedCase(seed + 0x9E3779B9ull + static_cast<uint64_t>(n),
                   releases[static_cast<std::size_t>(n % static_cast<long>(releases.size()))].rules);
    }
    std::printf("Long lists: %ld random lists padded to up to %ld bodies; %d failures\n", padded_cases, longest,
                check::failed - failed_before);
    return check::failed == failed_before ? 0 : 1;
}
