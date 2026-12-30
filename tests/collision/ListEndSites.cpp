// sprite_list_end_sites_test: the sprite list's run-time end (SpriteBody::list_end: UnlockDoor's
// $FFFF over a slot's X:Y word, roomspriteflags.asm:246-254) at each walk of the sprite table that
// the engine has, as a table: whether the walk stops at the end (tst/bmi on the X word, dbmi) or
// runs on (dbf over fixed slots), and where the test sits against the walk's other steps. Each row
// puts the one body the walk would act on (a collider, a support, a hostile, a liftable...) before
// the end, past it, or past it with no end, and checks the walk sees it in the first and last
// cases only (or in all three, for a walk that doesn't stop). Then the list's own helpers (ListEnd,
// PastListEnd, CloseListAfterSpawn, MoveSpriteOffscreen's reopening) and the order cases (the
// collision tests' mover skip before the end test, ResetSpriteActions' clear before it). Needs no
// ROM or archive. The walks' outcomes with ends against the game's own code are the oracles'
// (collision_tests' fuzz against the reference model, enemy_damage_oracle_test and
// action_oracle_test against each ROM, conditions_engine_test against the reference evaluator).

#include "Check.h"
#include "ModelBridge.h"

#include "ActionRules.h"
#include "PlayerActions.h"
#include "SpriteCollision.h"
#include "combat/EnemyDamage.h"

