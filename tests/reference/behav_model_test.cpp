// tests/reference/behav_model_test.cpp: the behaviour model's own self-test (behav_model.h), kept
// with it as it was written below this comment, but for where test_RealTables finds the US tables:
// the disassembly's assets_packed/spritedata, given as the optional argument (ctest runs it without,
// and that test is skipped). Built as reference_behaviour_test. Each check states what the asm does
// in a hand-made situation, so it tests the model alone, not the engine.
//
// model_test.cpp - self-test of behav_model.h with hand-computed cases.
// Build: g++ -std=c++20 -Wall -Wextra -O1 -o model_test model_test.cpp && ./model_test
//
// Every expected value below is computed by hand from the asm (the comment above
// each block gives the computation and the asm lines it follows; files relative to
// /home/hase/landstalker_disasm/code), not by running the model.
#include "behav_model.h"

#include <cstdio>

using namespace lsbm;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (cond) ++g_pass;                                                      \
        else { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
    } while (0)
#define CHECK_EQ(a, b)                                                           \
    do {                                                                         \
        long long _a = (long long)(a), _b = (long long)(b);                      \
        if (_a == _b) ++g_pass;                                                  \
        else { ++g_fail; std::printf("FAIL %s:%d: %s == %s  (0x%llX vs 0x%llX)\n", __FILE__, __LINE__, #a, #b, _a, _b); } \
    } while (0)

using Scripts = std::vector<std::vector<uint8_t>>;
constexpr uint32_t T = kSpriteBehaviourTable;  // $9B458
constexpr uint32_t S1 = 0x80, S2 = 0x100, S3 = 0x180, S4 = 0x200;

// Flat room (all cells height 0, type 0). The player sits far away at cell
// ($30,$30) unless a test moves it. Slots used by a test are terminated after.
struct World {
    BRam r;
    GridHeightmap hm;
    explicit World(const Scripts& s) {
        r.rom = BehavRom::FromScripts(s);
        hm.fill(0, 0, 73, 73, 0x00, 0x00);
        r.heightmap = [this](uint16_t rel) { return hm(rel); };
        player(0x30, 0x30);
        r.Terminate(2);
    }
    World(const World&) = delete;
    void player(uint8_t x, uint8_t y, uint8_t sx = 8, uint8_t sy = 8, uint8_t stateFlags = 0) {
        SpawnSpec s;
        s.x = x; s.y = y; s.subX = sx; s.subY = sy; s.size = 8; s.height = 0x1F; s.stateFlags = stateFlags;
        Spawn(r, 0, s);
        CalcSpriteHitbox(r, kPlayer);
    }
    // Sprite: size 8, height $10, Z z, facing dir, speed sp, behaviour script idx.
    uint32_t sprite(int slot, uint8_t x, uint8_t y, uint8_t dir, uint8_t sp, uint16_t idx,
                    uint16_t z = 0, uint8_t sx = 8, uint8_t sy = 8) {
        SpawnSpec s;
        s.x = x; s.y = y; s.subX = sx; s.subY = sy; s.rot = dir; s.size = 8; s.height = 0x10;
        s.z = z; s.speed = sp;
        Spawn(r, slot, s);
        uint32_t a = uint32_t(slot) * SPRITE_SIZE;
        CalcSpriteHitbox(r, a);
        r.sw(a + boff::BehaviourLUTIndex, idx);
        LoadSpriteBehaviour(r, a);
        return a;
    }
    void tick(uint32_t a, int n = 1) { for (int i = 0; i < n; ++i) OnTick(r, a); }
    uint16_t w(uint32_t a) const { return r.w(a); }
    uint8_t b(uint32_t a) const { return r.b(a); }
    uint32_t ptr(uint32_t a) const { return rl(r, a + off::BehaviourLUTPtr); }
};

// ---------------------------------------------------------------------------
static void test_LoadSpriteBehaviour() {
    // offsets = {2, 7, ...}; index 0 -> sum 0 (loadspritebehaviour.asm:42 beq _setScript);
    // index 1 -> dbf runs once: d1 = offsets[0] = 2 (:43-49) -> ptr = $9B458+2.
    World w({{0x00, 0x00}, {0x01, 0x10, 0x00, 0x40, 0x14, 0x12, 0xFB}, {0x13, 0x14, 0x12, 0xFE}});
    uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 0, 0);
    CHECK_EQ(w.ptr(a), T);
    CHECK_EQ(w.w(a + off::BehavParam), 0x0000);  // "00 00": BehavParam:BehavCmd = 0 -> EB_NULL
    w.tick(a);
    CHECK_EQ(w.ptr(a), T);                       // spritebehaviourjumptable.asm:11-12 nothing runs
    CHECK_EQ(w.r.lastChain, 0);
    a = w.sprite(1, 0x10, 0x10, DIR_NE, 0, 1);
    CHECK_EQ(w.ptr(a), T + 2);
    CHECK_EQ(w.b(a + off::BehavCmd), 0x01);      // :55
    CHECK_EQ(w.b(a + off::BehavParam), 0x10);    // :56
    // index 2 -> 2 + 7 = 9
    a = w.sprite(1, 0x10, 0x10, DIR_NE, 0, 2);
    CHECK_EQ(w.ptr(a), T + 9);
    CHECK_EQ(w.b(a + off::BehavCmd), 0x13);
    CHECK_EQ(w.b(a + off::BehavParam), 0x14);
    CHECK(!w.r.anomaly);
}

static void test_PauseTiming() {
    // Pause 3; SetSpeed1; end. EB_Pause (spritebehaviours.asm:40-47): subq; bne rts;
    // at 0 LoadNextCmd(2) and rts - the next command runs on the NEXT tick.
    World w({{0x00, 0x03, 0x1F, 0x00, 0x00}});
    uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 0, 0);
    w.tick(a);
    CHECK_EQ(w.b(a + off::BehavParam), 2);
    w.tick(a);
    CHECK_EQ(w.b(a + off::BehavParam), 1);
    w.tick(a);  // 1 -> 0: record consumed, $1F loaded (param = next byte $00) but not run
    CHECK_EQ(w.ptr(a), T + 2);
    CHECK_EQ(w.b(a + off::BehavCmd), 0x1F);
    CHECK_EQ(w.b(a + off::Speed), 0);
    w.tick(a);  // EB_SetSpeed1 :808-810 -> ProcessNextCmdImmediately_1 -> "00 00" = EB_NULL
    CHECK_EQ(w.b(a + off::Speed), 1);
    CHECK_EQ(w.ptr(a), T + 3);
    CHECK_EQ(w.w(a + off::BehavParam), 0);
    CHECK_EQ(w.r.lastChain, 1);
}

static void test_Goto() {
    // Pause 2; Goto -2. Tick 3: EB_GoToInstruction (:796-801) ext.b $FE -> -2,
    // LoadNextCmd(-2) -> back to "00 02", bra ProcessNextCmd -> EB_Pause 2 -> 1 (same tick).
    World w({{0x00, 0x02, 0x12, 0xFE}});
    uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 0, 0);
    w.tick(a, 2);
    CHECK_EQ(w.ptr(a), T + 2);
    CHECK_EQ(w.b(a + off::BehavCmd), 0x12);
    w.tick(a);
    CHECK_EQ(w.ptr(a), T);
    CHECK_EQ(w.b(a + off::BehavCmd), 0x00);
    CHECK_EQ(w.b(a + off::BehavParam), 1);
    CHECK_EQ(w.r.lastChain, 2);
    // Goto 0 ("12 00") jumps to itself forever within one tick: the game hangs.
    World h({{0x12, 0x00}});
    a = h.sprite(1, 0x10, 0x10, DIR_NE, 0, 0);
    h.r.chainLimit = 100;
    h.tick(a);
    CHECK(h.r.anomaly);
    CHECK_EQ(h.r.lastChain, 101);
}

