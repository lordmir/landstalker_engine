// reference_behaviour_commands_test: the behaviour model's (behav_model.h) second batch of commands,
// against values worked by hand from the asm (spritebehaviours.asm): DecayFlash's flips and end,
// RepeatBegin and RepeatEnd, ShowWhenCollisionClear, MakeHostile's GetEnemyStats, SetEntitySpeed and
// WaitSpriteNotHostile, PlaySound's queue, FlashSpinAppear's turns and DespawnEntity. Needs no ROM
// or archive. Exits 1 if a check fails.
#include "behav_model.h"
#include <cstdio>
using namespace lsbm;
static int g_fail = 0, g_pass = 0;
#define CHECK_EQ(a, b) do { long long _a = (long long)(a), _b = (long long)(b); if (_a == _b) ++g_pass; else { ++g_fail; std::printf("FAIL %d: %s == %s (0x%llX vs 0x%llX)\n", __LINE__, #a, #b, _a, _b); } } while (0)
using Scripts = std::vector<std::vector<uint8_t>>;
constexpr uint32_t T = kSpriteBehaviourTable;
struct World {
    BRam r; GridHeightmap hm;
    explicit World(const Scripts& s) {
        r.rom = BehavRom::FromScripts(s);
        hm.fill(0, 0, 73, 73, 0x00, 0x00);
        r.heightmap = [this](uint16_t rel) { return hm(rel); };
        player(0x30, 0x30);
        r.Terminate(4);
    }
    void player(uint8_t x, uint8_t y) {
        SpawnSpec s; s.x = x; s.y = y; s.subX = 8; s.subY = 8; s.size = 8; s.height = 0x1F;
        Spawn(r, 0, s); CalcSpriteHitbox(r, kPlayer);
    }
    uint32_t sprite(int slot, uint8_t x, uint8_t y, uint8_t dir, uint8_t sp, uint16_t idx, uint8_t sf = 0) {
        SpawnSpec s; s.x = x; s.y = y; s.subX = 8; s.subY = 8; s.rot = dir; s.size = 8; s.height = 0x10; s.speed = sp;
        s.stateFlags = sf;
        Spawn(r, slot, s);
        uint32_t a = uint32_t(slot) * SPRITE_SIZE;
        CalcSpriteHitbox(r, a);
        r.sw(a + boff::BehaviourLUTIndex, idx);
        LoadSpriteBehaviour(r, a);
        return a;
    }
    void tick(uint32_t a, int n = 1) { for (int i = 0; i < n; ++i) OnTick(r, a); }
    uint32_t ptr(uint32_t a) const { return rl(r, a + off::BehaviourLUTPtr); }
};
int main() {
    { // DecayFlash 0; Pause 0: flips at the 27 table ticks $08..$4C, moves on at $4C (tick 76), ends invisible
        World w({{0x5F, 0x00, 0x00, 0x00}});
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 0, 0);
        int flips = 0; uint8_t prev = w.r.b(a + off::InteractFlags);
        for (int t = 1; t <= 76; ++t) {
            w.tick(a);
            uint8_t now = w.r.b(a + off::InteractFlags);
            if ((now ^ prev) & 0x40) ++flips;
            prev = now;
            if (t == 75) CHECK_EQ(w.ptr(a), T);
        }
        CHECK_EQ(flips, 27);
        CHECK_EQ(w.ptr(a), T + 2);
        CHECK_EQ(w.r.b(a + off::InteractFlags) & 0x40, 0x40);
    }
    { // Repeat 3 { Pause 2 } ; Pause 0: 6 ticks in the block; RepeatEnd jumps back to Pause in the same tick
        World w({{0x5D, 0x03, 0x00, 0x02, 0x5E, 0x00, 0x00}});
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 0, 0);
        w.tick(a); // RepeatBegin -> Pause 2 -> 1
        CHECK_EQ(w.r.b(a + boff::RepeatCount), 3);
        CHECK_EQ(w.ptr(a), T + 2);
        w.tick(a); // Pause 1 -> 0, on to RepeatEnd (not run)
        CHECK_EQ(w.ptr(a), T + 4);
        w.tick(a); // RepeatEnd 3->2, back to Pause (param 2 again) -> 1
        CHECK_EQ(w.r.b(a + boff::RepeatCount), 2);
        CHECK_EQ(w.ptr(a), T + 2);
        CHECK_EQ(w.r.b(a + off::BehavParam), 1);
        w.tick(a, 4); // ... 2->1 back; ... 1->0 on
        CHECK_EQ(w.r.b(a + boff::RepeatCount), 0);
        CHECK_EQ(w.ptr(a), T + 5);
    }
    { // ShowWhenCollisionClear, Pause 0: waits while the player overlaps it, then shows it and goes on
        World w({{0x45, 0x00, 0x00}});
        uint32_t a = w.sprite(1, 0x30, 0x30, DIR_NE, 0, 0, 0x01);
        w.tick(a);
        CHECK_EQ(w.r.b(a + off::StateFlags) & 1, 1); // the player stands there
        CHECK_EQ(w.ptr(a), T);
        w.player(0x20, 0x20);
        w.tick(a);
        CHECK_EQ(w.r.b(a + off::StateFlags) & 1, 0);
        CHECK_EQ(w.ptr(a), T + 1);
    }
    { // MakeHostile with a stats entry for type 7: attack $85 -> strength $0500, item $C3 | attack bit 7 -> index 14 -> $0001
        World w({{0x51, 0x00, 0x00}});
        w.r.enemyStats = {0x07, 0xFF, 0x02, 0x00, 0x85, 0xC3, 0xFF};
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 0, 0);
        w.r.sb(a + off::SpriteType, 7);
        w.tick(a);
        CHECK_EQ(w.r.b(a + off::InteractFlags) & 0x80, 0x80);
        CHECK_EQ(w.r.b(a + boff::InitInteractFlags) & 0x80, 0x80);
        CHECK_EQ(w.r.w(a + off::AttackStrength), 0x0500);
        CHECK_EQ(w.r.w(a + off::ItemDropProbability), 0x0001);
        CHECK_EQ(w.r.b(a + boff::ItemDrop), 0x03);
        CHECK_EQ(w.r.w(a + boff::Defence), 0x0100);
        CHECK_EQ(w.r.b(a + off::CombatFlags) & 1, 1);
    }
    { // SetEntitySpeed slot 1 to 4; WaitSpriteNotHostile slot 1 waits while sprite 2 is hostile
        World w({{0x48, 0x01, 0x04, 0x47, 0x01, 0x00, 0x00}, {0x00, 0x00}});
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 0, 0);
        uint32_t b = w.sprite(2, 0x14, 0x10, DIR_NE, 0, 1);
        w.r.sb(b + off::InteractFlags, 0x80);
        w.tick(a);
        CHECK_EQ(w.r.b(b + off::Speed), 4);
        CHECK_EQ(w.ptr(a), T + 3);
        w.r.sb(b + off::InteractFlags, 0x00);
        w.tick(a);
        CHECK_EQ(w.ptr(a), T + 5);
    }
    { // PlaySound $58-$5C: a full queue's 5th overwrites the 4th; each word $0100 | the id
        World w({{0x62, 0x58, 0x62, 0x59, 0x62, 0x5A, 0x62, 0x5B, 0x62, 0x5C, 0x00, 0x00}});
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 0, 0);
        w.tick(a);
        CHECK_EQ(w.r.soundQueue[0], 0x0158);
        CHECK_EQ(w.r.soundQueue[3], 0x015C);
    }
    { // FlashSpinAppear from param 0: spins every tick before $2C (count before the increment)
        World w({{0x60, 0x00, 0x00, 0x00}});
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 0, 0);
        w.tick(a);
        CHECK_EQ(w.r.b(a + off::RotationAndSize) & 0xC0, 0x40);
        w.tick(a);
        CHECK_EQ(w.r.b(a + off::RotationAndSize) & 0xC0, 0x80);
    }
    { // DespawnEntity parks and stays on the record
        World w({{0x3E, 0x00, 0x00}});
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 0, 0);
        w.tick(a);
        CHECK_EQ(w.r.b(a + off::X), 0x7F);
        CHECK_EQ(w.r.b(a + off::StateFlags) & 1, 1);
        CHECK_EQ(w.ptr(a), T);
    }
    std::printf("reference_behaviour_commands_test: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail != 0;
}