#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace
{
    const CollisionRules RULES = bridge::MakeRules(true, true);
    constexpr uint16_t ACT_REFRESH = 0x4000; // (actions.inc)

    struct Map
    {
        bridge::World world;
        Map() { world.grid.fill(0, 0, 73, 73, 1); }
        HeightmapCells Cells() const { return world.Cells(); }
    };
    const Map MAP;

    SpriteBody Body(int cx, int cy, int z, int size, int height)
    {
        SpriteBody body;
        body.size = static_cast<uint8_t>(size);
        body.height = static_cast<uint8_t>(height);
        body.box.z = static_cast<uint16_t>(z);
        CalcSpriteHitbox(body, cx >> 4, cy >> 4, cx & 15, cy & 15, MAP.Cells(), RULES);
        return body;
    }

    // The player at (440, 440) on z 32 (head 62), facing NE
    SpriteBody Player()
    {
        SpriteBody player;
        player.box.z = 32;
        InitPlayerBody(player, RULES);
        CalcSpriteHitbox(player, 440 >> 4, 440 >> 4, 440 & 15, 440 & 15, MAP.Cells(), RULES);
        return player;
    }

    // A body far from the player, which no walk acts on
    SpriteBody Far() { return Body(600, 600, 32, 8, 16); }

    // One walk: the body it acts on, and what it gives (its result, or the field it writes)
    struct Site
    {
        const char* name;
        const char* asm_ref;
        bool stops;   // the walk tests for the end
        std::function<SpriteBody()> target;
        // What the walk gives: its result, or the target's field it writes
        std::function<long(SpriteList&, std::size_t target_slot)> run;
        // For a walk that writes: that field of the target as made (what it reads when the walk
        // passes it by); none for one that returns
        std::function<long(const SpriteBody&)> field = nullptr;
    };

    const std::vector<Site>& Sites()
    {
        static const std::vector<Site> sites = {
            {"CollisionDetect", "collision.asm:21-22 tst.w X(a0); bmi _cdEnd", true, [] { return Body(440, 440, 32, 8, 16); },
             [](SpriteList& l, std::size_t) { return static_cast<long>(CollisionDetect(l, 0, l[0].box)); }},
            {"CheckForCollision", "collision.asm:69-70 tst.w (a0); bmi _cfEnd", true, [] { return Body(440, 440, 32, 8, 16); },
             [](SpriteList& l, std::size_t) { return static_cast<long>(CheckForCollision(l, 0, l[0].box)); }},
            {"CollisionDetectNonHostile", "collision.asm:119-120 tst.w (a0); bmi _cnEnd", true, [] { return Body(440, 440, 32, 8, 16); },
             [](SpriteList& l, std::size_t) { return static_cast<long>(CollisionDetectNonHostile(l, l[0].box, RULES)); }},
            // A support whose top (31) is one under the player's feet (32)
            {"GetSpriteFloorUnder", "gravity.asm:189-192 tst.b (a1); dbmi", true, [] { return Body(440, 440, 16, 8, 16); },
             [](SpriteList& l, std::size_t) { return static_cast<long>(GetSpriteFloorUnder(l, 0)); }},
            {"FindSpriteUnderneath", "gravity.asm:329-332 tst.b (a0); dbmi", true, [] { return Body(440, 440, 16, 8, 16); },
             [](SpriteList& l, std::size_t) { return static_cast<long>(FindSpriteUnderneath(l, 0)); }},
            // A body over the player's head (62)
            {"GetClearanceAbove", "gravity.asm:229-232 tst.b (a1); dbmi", true, [] { return Body(440, 440, 70, 8, 16); },
             [](SpriteList& l, std::size_t) { return static_cast<long>(GetClearanceAbove(l, 0)); }},
            // A rider on the player (a behaviour: it looks for its support), its link written
            {"FindSpritesUnderneath", "playermovement.asm:1161-1163 move.w (a5),d0; bmi _fsuDone", true,
             [] {
                 SpriteBody b = Body(440, 440, 63, 8, 16);
                 b.behaviour_param = 1;
                 b.underneath = 5;
                 return b;
             },
             [](SpriteList& l, std::size_t at) {
                 PendingHit hit;
                 FindSpritesUnderneath(l, hit);
                 return static_cast<long>(l[at].underneath);
             },
             [](const SpriteBody& b) { return static_cast<long>(b.underneath); }},
            // A link to a support it no longer touches, cleared
            {"ValidateSpritesUnderneath", "playermovement.asm:1186-1187 move.w (a5),d0; bmi _vsuDone", true,
             [] {
                 SpriteBody b = Far();
                 b.underneath = 0;
                 return b;
             },
             [](SpriteList& l, std::size_t at) {
                 PendingHit hit;
                 ValidateSpritesUnderneath(l, hit);
                 return static_cast<long>(l[at].underneath);
             },
             [](const SpriteBody& b) { return static_cast<long>(b.underneath); }},
            // Actions cleared but REFRESH and DAMAGE
            {"ResetSpriteActions", "playermovement.asm:874-876 move.b (a0),d0; bmi _rsaDone", true,
             [] {
                 SpriteBody b = Far();
                 b.action = 0x00F0;
                 b.parked = SpriteBody::Parked::X;
                 return b;
             },
             [](SpriteList& l, std::size_t at) {
                 ResetSpriteActions(l, MAP.Cells(), 0, RULES);
                 return static_cast<long>(l[at].action);
             },
             [](const SpriteBody& b) { return static_cast<long>(b.action); }},
            // ACTBH_RIDING ends clear
            {"MoveSpritesWithPlatformsZ", "spritebehaviours.asm:2343-2344 move.b (a5),d0; bmi _mspRts", true,
             [] {
                 SpriteBody b = Far();
                 b.action = SpriteBody::ACT_RIDING;
                 return b;
             },
             [](SpriteList& l, std::size_t at) {
                 MoveSpritesWithPlatformsZ(l);
                 return static_cast<long>(l[at].action);
             },
             [](const SpriteBody& b) { return static_cast<long>(b.action); }},
            {"MoveSpritesWithPlatforms", "spritebehaviours.asm:2343-2344 move.b (a5),d0; bmi _mspRts", true,
             [] {
                 SpriteBody b = Far();
                 b.action = SpriteBody::ACT_RIDING;
                 return b;
             },
             [](SpriteList& l, std::size_t at) {
                 PendingHit hit;
                 MoveSpritesWithPlatforms(l, MAP.Cells(), hit);
                 return static_cast<long>(l[at].action);
             },
             [](const SpriteBody& b) { return static_cast<long>(b.action); }},
            // HandleAttack's clear: 15 fixed slots (combat.asm:6-21), no end test
            {"ClearSpriteActions", "combat.asm:6-21 and.w over Sprite1-15's slots (no end test)", false,
             [] {
                 SpriteBody b = Far();
                 b.action = 0x00F0;
                 return b;
             },
             [](SpriteList& l, std::size_t at) {
                 ClearSpriteActions(l);
                 return static_cast<long>(l[at].action);
             },
             [](const SpriteBody& b) { return static_cast<long>(b.action); }},
            {"AnyHostileEnemies", "combat.asm:432-433 move.b (a5),d5; bmi _anyNone", true,
             [] {
                 SpriteBody b = Far();
                 b.interact = SpriteBody::IF_HOSTILE;
                 return b;
             },
             [](SpriteList& l, std::size_t) { return combat::AnyHostileEnemies(l) ? 1L : 0L; }},
            // A liftable body on the player
            {"PickUpUnder", "playeractions.asm:514-516 tst.w (a4); bmi _puScan", true,
             [] {
                 SpriteBody b = Body(440, 440, 63, 8, 16);
                 b.interact = SpriteBody::IF_LIFTABLE;
                 b.underneath = 0;
                 b.behaviour_param = 5;
                 return b;
             },
             [](SpriteList& l, std::size_t) {
                 ActionRules rules;
                 rules.carry_commands.thrown = 1;
                 rules.carry_commands.put_down = 2;
                 return static_cast<long>(PlayerActions::PickUpUnder(l, rules));
             }},
        };
        return sites;
    }

    // The player, far bodies, and the target at slot at; the end at slot 2 if ended
    SpriteList Make(const Site& site, std::size_t at, bool ended)
    {
        SpriteList list{Player(), Far(), Far(), Far(), Far()};
        if (at != 0)
        {
            list[at] = site.target();
        }
        list[2].list_end = ended;
        return list;
    }

    void Table()
    {
        std::printf("%-28s %-6s %s\n", "walk", "end", "asm");
        for (const Site& site : Sites())
        {
            std::printf("%-28s %-6s %s\n", site.name, site.stops ? "stops" : "runs", site.asm_ref);
            const std::string name = site.name;
            // What the walk gives when it passes the target by: the target's field as made, or the
            // walk's result with no target at all
            SpriteList none = Make(site, 0, true);
            const long ignored = site.field ? site.field(site.target()) : site.run(none, 3);
            // Before the end: acted on
            SpriteList before = Make(site, 1, true);
            const long before_result = site.run(before, 1);
            CHECK_MSG(before_result != ignored, name + ": the target before the end is passed by (" + std::to_string(before_result) + ")");
            // Past slot 2 with no end: acted on
            SpriteList open = Make(site, 3, false);
            const long open_result = site.run(open, 3);
            CHECK_MSG(open_result != ignored, name + ": the target with no end is passed by (" + std::to_string(open_result) + ")");
            // Past the end: passed by if the walk stops, acted on as with no end if not
            SpriteList past = Make(site, 3, true);
            const long past_result = site.run(past, 3);
            CHECK_MSG(past_result == (site.stops ? ignored : open_result),
                      name + (site.stops ? ": the walk acts on a body past the end (" : ": the walk stops at the end (") +
                          std::to_string(past_result) + ")");
        }
    }

    void Helpers()
    {
        // ListEnd: the first body past the player with list_end, else the size; the player's own
        // flag ignored (slot 0 is never the end)
        SpriteList list{Player(), Far(), Far(), Far()};
        CHECK_EQ(ListEnd(list), 4u);
        list[0].list_end = true;
        CHECK_EQ(ListEnd(list), 4u);
        CHECK(!PastListEnd(list, 0));
        list[3].list_end = true;
        CHECK_EQ(ListEnd(list), 3u);
        list[2].list_end = true;
        CHECK_EQ(ListEnd(list), 2u);
        CHECK(PastListEnd(list, 2) && PastListEnd(list, 3) && !PastListEnd(list, 1));

        // CloseListAfterSpawn (InitSpawnedSprite, spritebehaviours.asm:2551-2554): the next slot's
        // X:Y word zero becomes the end; any other word (a body at a cell, parked $7F, already the
        // end) is kept; past the list nothing
        SpriteList spawn{Player(), Far(), SpriteBody{}, Far()};
        spawn[2].cell_x = spawn[2].cell_y = 0;
        CloseListAfterSpawn(spawn, 1);
        CHECK(spawn[2].list_end);
        SpriteList at_cell{Player(), Far(), Far()};
        CloseListAfterSpawn(at_cell, 1);
        CHECK(!at_cell[2].list_end);
        SpriteList parked{Player(), Far(), SpriteBody{}};
        parked[2].cell_x = parked[2].cell_y = 0;
        parked[2].parked = SpriteBody::Parked::XY;
        CloseListAfterSpawn(parked, 1);
        CHECK(!parked[2].list_end);
        SpriteList only_x{Player(), Far(), SpriteBody{}};
        only_x[2].cell_x = 0;
        only_x[2].cell_y = 3;
        CloseListAfterSpawn(only_x, 1);
        CHECK(!only_x[2].list_end);
        SpriteList last{Player(), Far()};
        CloseListAfterSpawn(last, 1);
        CHECK_EQ(last.size(), 2u);
        CHECK(!last[1].list_end);

        // MoveSpriteOffscreen (HideSprite's) over the end: its $7F7F reopens the list
        SpriteList hidden{Player(), Far(), Far(), Far()};
        hidden[2].list_end = true;
        HideSprite(hidden[2]);
        CHECK(!hidden[2].list_end);
        CHECK_EQ(ListEnd(hidden), 4u);
    }

    void Order()
    {
        // The collision tests skip the mover before they test for the end (collision.asm:19-22,
        // :67-70): a mover at the end slot walks on past it
        {
            SpriteList list{Player(), Far(), Body(440, 440, 32, 8, 16), Body(440, 440, 32, 8, 16)};
            list[2].list_end = true;
            CHECK_EQ(CollisionDetect(list, 2, list[2].box), 0); // the player, then
            list[0] = Far();
            CHECK_EQ(CollisionDetect(list, 2, list[2].box), 3);
            CHECK_EQ(CheckForCollision(list, 2, list[2].box), 3);
            // Another mover stops at the end
            CHECK_EQ(CollisionDetect(list, 1, list[3].box), -1);
        }
        // ResetSpriteActions clears the end slot's QueuedAction before its end test (:864-876); the
        // slots after it keep theirs
        {
            SpriteList list{Player(), Far(), Far(), Far()};
            for (std::size_t i = 1; i < list.size(); ++i)
            {
                list[i].action = 0x00F0 | ACT_REFRESH;
                list[i].parked = SpriteBody::Parked::X;
            }
            list[2].list_end = true;
            ResetSpriteActions(list, MAP.Cells(), 0, RULES);
            CHECK_EQ(list[1].action, ACT_REFRESH);
            CHECK_EQ(list[2].action, ACT_REFRESH);
            CHECK_EQ(list[3].action, 0x00F0 | ACT_REFRESH);
        }
        // The dbmi walks test the slot they step onto: an end at slot 1 hides every sprite
        {
            SpriteList list{Player(), Body(440, 440, 16, 8, 16)};
            list[1].list_end = true;
            CHECK_EQ(FindSpriteUnderneath(list, 0), -1);
            list[1].list_end = false;
            CHECK_EQ(FindSpriteUnderneath(list, 0), 1);
        }
    }
}

int main()
{
    Table();
    Helpers();
    Order();
    std::printf("sprite_list_end_sites_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