static void test_Turns() {
    // TurnCW from NE (RotSize $08 = NE | size 8). EB_SetDirCW (:512-519):
    // d0 = $08; RotSize & $3F = $08; ($08+$40)&$C0 = $40 -> RotSize $48; LoadNextCmd(1).
    // RefreshFacingIfRotatable -> SetSpriteRotationAnimFlags d1=$40 (loadroomsprites.asm:283-326):
    // ($40+$40)&$80 = $80 -> d2 = 4; AnimationIndex 4, AnimationFrame 0;
    // ($40&$40)>>3 = 8 -> TileSource bit 3 set. AnimCtrl |= $80, RenderFlags |= $80 (:484-485).
    {
        World w({{0x02, 0x1F, 0x00, 0x00}});
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 0, 0);
        w.r.sw(a + off::AnimationFrame, 5);
        w.tick(a);
        CHECK_EQ(w.b(a + off::RotationAndSize), 0x48);
        CHECK_EQ(w.w(a + off::AnimationIndex), 4);
        CHECK_EQ(w.w(a + off::AnimationFrame), 0);
        CHECK_EQ(w.b(a + off::TileSource), 0x08);
        CHECK_EQ(w.b(a + off::AnimCtrl), 0x80);
        CHECK_EQ(w.b(a + boff::RenderFlags), 0x80);
        CHECK_EQ(w.b(a + off::Speed), 0);  // EB_TurnCW ends with rts: $1F waits for next tick
        CHECK_EQ(w.ptr(a), T + 1);
        w.tick(a);
        CHECK_EQ(w.b(a + off::Speed), 1);
    }
    // TurnCCW from NE: ($08-$40)&$C0 = $C0 -> $C8 (:521-528). ($C0+$40)&$80 = 0 -> index 0;
    // ($C0&$40)>>3 = 8 -> hflip set.
    {
        World w({{0x03, 0x00, 0x00}});
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 0, 0);
        w.r.sw(a + off::AnimationIndex, 7);
        w.tick(a);
        CHECK_EQ(w.b(a + off::RotationAndSize), 0xC8);
        CHECK_EQ(w.w(a + off::AnimationIndex), 0);
        CHECK_EQ(w.b(a + off::TileSource), 0x08);
    }
    // TurnSW from SE with hflip set: $48&$3F|$80 = $88; ($80+$40)&$80 -> 4; ($80&$40)>>3 = 0 -> hflip cleared.
    {
        World w({{0x06, 0x00, 0x00}});
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_SE, 0, 0);
        w.r.sb(a + off::TileSource, 0x0A);
        w.tick(a);
        CHECK_EQ(w.b(a + off::RotationAndSize), 0x88);
        CHECK_EQ(w.w(a + off::AnimationIndex), 4);
        CHECK_EQ(w.b(a + off::TileSource), 0x02);
    }
    // SetDirCW ($08): direction only, no refresh (cmd table :26 -> EB_SetDirCW, rts).
    {
        World w({{0x08, 0x00, 0x00}});
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 0, 0);
        w.r.sw(a + off::AnimationIndex, 7);
        w.tick(a);
        CHECK_EQ(w.b(a + off::RotationAndSize), 0x48);
        CHECK_EQ(w.w(a + off::AnimationIndex), 7);
        CHECK_EQ(w.b(a + off::AnimCtrl), 0x00);
    }
    // IF_NO_ROTATE (InteractFlags bit 0): TurnSE changes the facing, skips the refresh (:465-466).
    {
        World w({{0x05, 0x00, 0x00}});
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 0, 0);
        w.r.sb(a + off::InteractFlags, 0x01);
        w.r.sw(a + off::AnimationIndex, 7);
        w.tick(a);
        CHECK_EQ(w.b(a + off::RotationAndSize), 0x48);
        CHECK_EQ(w.w(a + off::AnimationIndex), 7);
        CHECK_EQ(w.b(a + off::AnimCtrl), 0x00);
    }
    // AnimFlags == 3: SE -> 4 + 8 = $0C (:294-296).  AnimFlags $10 (single orient): index 4,
    // TileSource untouched (:319-320).  Mimic ($1B): ambush pose (:299-307).
    {
        World w({{0x05, 0x00, 0x00}});
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 0, 0);
        w.r.sb(a + boff::AnimFlags, 0x03);
        w.tick(a);
        CHECK_EQ(w.w(a + off::AnimationIndex), 0x0C);
        a = w.sprite(1, 0x10, 0x10, DIR_NE, 0, 0);
        w.r.sb(a + boff::AnimFlags, 0x10);
        w.r.sb(a + off::TileSource, 0x00);
        w.tick(a);
        CHECK_EQ(w.w(a + off::AnimationIndex), 4);
        CHECK_EQ(w.b(a + off::TileSource), 0x00);
        a = w.sprite(1, 0x10, 0x10, DIR_NE, 0, 0);
        w.r.sb(a + boff::AnimFlags, 0x00);
        w.r.sb(a + off::SpriteGraphic, SpriteB_Mimic);
        w.r.sw(a + off::AnimationFrame, 3);
        w.tick(a);
        CHECK_EQ(w.w(a + off::AnimationIndex), 0x18);
        CHECK_EQ(w.w(a + off::AnimationFrame), 0);
        CHECK_EQ(w.b(a + off::AIState), 0x10);
        CHECK_EQ(w.b(a + off::CombatFlags), 0x40);
        CHECK_EQ(w.b(a + off::TileSource), 0x00);
    }
}

static void test_ImmediateChainAndAbsoluteDirs() {
    // TurnSWImm; SetSpeed4; Turn180; end. Tick 1: $1C (:455-457 bsr EB_TurnSW; bra ProcessNextCmd)
    // -> $88; $21 Speed 4 (:816-818, immediate); $23 EB_Turn180 (:573-576): $88^$80 = $08,
    // refresh (index 0), LoadNextCmd(1) -> "00 00", rts. 3 handlers in one tick.
    World w({{0x1C, 0x21, 0x23, 0x00, 0x00}});
    uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 0, 0);
    w.tick(a);
    CHECK_EQ(w.r.lastChain, 3);
    CHECK_EQ(w.b(a + off::Speed), 4);
    CHECK_EQ(w.b(a + off::RotationAndSize), 0x08);
    CHECK_EQ(w.w(a + off::AnimationIndex), 0);
    CHECK_EQ(w.ptr(a), T + 3);
    CHECK_EQ(w.w(a + off::BehavParam), 0);
    // SetDirNW from SE: ori.b #$C0 only (:547-549) -> $48|$C0 = $C8.
    World w2({{0x0D, 0x00, 0x00}});
    a = w2.sprite(1, 0x10, 0x10, DIR_SE, 0, 0);
    w2.tick(a);
    CHECK_EQ(w2.b(a + off::RotationAndSize), 0xC8);
    // SetDirNE from SW: andi.b #$3F (:530-533) -> $08.  SetDir180 from SE: eori $80 -> $C8 (:578-581).
    World w3({{0x0A, 0x24, 0x00, 0x00}});
    a = w3.sprite(1, 0x10, 0x10, DIR_SW, 0, 0);
    w3.tick(a);
    CHECK_EQ(w3.b(a + off::RotationAndSize), 0x08);
    w3.tick(a);
    CHECK_EQ(w3.b(a + off::RotationAndSize), 0x88);
}

static void test_Random() {
    // GenerateRandomNumber (system/systemutil.asm:171-179) with d6 = $100 (:561):
    // seed 0 -> 0*13+7 = 7; 7*$100 = $700; swap -> low word 0 -> &$C0 = 0 -> NE.
    World w({{0x15, 0x00, 0x00}});
    uint32_t a = w.sprite(1, 0x10, 0x10, DIR_SW, 0, 0);
    w.r.rng = 0;
    w.tick(a);
    CHECK_EQ(w.r.rng, 7);
    CHECK_EQ(w.b(a + off::RotationAndSize), 0x08);
    // seed $1234: $1234*13 = $ECA4, +7 = $ECAB; $ECAB*$100 = $ECAB00 -> high word $EC; &$C0 = $C0 -> NW.
    a = w.sprite(1, 0x10, 0x10, DIR_NE, 0, 0);
    w.r.rng = 0x1234;
    w.tick(a);
    CHECK_EQ(w.r.rng, 0xECAB);
    CHECK_EQ(w.b(a + off::RotationAndSize), 0xC8);
}

static void test_MoveTimed() {
    // Sprite X=$10 Y=$10 sub 8, size 8 -> CentreX $108, hitbox X $101..$10F, HMO $D192+$940+$20 = $DAF2.
    // Facing SE ($48), Speed 2. MoveTimed 3; SetSpeed1; end.
    // Tick 1 (_moveSE :241-303): XEnd $10F -> $111; old $0F&8 = 8 > new $11&8 = 0 -> wall probe
    // (flat, passes); no sprite; CentreX $10A, SubX $A; $A&8 = 8 = old 8 -> no cell crossing.
    // Action1 |= 1<<3.  Ticks 2-3: $10C, $10E. Tick 3: param 0 -> Next2 -> $1F runs (Speed 1).
    World w({{0x01, 0x03, 0x1F, 0x00, 0x00}});
    uint32_t a = w.sprite(1, 0x10, 0x10, DIR_SE, 2, 0);
    CHECK_EQ(w.w(a + off::HeightmapOffset), 0xDAF2);
    w.tick(a);
    CHECK_EQ(w.w(a + off::CentreX), 0x10A);
    CHECK_EQ(w.b(a + off::SubX), 0x0A);
    CHECK_EQ(w.w(a + off::HitBoxXStart), 0x103);
    CHECK_EQ(w.w(a + off::HitBoxXEnd), 0x111);
    CHECK_EQ(w.b(a + off::Action1), 0x08);
    CHECK_EQ(w.b(a + off::BehavParam), 2);
    w.tick(a, 2);
    CHECK_EQ(w.w(a + off::CentreX), 0x10E);
    CHECK_EQ(w.b(a + off::X), 0x10);
    CHECK_EQ(w.b(a + off::Speed), 1);  // MoveTimed's last tick chains into the next command
    CHECK_EQ(w.r.lastChain, 2);
    CHECK_EQ(w.w(a + off::BehavParam), 0);

    // Cell crossing: 4 moves at Speed 2 -> CentreX $110: old $0E&8 = 8, new $10&8 = 0 -> cross:
    // X $11, HMO += 2 = $DAF4, GroundHeight = word at that cell = $0005 (type 5 set below).
    World w2({{0x01, 0x04, 0x00, 0x00}});
    w2.hm.set(0x11, 0x10, 0x00, 0x05);
    a = w2.sprite(1, 0x10, 0x10, DIR_SE, 2, 0);
    w2.tick(a, 4);
    CHECK_EQ(w2.w(a + off::CentreX), 0x110);
    CHECK_EQ(w2.b(a + off::X), 0x11);
    CHECK_EQ(w2.b(a + off::SubX), 0x00);
    CHECK_EQ(w2.w(a + off::HeightmapOffset), 0xDAF4);
    CHECK_EQ(w2.w(a + off::GroundHeight), 0x0005);
    CHECK_EQ(w2.w(a + off::HitBoxXStart), 0x109);
    CHECK_EQ(w2.w(a + off::HitBoxXEnd), 0x117);

    // NE at Speed 8 (_moveNE :125-189): CentreY $108 -> $100 (old 8, new 0: no cross since the
    // NE test is old<new); -> $F8 (old 0 < new 8): Y $0F, SubY 8, HMO $DAF2-$94 = $DA5E. Action1 bit 0.
    World w3({{0x01, 0x05, 0x00, 0x00}});
    a = w3.sprite(1, 0x10, 0x10, DIR_NE, 8, 0);
    w3.tick(a);
    CHECK_EQ(w3.w(a + off::CentreY), 0x100);
    CHECK_EQ(w3.b(a + off::Y), 0x10);
    w3.tick(a);
    CHECK_EQ(w3.w(a + off::CentreY), 0xF8);
    CHECK_EQ(w3.b(a + off::Y), 0x0F);
    CHECK_EQ(w3.b(a + off::SubY), 0x08);
    CHECK_EQ(w3.w(a + off::HeightmapOffset), 0xDA5E);
    CHECK_EQ(w3.b(a + off::Action1), 0x01);

    // MoveTimed with param 0: subq.b -> $FF, keeps going (:67).
    World w4({{0x01, 0x00}});
    a = w4.sprite(1, 0x10, 0x10, DIR_SE, 1, 0);
    w4.tick(a);
    CHECK_EQ(w4.b(a + off::BehavParam), 0xFF);
    CHECK_EQ(w4.b(a + off::BehavCmd), 0x01);
}

static void test_WallBlocking() {
    // Cell ($11,$10) height 2. SE step at Speed 2: XEnd $10F -> $111 crosses -> CheckSpriteWallSE
    // (collision.asm:301-332): d1 = $101>>4 = $10, d4 = $10F>>4 - $10 = 0 (one row);
    // d2 = $111>>3 = $22 & $FE -> cell x $11; byte $02 & $6F = 2; d3 = Z>>4 = 0 < 2 -> carry.
    // _seRevert (:265-271): hitbox restored, carry set; d7 = 0, d1 = 2 (:141-142 pattern).
    {
        World w({{0x11, 0x02, 0x00, 0x00}});
        w.hm.set(0x11, 0x10, 0x02);
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_SE, 2, 0);
        MoveResult mv = MoveSpriteForward(w.r, a);
        CHECK(mv.carry);
        CHECK_EQ(mv.d7, 0x00);
        CHECK_EQ(mv.d1, 0x02);
        CHECK_EQ(w.w(a + off::HitBoxXStart), 0x101);
        CHECK_EQ(w.w(a + off::HitBoxXEnd), 0x10F);
        CHECK_EQ(w.w(a + off::CentreX), 0x108);
        CHECK_EQ(w.b(a + off::Action1), 0x00);
        // EB_MoveRelative (:75-84): blocked -> no decrement
        w.tick(a, 3);
        CHECK_EQ(w.b(a + off::BehavParam), 2);
        CHECK_EQ(w.w(a + off::CentreX), 0x108);
        // Z $20 -> d3 = 2, not < 2 -> passes
        w.r.sw(a + off::Z, 0x20);
        CalcSpriteHitbox(w.r, a);
        w.tick(a);
        CHECK_EQ(w.w(a + off::CentreX), 0x10A);
        CHECK_EQ(w.b(a + off::BehavParam), 1);
    }
    // EB_MoveTimed counts blocked ticks (:65-72).
    {
        World w({{0x01, 0x03, 0x00, 0x00}});
        w.hm.set(0x11, 0x10, 0x02);
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_SE, 2, 0);
        w.tick(a);
        CHECK_EQ(w.b(a + off::BehavParam), 2);
        CHECK_EQ(w.w(a + off::CentreX), 0x108);
    }
    // EB_MoveUntilCollision (:787-793): blocked -> ProcessNextCmdImmediately_1 -> $1F same tick.
    {
        World w({{0x13, 0x1F, 0x00, 0x00}});
        w.hm.set(0x11, 0x10, 0x02);
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_SE, 2, 0);
        w.tick(a);
        CHECK_EQ(w.b(a + off::Speed), 1);
        CHECK_EQ(w.ptr(a), T + 2);
    }
    // Raft track: GroundHeight bit 4 (cell ($10,$10) byte $10) skips the wall probe (:305-306).
    {
        World w({{0x11, 0x02, 0x00, 0x00}});
        w.hm.set(0x11, 0x10, 0x02);
        w.hm.set(0x10, 0x10, 0x10);
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_SE, 2, 0);
        w.tick(a);
        CHECK_EQ(w.w(a + off::CentreX), 0x10A);
    }
    // EB_MoveNoClip (:87-96, RF_NOCLIP :100-104): no probe, no collision; RenderFlags bit 6 cleared after.
    {
        World w({{0x4F, 0x02, 0x00, 0x00}});
        w.hm.set(0x11, 0x10, 0x02);
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_SE, 2, 0);
        w.tick(a, 2);
        CHECK_EQ(w.w(a + off::CentreX), 0x10C);
        CHECK_EQ(w.w(a + off::BehavParam), 0);
        CHECK_EQ(w.b(a + boff::RenderFlags), 0x00);
    }
}

static void test_SpriteContact() {
    // Mover slot 1 at ($10,$10) facing SE Speed 2; blocker slot 2 at X $11 -> hitbox X $111..$11F.
    // New mover XEnd $111 >= $111 -> CollisionDetect hit (collision.asm:7-51), a0 = slot 2.
    // Passive mover (InteractFlags bpl, :198-199) vs non-player -> _cdSolid: d7 = $FF, revert.
    {
        World w({{0x11, 0x02, 0x00, 0x00}});
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_SE, 2, 0);
        w.sprite(2, 0x11, 0x10, DIR_NE, 0, 0);
        w.r.Terminate(3);
        MoveResult mv = MoveSpriteForward(w.r, a);
        CHECK(mv.carry);
        CHECK_EQ(mv.d7, 0xFF);
        CHECK_EQ(mv.a0, S2);
        CHECK_EQ(w.w(a + off::HitBoxXEnd), 0x10F);
    }
    // Hostile mover vs the player (:200-222): pending hit = (RotSize>>6)|$40 = 1|$40 = $41,
    // Player_AttackStrength = 5; solid. A small fireball ($87) also sets Player_RenderFlags bit 0.
    {
        World w({{0x11, 0x02, 0x00, 0x00}});
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_SE, 2, 0);
        w.player(0x11, 0x10);
        w.r.sb(a + off::InteractFlags, 0x80);
        w.r.sw(a + off::AttackStrength, 5);
        w.r.sb(a + off::SpriteType, SPR_SMLFIREBALL);
        MoveResult mv = MoveSpriteForward(w.r, a);
        CHECK(mv.carry);
        CHECK_EQ(mv.a0, kPlayer);
        CHECK_EQ(w.r.playerPendingHit, 0x41);
        CHECK_EQ(w.w(kPlayer + off::AttackStrength), 5);
        CHECK_EQ(w.b(kPlayer + boff::RenderFlags), 0x01);
        // While the player's hurt timer runs: solid, no hit (:202-203).
        w.r.playerPendingHit = 0;
        w.r.playerHurtTimer = 3;
        mv = MoveSpriteForward(w.r, a);
        CHECK(mv.carry);
        CHECK_EQ(w.r.playerPendingHit, 0);
    }
    // Passive mover whose BehavCmd is $5C passes through the player (:231-238).
    {
        World w({{0x11, 0x02, 0x00, 0x00}});
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_SE, 2, 0);
        w.player(0x11, 0x10);
        w.r.sb(a + off::BehavCmd, BHV_MOVE_TO_TARGET_POSITION);
        MoveResult mv = MoveSpriteForward(w.r, a);
        CHECK(!mv.carry);
        CHECK_EQ(w.w(a + off::CentreX), 0x10A);
    }
    // Two hostile Gola fireballs pass through each other (:224-229).
    {
        World w({{0x11, 0x02, 0x00, 0x00}});
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_SE, 2, 0);
        uint32_t b = w.sprite(2, 0x11, 0x10, DIR_NE, 0, 0);
        w.r.Terminate(3);
        w.r.sb(a + off::InteractFlags, 0x80);
        w.r.sb(a + off::SpriteType, SPR_GOLAFIREBALL);
        w.r.sb(b + off::SpriteType, SPR_GOLAFIREBALL);
        CHECK(!MoveSpriteForward(w.r, a).carry);
    }
}

static void test_MoveRandomTime() {
    // MoveRandomTime 4, 16; SetSpeed1; end (:51-62). rng 0 -> 7; d7 = (7*4)>>16 = 0;
    // d6 = $10 - 0 + 1 = $11 -> BehavParam; ptr += 1; BehavCmd = 1; falls into EB_MoveTimed
    // (move, $11 -> $10). 17 moves total, then Next2 (ptr +1 +2 = T+3) -> $1F on tick 17.
    World w({{0x2A, 0x04, 0x10, 0x1F, 0x00, 0x00}});
    uint32_t a = w.sprite(1, 0x10, 0x10, DIR_SE, 2, 0);
    w.r.rng = 0;
    w.tick(a);
    CHECK_EQ(w.r.rng, 7);
    CHECK_EQ(w.b(a + off::BehavCmd), 0x01);
    CHECK_EQ(w.b(a + off::BehavParam), 0x10);
    CHECK_EQ(w.ptr(a), T + 1);
    CHECK_EQ(w.w(a + off::CentreX), 0x10A);
    w.tick(a, 15);
    CHECK_EQ(w.b(a + off::Speed), 2);
    w.tick(a);
    // 17 moves of 2 from $108 = $12A; crossings at $110, $120 -> X $12.
    CHECK_EQ(w.w(a + off::CentreX), 0x12A);
    CHECK_EQ(w.b(a + off::X), 0x12);
    CHECK_EQ(w.b(a + off::Speed), 1);
    CHECK_EQ(w.ptr(a), T + 4);
}

static void test_Vertical() {
    // MoveUpRelative 2 (:1503-1515), Speed 4, Z 0, Height $10 -> ZEnd $0F.
    // Tick 1: Z 4, ZEnd $13, Action1 bit 5; param 1. Tick 2: Z 8, ZEnd $17; param 0 -> LoadNextCmd(2).
    {
        World w({{0x30, 0x02, 0x00, 0x00}});
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 4, 0);
        w.tick(a);
        CHECK_EQ(w.w(a + off::Z), 4);
        CHECK_EQ(w.w(a + off::HitBoxZEnd), 0x13);
        CHECK_EQ(w.b(a + off::Action1), 0x20);
        w.tick(a);
        CHECK_EQ(w.w(a + off::Z), 8);
        CHECK_EQ(w.ptr(a), T + 2);
        // Speed 0: RaiseSpriteZ pops the caller (:1532, :1541-1543): nothing changes.
        a = w.sprite(1, 0x10, 0x10, DIR_NE, 0, 0);
        w.tick(a);
        CHECK_EQ(w.w(a + off::Z), 0);
        CHECK_EQ(w.b(a + off::BehavParam), 2);
    }
    // Blocker above at Z $14 (ZEnd $23). Tick 1: mover ZEnd $13 < $14 -> clear. Tick 2: ZEnd $17
    // overlaps -> CheckZMoveCollision carry -> UndoRaise; MoveUpRelative keeps its count,
    // MoveUpTimed (:1546-1551) counts it.
    {
        World w({{0x30, 0x03, 0x00, 0x00}, {0x3A, 0x03, 0x00, 0x00}, {0x3F, 0x00, 0x00}});
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 4, 0);
        w.sprite(2, 0x10, 0x10, DIR_NE, 0, 0, 0x14);
        w.r.Terminate(3);
        w.tick(a, 2);
        CHECK_EQ(w.w(a + off::Z), 4);
        CHECK_EQ(w.b(a + off::BehavParam), 2);
        a = w.sprite(1, 0x10, 0x10, DIR_NE, 4, 1);
        w.tick(a, 3);
        CHECK_EQ(w.w(a + off::Z), 4);
        CHECK_EQ(w.ptr(a), T + 6);  // script 1 starts at T+4; consumed at the 3rd tick
        // MoveUpUntilCollision (:1663-1673): tick 1 Z 4 (JUMP), tick 2 blocked -> undo, LoadNextCmd(1).
        a = w.sprite(1, 0x10, 0x10, DIR_NE, 4, 2);
        w.tick(a);
        CHECK_EQ(w.w(a + off::Z), 4);
        CHECK_EQ(w.ptr(a), T + 8);
        w.tick(a);
        CHECK_EQ(w.w(a + off::Z), 4);
        CHECK_EQ(w.ptr(a), T + 9);
    }
    // Hostile mover rising into the player: pending hit $80, Player_AttackStrength (:1589-1592).
    {
        World w({{0x30, 0x03, 0x00, 0x00}});
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 4, 0);
        w.player(0x10, 0x10);
        w.r.sw(kPlayer + off::Z, 0x14);
        CalcSpriteHitbox(w.r, kPlayer);
        w.r.sb(a + off::InteractFlags, 0x80);
        w.r.sw(a + off::AttackStrength, 7);
        w.tick(a, 2);
        CHECK_EQ(w.r.playerPendingHit, 0x80);
        CHECK_EQ(w.w(kPlayer + off::AttackStrength), 7);
        CHECK_EQ(w.w(a + off::Z), 4);
    }
    // MoveDownUntilCollision (:1676-1683, MoveSpriteDownToFloor :1688-1713), Z $20, Speed 8, flat:
    // $18, $10, $08, $00 (FALL set), then 0-8 borrows -> landed -> undo -> LoadNextCmd(1) on tick 5.
    {
        World w({{0x40, 0x00, 0x00}});
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 8, 0, 0x20);
        w.tick(a, 4);
        CHECK_EQ(w.w(a + off::Z), 0);
        CHECK_EQ(w.b(a + off::Action1), 0x10);
        CHECK_EQ(w.ptr(a), T);
        w.tick(a);
        CHECK_EQ(w.w(a + off::Z), 0);
        CHECK_EQ(w.ptr(a), T + 1);
    }
    // Same over floor height 1 (cell byte $01 -> $10): tick 3: GetHighestFloorUnder(d7 = Z = $10)
    // = $10; Z -> 8; $10 > 8 -> landed, undo -> Z $10, advance.
    {
        World w({{0x40, 0x00, 0x00}});
        w.hm.set(0x10, 0x10, 0x01);
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 8, 0, 0x20);
        w.tick(a, 2);
        CHECK_EQ(w.w(a + off::Z), 0x10);
        CHECK_EQ(w.ptr(a), T);
        w.tick(a);
        CHECK_EQ(w.w(a + off::Z), 0x10);
        CHECK_EQ(w.ptr(a), T + 1);
    }
    // MoveUpAbsolute $10 at Speed 4 (:1634-1645): 4, 8, $C stay (Z < param); tick 4 Z $10 -> advance.
    // MoveDownAbsolute 8 from $10 (:1648-1659): $C stays (Z > 8); 8 -> advance.
    {
        World w({{0x3C, 0x10, 0x00, 0x00}, {0x3D, 0x08, 0x00, 0x00}});
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 4, 0);
        w.tick(a, 3);
        CHECK_EQ(w.w(a + off::Z), 0x0C);
        CHECK_EQ(w.ptr(a), T);
        w.tick(a);
        CHECK_EQ(w.w(a + off::Z), 0x10);
        CHECK_EQ(w.ptr(a), T + 2);
        a = w.sprite(1, 0x10, 0x10, DIR_NE, 4, 1, 0x10);
        w.tick(a);
        CHECK_EQ(w.w(a + off::Z), 0x0C);
        CHECK_EQ(w.ptr(a), T + 4);
        w.tick(a);
        CHECK_EQ(w.w(a + off::Z), 0x08);
        CHECK_EQ(w.ptr(a), T + 6);
    }
    // Z wrap: RaiseSpriteZ $FFFE + 4 carries -> bchg IF_NO_DRAW (:1534-1536).
    {
        World w({{0x00, 0x00}});
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 4, 0, 0xFFFE);
        CHECK(RaiseSpriteZ(w.r, a));
        CHECK_EQ(w.w(a + off::Z), 0x0002);
        CHECK_EQ(w.b(a + off::InteractFlags), 0x40);
    }
}

// The init copies _saveInitState makes (loadroomsprites.asm:524-537), as the sprite stands now
static void SaveInitState(World& w, uint32_t a) {
    w.r.sw(a + boff::InitX, w.w(a + off::X));
    w.r.sw(a + boff::InitSubX, w.w(a + off::SubX));
    w.r.sw(a + boff::InitRotAndSize, w.w(a + off::RotationAndSize));
    w.r.sb(a + boff::InitTileSource, w.b(a + off::TileSource));
    w.r.sw(a + boff::InitAnimCtrl, w.w(a + off::AnimCtrl));
    w.r.sb(a + boff::InitInteractFlags, w.b(a + off::InteractFlags));
    w.r.sw(a + boff::InitZ, w.w(a + off::Z));
}

static void test_VerticalMore() {
    // MoveDownRelative 3 (:1555-1567) from Z $18, Speed 4, over a blocker at Z 0 (ZEnd $0F): ticks 1-2
    // Z $14, $10 (clear: Z > $0F; FALL), param 1; tick 3 Z $0C overlaps -> UndoLower -> Z $10, param
    // stays 1. MoveDownTimed 3 (:1626-1631): tick 3's blocked step counts -> LoadNextCmd(2).
    {
        World w({{0x31, 0x03, 0x00, 0x00}, {0x3B, 0x03, 0x00, 0x00}});
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 4, 0, 0x18);
        w.sprite(2, 0x10, 0x10, DIR_NE, 0, 0, 0);
        w.r.Terminate(3);
        w.tick(a, 2);
        CHECK_EQ(w.w(a + off::Z), 0x10);
        CHECK_EQ(w.b(a + off::Action1), 0x10);
        CHECK_EQ(w.b(a + off::BehavParam), 1);
        w.tick(a);
        CHECK_EQ(w.w(a + off::Z), 0x10);
        CHECK_EQ(w.w(a + off::HitBoxZEnd), 0x1F);
        CHECK_EQ(w.b(a + off::BehavParam), 1);
        CHECK_EQ(w.ptr(a), T);
        a = w.sprite(1, 0x10, 0x10, DIR_NE, 4, 1, 0x18);
        w.tick(a, 3);
        CHECK_EQ(w.w(a + off::Z), 0x10);
        CHECK_EQ(w.ptr(a), T + 6);
    }
    // MoveToXYPosImmediate $12 $14 (:1850-1858): X, Y the bytes, SubX/SubY 8 kept -> CalcSpriteHitbox:
    // CentreX $128, CentreY $148; LoadNextCmd(3), ProcessNextCmd: MoveToZPosImmediate $30
    // (:1861-1867): Z $30, ZEnd $3F, Next2 -> Pause 0 at T+5: the word 0 ends the chain.
    {
        World w({{0x4B, 0x12, 0x14, 0x4C, 0x30, 0x00, 0x00}});
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 1, 0);
        w.tick(a);
        CHECK_EQ(w.b(a + off::X), 0x12);
        CHECK_EQ(w.b(a + off::Y), 0x14);
        CHECK_EQ(w.w(a + off::CentreX), 0x128);
        CHECK_EQ(w.w(a + off::CentreY), 0x148);
        CHECK_EQ(w.w(a + off::Z), 0x30);
        CHECK_EQ(w.w(a + off::HitBoxZEnd), 0x3F);
        CHECK_EQ(w.ptr(a), T + 5);
        CHECK_EQ(w.r.lastChain, 2);
    }
    // ResetToInitParams (:1871-1900): spawned at X $10 Y $10, Z 0, NE, TileSource $08 (flip); moved
    // to X $12, Z $20, SW, TileSource 0, AnimationIndex $10, actions $20. One tick: back at X $10
    // (CentreX $108), Z 0 (ZEnd $0F), NE; TileSource 0 & $1F | $08 = $08; QueuedAction 0, PrevAction
    // $FFFF, AnimationIndex 0; valid (nothing overlaps, floor 0 <= Z) -> SF_HIDDEN clear, Next1 ->
    // Pause 0 (word 0): ptr T+1.
    {
        World w({{0x4D, 0x00, 0x00}});
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 1, 0);
        w.r.sb(a + off::TileSource, 0x08);
        w.r.sb(a + off::AnimCtrl, 0x01);
        SaveInitState(w, a);
        w.r.sb(a + off::X, 0x12);
        w.r.sw(a + off::Z, 0x20);
        w.r.sb(a + off::RotationAndSize, uint8_t(DIR_SW | 8));
        w.r.sb(a + off::TileSource, 0x00);
        w.r.sw(a + off::AnimationIndex, 0x10);
        w.r.sw(a + off::QueuedAction, 0x20);
        w.r.sb(a + off::StateFlags, 0x01);
        CalcSpriteHitbox(w.r, a);
        w.tick(a);
        CHECK_EQ(w.b(a + off::X), 0x10);
        CHECK_EQ(w.w(a + off::CentreX), 0x108);
        CHECK_EQ(w.w(a + off::Z), 0);
        CHECK_EQ(w.w(a + off::HitBoxZEnd), 0x0F);
        CHECK_EQ(w.b(a + off::RotationAndSize) & DIR_MASK, DIR_NE);
        CHECK_EQ(w.b(a + off::TileSource), 0x08);
        CHECK_EQ(w.w(a + off::QueuedAction), 0);
        CHECK_EQ(w.w(a + off::PrevAction), 0xFFFF);
        CHECK_EQ(w.w(a + off::AnimationIndex), 0);
        CHECK_EQ(w.b(a + off::StateFlags), 0);
        CHECK_EQ(w.ptr(a), T + 1);
    }
    // ResetToInitParams with a solid sprite on the spawn spot: CheckForCollision carry -> SF_HIDDEN,
    // rts: the command stays (ptr T) and tries again each tick; the blocker moved off (Z $40) -> the
    // next tick validates, SF_HIDDEN clear, on.
    {
        World w({{0x4D, 0x00, 0x00}});
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 1, 0);
        SaveInitState(w, a);
        uint32_t b = w.sprite(2, 0x10, 0x10, DIR_NE, 0, 0, 0);
        w.r.Terminate(3);
        w.tick(a, 2);
        CHECK_EQ(w.b(a + off::StateFlags), 0x01);
        CHECK_EQ(w.ptr(a), T);
        w.r.sw(b + off::Z, 0x40);
        CalcSpriteHitbox(w.r, b);
        w.tick(a);
        CHECK_EQ(w.b(a + off::StateFlags), 0x00);
        CHECK_EQ(w.ptr(a), T + 1);
    }
    // ...and with the floor under the spawn spot above its Z: cell ($10,$10) level 1 = $10 > 0. The
    // threshold (gravity.asm:248) is CheckForCollision's d7 (the terminator's offset, $100 with slot 1
    // the last sprite) | ROM[$FF]: $01C8 (US) or $01C2 (JP): either way above $10 -> blocked, hidden.
    {
        World w({{0x4D, 0x00, 0x00}});
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 1, 0);
        SaveInitState(w, a);
        w.hm.set(0x10, 0x10, 0x01);
        w.tick(a);
        CHECK_EQ(w.b(a + off::StateFlags), 0x01);
        CHECK_EQ(w.ptr(a), T);
        w.r.config = Config::JP();
        w.tick(a);
        CHECK_EQ(w.b(a + off::StateFlags), 0x01);
    }
    // MoveUpToInitPos (:2014-2032), InitZ $10, Speed 4 from Z 0: 4, 8, $C (JUMP; Z < InitZ stays);
    // tick 4 Z $10 >= $10 -> LoadNextCmd(1).
    {
        World w({{0x56, 0x00, 0x00}});
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 4, 0);
        w.r.sw(a + boff::InitZ, 0x10);
        w.tick(a, 3);
        CHECK_EQ(w.w(a + off::Z), 0x0C);
        CHECK_EQ(w.b(a + off::Action1), 0x20);
        CHECK_EQ(w.ptr(a), T);
        w.tick(a);
        CHECK_EQ(w.w(a + off::Z), 0x10);
        CHECK_EQ(w.ptr(a), T + 1);
    }
    // ...blocked: a sprite above at Z $14 (ZEnd $23), InitZ $20. Tick 1 Z 4 (ZEnd $13, clear). Tick 2
    // Z 8 (ZEnd $17) overlaps -> _muiSink adds Speed again: Z $0C, ZEnd $1B (no JUMP). Ticks 3-5 the
    // same: $14, $1C, $24 (ZEnd $33). Tick 6: Z $28 > $23 clear, JUMP, $28 >= $20 -> on.
    {
        World w({{0x56, 0x00, 0x00}});
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 4, 0);
        w.r.sw(a + boff::InitZ, 0x20);
        w.sprite(2, 0x10, 0x10, DIR_NE, 0, 0, 0x14);
        w.r.Terminate(3);
        w.tick(a);
        CHECK_EQ(w.w(a + off::Z), 4);
        w.r.sb(a + off::Action1, 0);
        w.tick(a);
        CHECK_EQ(w.w(a + off::Z), 0x0C);
        CHECK_EQ(w.w(a + off::HitBoxZEnd), 0x1B);
        CHECK_EQ(w.b(a + off::Action1), 0);
        w.tick(a, 3);
        CHECK_EQ(w.w(a + off::Z), 0x24);
        CHECK_EQ(w.ptr(a), T);
        w.tick(a);
        CHECK_EQ(w.w(a + off::Z), 0x28);
        CHECK_EQ(w.b(a + off::Action1), 0x20);
        CHECK_EQ(w.ptr(a), T + 1);
    }
    // Jump (:1306-1308) and DisableGravity (:1748-1750) chain: JumpRate $80, FallRate $80, Next1 each,
    // to Pause 0 at T+2; EnableGravity (:1744-1746) clears the bit.
    {
        World w({{0x27, 0x39, 0x00, 0x00}, {0x38, 0x00, 0x00}});
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 1, 0);
        w.tick(a);
        CHECK_EQ(w.b(a + off::JumpRate), 0x80);
        CHECK_EQ(w.b(a + off::FallRate), 0x80);
        CHECK_EQ(w.ptr(a), T + 2);
        a = w.sprite(1, 0x10, 0x10, DIR_NE, 1, 1);
        w.r.sb(a + off::FallRate, 0x80);
        w.tick(a);
        CHECK_EQ(w.b(a + off::FallRate), 0x00);
    }
}

static void test_Repeat() {
    // RepeatBegin 2; Pause 1; RepeatEnd; end (:2239-2258).
    // Tick 1: count 2, RepeatPtr T+2, Next2 -> Pause 1 -> 0 -> load $5E at T+4. (2 handlers)
    // Tick 2: count 1 -> ptr = T+2, LoadNextCmd(0) -> Pause 1 -> 0 -> $5E. (2 handlers)
    // Tick 3: count 0 -> Next1 -> T+5 "00 00". (1 handler)
    World w({{0x5D, 0x02, 0x00, 0x01, 0x5E, 0x00, 0x00}});
    uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 0, 0);
    w.tick(a);
    CHECK_EQ(w.b(a + boff::RepeatCount), 2);
    CHECK_EQ(rl(w.r, a + boff::RepeatPtr), T + 2);
    CHECK_EQ(w.ptr(a), T + 4);
    CHECK_EQ(w.r.lastChain, 2);
    w.tick(a);
    CHECK_EQ(w.b(a + boff::RepeatCount), 1);
    CHECK_EQ(w.ptr(a), T + 4);
    CHECK_EQ(w.r.lastChain, 2);
    w.tick(a);
    CHECK_EQ(w.b(a + boff::RepeatCount), 0);
    CHECK_EQ(w.ptr(a), T + 5);
    CHECK_EQ(w.w(a + off::BehavParam), 0);
    CHECK_EQ(w.r.lastChain, 1);
}

static void test_MoveToTarget() {
    // SetTarget ($120,$108); MoveToTarget; SetSpeed1; end. Sprite centre ($108,$108) facing NE, Speed 2.
    // Tick 1: $5B (:866-875) -> Next(5) -> $5C (:879-930): masked $108 vs $120 differ; dx = -$18 -> SE;
    // dy = 0 -> $FF. Facing NE -> _steerNE: d3 $FF -> _turnToX (:1214-1218): dir SE, step: CentreX $10A.
    // The turn does NOT refresh the facing animation.
    // Ticks 2-12: facing SE, d2 = $40 -> _fwdXMatch -> CentreX +2 each -> $120 after tick 12.
    // Tick 13: masked equal -> ProcessNextCmdImmediately_1 -> $1F (Speed 1).
    World w({{0x5B, 0x01, 0x20, 0x01, 0x08, 0x5C, 0x1F, 0x00, 0x00}});
    uint32_t a = w.sprite(1, 0x10, 0x10, DIR_NE, 2, 0);
    w.r.sw(a + off::AnimationIndex, 7);
    w.tick(a);
    CHECK_EQ(w.w(a + boff::TargetX), 0x120);
    CHECK_EQ(w.w(a + boff::TargetY), 0x108);
    CHECK_EQ(w.b(a + off::RotationAndSize), 0x48);
    CHECK_EQ(w.w(a + off::CentreX), 0x10A);
    CHECK_EQ(w.w(a + off::AnimationIndex), 7);
    w.tick(a, 11);
    CHECK_EQ(w.w(a + off::CentreX), 0x120);
    CHECK_EQ(w.b(a + off::X), 0x12);
    CHECK_EQ(w.b(a + off::Speed), 2);
    w.tick(a);
    CHECK_EQ(w.w(a + off::CentreX), 0x120);
    CHECK_EQ(w.b(a + off::Speed), 1);
    CHECK_EQ(w.ptr(a), T + 7);
}

static void test_FollowAndFlee() {
    // FollowPlayerNoJump 3; SetSpeed1; end (:933-938). Player (StateFlags 1 = not collidable)
    // at X $14 sub 0 -> CentreX $140, CentreY $108. Sprite ($108,$108) facing SE, Speed 2.
    // FollowPlayerStep (:958-1004): dx = $108-$140 < 0 -> $38, d2 = SE; dy = 0 -> d3 $FF;
    // $38 > $0F -> steer; facing SE, d2 $40 -> _fwdXMatch: step SE.
    // Tick 1: param 2, CentreX $10A. Tick 2: param 1, $10C. Tick 3: param 0 -> Next2 -> $1F (no step).
    {
        World w({{0x2C, 0x03, 0x1F, 0x00, 0x00}});
        w.player(0x14, 0x10, 0, 8, 1);
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_SE, 2, 0);
        w.tick(a, 2);
        CHECK_EQ(w.w(a + off::CentreX), 0x10C);
        CHECK_EQ(w.b(a + off::BehavParam), 1);
        w.tick(a);
        CHECK_EQ(w.w(a + off::CentreX), 0x10C);
        CHECK_EQ(w.b(a + off::Speed), 1);
    }
    // Near the player (dx 8, dy 0 <= $0F, :993-1004): d2 SE flipped -> NW, d3 stays $FF.
    // Facing SE, d2 $C0 -> _xOpposed (:1125-1151): d3 $FF -> ror.b #2 of g_VBlankCounterLow (1) = $40,
    // &$C0 = $40; &$80 = 0 -> face NE, step NE: CentreY $106.
    {
        World w({{0x2C, 0x03, 0x00, 0x00}});
        w.player(0x11, 0x10, 0, 8, 1);  // CentreX $110
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_SE, 2, 0);
        w.r.vblankCounterLow = 0x01;
        w.tick(a);
        CHECK_EQ(w.b(a + off::RotationAndSize), 0x08);
        CHECK_EQ(w.w(a + off::CentreY), 0x106);
        CHECK_EQ(w.w(a + off::CentreX), 0x108);
    }
    // Ledge: cell ($11,$10) height 1 ahead. _fwdXMatch step blocked by the wall: d7 = 0,
    // d1 & $4F = 1 == (Z>>4)+1 = 1 -> _xmJumpChk: not falling/jumping -> JumpRate |= $80 (:1039-1054).
    // FollowPlayerWithJump ($26) keeps it; FollowPlayerNoJump ($2C) clears it after (:937).
    {
        World w({{0x26, 0x05, 0x00, 0x00}, {0x2C, 0x05, 0x00, 0x00}});
        w.player(0x18, 0x10, 0, 8, 1);
        w.hm.set(0x11, 0x10, 0x01);
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_SE, 2, 0);
        w.tick(a);
        CHECK_EQ(w.b(a + off::JumpRate), 0x80);
        CHECK_EQ(w.w(a + off::CentreX), 0x108);
        a = w.sprite(1, 0x10, 0x10, DIR_SE, 2, 1);
        w.r.sb(a + off::JumpRate, 0);
        w.tick(a);
        CHECK_EQ(w.b(a + off::JumpRate), 0x00);
    }
    // Wall of height 2: 2 != 1 -> _xmSideStep (:1057-1073): d3 $FF & $80 = $80 -> face SW; step SW:
    // YEnd $10F -> $111 -> probe row $11 cell ($10,$11) = 0 -> passes: CentreY $10A, RotSize $88.
    {
        World w({{0x26, 0x05, 0x00, 0x00}});
        w.player(0x18, 0x10, 0, 8, 1);
        w.hm.set(0x11, 0x10, 0x02);
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_SE, 2, 0);
        w.tick(a);
        CHECK_EQ(w.b(a + off::RotationAndSize), 0x88);
        CHECK_EQ(w.w(a + off::CentreY), 0x10A);
        CHECK_EQ(w.b(a + off::JumpRate), 0x00);
    }
    // FleePlayer (:827-862): player CentreX $140 > $108 -> dx < 0 -> d2 = NW; dy 0 -> $FF.
    // Facing SE, d2 $C0 -> _xOpposed -> (vblank 1) face NE, step: CentreY $106.
    {
        World w({{0x33, 0x03, 0x00, 0x00}});
        w.player(0x14, 0x10, 0, 8, 1);
        uint32_t a = w.sprite(1, 0x10, 0x10, DIR_SE, 2, 0);
        w.r.vblankCounterLow = 0x01;
        w.tick(a);
        CHECK_EQ(w.b(a + off::RotationAndSize), 0x08);
        CHECK_EQ(w.w(a + off::CentreY), 0x106);
        CHECK_EQ(w.b(a + off::BehavParam), 2);
        // g_VBlankCounterLow $02: ror.b #2 -> $80 (rol would give $08 -> 0), &$C0 = $80, &$80 = $80
        // -> face SW, step SW (probe row $11 passes): CentreY $10A.
        a = w.sprite(1, 0x10, 0x10, DIR_SE, 2, 0);
        w.r.vblankCounterLow = 0x02;
        w.tick(a);
        CHECK_EQ(w.b(a + off::RotationAndSize), 0x88);
        CHECK_EQ(w.w(a + off::CentreY), 0x10A);
    }
}

static void test_UpdateEntitiesAndOnTick() {
    // UpdateEntities (gamelogic/playerstats.asm:176-198): slot 1 runs OnTick; slot 2 with
    // InitInteractFlags bit 7 goes to RunEnemyAI instead; slot 3 parked (X $7F) is skipped;
    // slot 4 X $FF ends the scan.
    World w({{0x00, 0x05}});
    uint32_t a1 = w.sprite(1, 0x10, 0x10, DIR_NE, 0, 0);
    uint32_t a2 = w.sprite(2, 0x12, 0x10, DIR_NE, 0, 0);
    uint32_t a3 = w.sprite(3, 0x14, 0x10, DIR_NE, 0, 0);
    w.r.Terminate(4);
    w.r.sb(a2 + boff::InitInteractFlags, 0x80);
    w.r.sb(a3 + off::X, 0x7F);
    int ai = 0;
    w.r.runEnemyAI = [&](BRam&, uint32_t a) { CHECK_EQ(a, S2); ++ai; };
    UpdateEntities(w.r);
    CHECK_EQ(w.b(a1 + off::BehavParam), 4);
    CHECK_EQ(w.b(a2 + off::BehavParam), 5);
    CHECK_EQ(w.b(a3 + off::BehavParam), 5);
    CHECK_EQ(ai, 1);
    // OnTick pit despawn (spritebehaviours.asm:2429-2448): GroundType $07, gravity on, Z = 0 =
    // GroundHeight<<4 -> MoveSpriteOffscreen (X $7F) and the script does not run this tick.
    World p({{0x00, 0x05}});
    p.hm.set(0x10, 0x10, 0x00, FLOOR_PIT);
    uint32_t a = p.sprite(1, 0x10, 0x10, DIR_NE, 0, 0);
    p.tick(a);
    CHECK_EQ(p.b(a + off::X), 0x7F);
    CHECK_EQ(p.b(a + off::BehavParam), 5);
    // Carried (StateFlags bit 6, :2471-2496): Z = Player ZEnd - Height + 1; position copied;
    // facing copied from the player; SpriteUnderneath cleared.
    World c({{0x00, 0x05}});
    c.player(0x14, 0x12);  // centre ($148,$128), ZEnd $1E, facing NE
    c.r.sb(kPlayer + off::RotationAndSize, uint8_t(DIR_SW | 8));
    a = c.sprite(1, 0x10, 0x10, DIR_NE, 0, 0);
    c.r.sb(a + off::StateFlags, 0x40);
    c.tick(a);
    CHECK_EQ(c.w(a + off::HitBoxZEnd), 0x1E);
    CHECK_EQ(c.w(a + off::Z), 0x1E - 0x10 + 1);
    CHECK_EQ(c.w(a + off::CentreX), 0x148);
    CHECK_EQ(c.w(a + off::CentreY), 0x128);
    CHECK_EQ(c.b(a + off::X), 0x14);
    CHECK_EQ(c.b(a + off::RotationAndSize), 0x88);
    CHECK_EQ(c.w(a + off::SpriteUnderneath), 0);
    CHECK_EQ(c.b(a + off::BehavParam), 4);
}

static void test_SpawnStagger() {
    // InitialiseSprites _chkStatic/_loadBehaviour (maps/loadroomsprites.asm:421-441):
    // behaviour 1 ("01 10 ..."): first sprite param $10 - 0, stagger -> 3; second $10 - 3 = $0D, -> 6.
    // Speed 0, BehavParam 0, not liftable -> FallRate bit 7 (:421-427); Speed 1 -> left clear.
    World w({{0x00, 0x00}, {0x01, 0x10, 0x00, 0x40, 0x14, 0x12, 0xFB}});
    for (int s = 1; s <= 2; ++s) {
        SpawnSpec sp;
        sp.x = 0x10; sp.y = uint8_t(0x10 + 2 * s); sp.speed = s == 1 ? 0 : 1;
        Spawn(w.r, s, sp);
        w.r.sw(uint32_t(s) * SPRITE_SIZE + boff::BehaviourLUTIndex, 1);
        SpawnLoadBehaviour(w.r, uint32_t(s) * SPRITE_SIZE);
    }
    CHECK_EQ(w.b(S1 + off::BehavParam), 0x10);
    CHECK_EQ(w.b(S2 + off::BehavParam), 0x0D);
    CHECK_EQ(w.r.behavPhaseStagger, 6);
    CHECK_EQ(w.b(S1 + off::FallRate), 0x80);
    CHECK_EQ(w.b(S2 + off::FallRate), 0x00);
    CHECK_EQ(w.w(S1 + off::SpriteUnderneath), 0xFFFF);
    // 6 sprites: 0,3,6,9,$C,$F -> wraps to $12 & $F = 2
    w.r.behavPhaseStagger = 0x0F;
    w.r.sw(S1 + boff::BehaviourLUTIndex, 1);
    SpawnLoadBehaviour(w.r, S1);
    CHECK_EQ(w.b(S1 + off::BehavParam), 0x01);
    CHECK_EQ(w.r.behavPhaseStagger, 0x02);
}

static std::string g_spritedata;  // the disassembly's assets_packed/spritedata, or empty

static void test_RealTables() {
    // Optional: the US tables from the disassembly (assets_packed/spritedata). Byte values
    // read by hand with xxd: offsets 02 07 01 06 04 ..., table
    // 00 00 | 01 10 00 40 14 12 FB | 2E | 30 40 31 40 12 FC | 13 14 12 FE | 2C 18 12 FE | ...
    BehavRom rom;
    const std::string d = g_spritedata + "/";
    if (g_spritedata.empty() || !BehavRom::Load(d + "behaviouroffsets.bin", d + "behaviourtable.bin", rom)) {
        std::printf("note: US behaviour tables not found, skipping test_RealTables\n");
        return;
    }
    World w({{0x00, 0x00}});
    w.r.rom = rom;
    // Behaviour 4 (wander, constants/behaviourscripts.inc BHVS_WANDER) at 2+7+1+6 = 16.
    uint32_t a = w.sprite(1, 0x10, 0x10, DIR_SE, 2, 4);
    CHECK_EQ(w.ptr(a), T + 16);
    CHECK_EQ(w.b(a + off::BehavCmd), 0x13);
    // Walled cell 2 ahead: walk SE until blocked, then TurnRandom (rng 0 -> NE), goto -2.
    w.hm.set(0x11, 0x10, 0x02);
    w.r.rng = 0;
    w.tick(a);  // XEnd $10F -> $111 crosses into the wall: blocked -> Next1 -> $14 (NE), rts
    CHECK_EQ(w.w(a + off::CentreX), 0x108);
    CHECK_EQ(w.b(a + off::RotationAndSize), 0x08);
    CHECK_EQ(w.ptr(a), T + 18);
    CHECK_EQ(w.b(a + off::BehavCmd), 0x12);
    w.tick(a);  // goto -2 -> $13 -> step NE: CentreY $106
    CHECK_EQ(w.ptr(a), T + 16);
    CHECK_EQ(w.w(a + off::CentreY), 0x106);
    CHECK(!w.r.anomaly);
}

int main(int argc, char** argv) {
    if (argc > 1) g_spritedata = argv[1];
    test_LoadSpriteBehaviour();
    test_PauseTiming();
    test_Goto();
    test_Turns();
    test_ImmediateChainAndAbsoluteDirs();
    test_Random();
    test_MoveTimed();
    test_WallBlocking();
    test_SpriteContact();
    test_MoveRandomTime();
    test_Vertical();
    test_VerticalMore();
    test_Repeat();
    test_MoveToTarget();
    test_FollowAndFlee();
    test_UpdateEntitiesAndOnTick();
    test_SpawnStagger();
    test_RealTables();
    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
