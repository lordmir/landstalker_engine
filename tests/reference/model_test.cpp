// tests/reference/model_test.cpp: the reference model's own self-test (game_model.h), kept with it
// unchanged below this comment; built as reference_model_test. Each check states what the asm
// does in a hand-made situation, so it tests the model alone, not the engine.
//
// model_test.cpp - self-test of game_model.h with hand-computed cases.
// Build: g++ -std=c++20 -Wall -Wextra -O1 -o model_test model_test.cpp && ./model_test
//
// Every expected value below is computed by hand from the asm (the comment
// above each CHECK gives the computation and the asm lines it follows), not
// by running the model.
#include "game_model.h"

#include <cstdio>

using namespace lsgm;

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

// A flat room: every cell height 0, no flags, type 0. The player stands at
// cell (16,16) centre ($108,$108) unless a test moves it.
struct World {
    Ram r;
    GridHeightmap hm;
    Config c;
    explicit World(Config cfg = Config::US()) : c(cfg) {
        hm.fill(0, 0, 73, 73, 0x00, 0x00);
        r.heightmap = [this](uint16_t rel) { return hm(rel); };
    }
    World(const World&) = delete;
    void player(uint8_t x = 0x10, uint8_t y = 0x10, uint8_t sx = 8, uint8_t sy = 8, uint16_t z = 0, uint8_t dir = DIR_NE) {
        SpawnSpec s;
        s.x = x; s.y = y; s.subX = sx; s.subY = sy; s.z = z; s.rot = dir; s.size = 8; s.height = 0x1F;
        Spawn(r, 0, s);
        CalcSpriteHitbox(r, kPlayer);
    }
    uint32_t sprite(int slot, SpawnSpec s) {
        Spawn(r, slot, s);
        CalcSpriteHitbox(r, uint32_t(slot) * SPRITE_SIZE);
        return uint32_t(slot) * SPRITE_SIZE;
    }
    uint16_t w(uint32_t a) const { return r.w(a); }
    uint8_t b(uint32_t a) const { return r.b(a); }
};
static SpawnSpec at(uint8_t x, uint8_t y, uint8_t sx = 8, uint8_t sy = 8, uint16_t z = 0) {
    SpawnSpec s; s.x = x; s.y = y; s.subX = sx; s.subY = sy; s.z = z; return s;
}

// ---------------------------------------------------------------------------
static void test_CalcSpriteHitbox() {
    World w;
    // X=$10 Y=$12 Sub 8/8 size 8 Height $10 Z $20 (loadroomsprites.asm:605-652):
    // CentreX = $10<<4 + 8 = $108; CentreY = $12<<4 + 8 = $128.
    // XStart = $108-8+1 = $101, XEnd = $101+8+8-2 = $10F; Y: $121..$12F.
    // ZEnd = $10 + $20 - 1 = $2F. HMO = $D192 + $12*148 + $10*2 = $D192+$A68+$20 = $DC1A.
    SpawnSpec s = at(0x10, 0x12, 8, 8, 0x20);
    s.height = 0x10;
    w.hm.set(0x10, 0x12, 0x13, 0x0C);  // cell byte0 $13 (raft|height 3), type ladder NE
    uint32_t a = w.sprite(1, s);
    CHECK_EQ(w.w(a + off::CentreX), 0x108);
    CHECK_EQ(w.w(a + off::CentreY), 0x128);
    CHECK_EQ(w.w(a + off::HitBoxXStart), 0x101);
    CHECK_EQ(w.w(a + off::HitBoxXEnd), 0x10F);
    CHECK_EQ(w.w(a + off::HitBoxYStart), 0x121);
    CHECK_EQ(w.w(a + off::HitBoxYEnd), 0x12F);
    CHECK_EQ(w.w(a + off::HitBoxZEnd), 0x2F);
    CHECK_EQ(w.w(a + off::HeightmapOffset), 0xDC1A);
    // GroundHeight word = heightmap word at that cell = $130C (:621-622)
    CHECK_EQ(w.w(a + off::GroundHeight), 0x130C);
    // Mushroom ($1C): ZEnd = Z (:630-632)
    s.graphic = SpriteB_Mushroom;
    a = w.sprite(2, s);
    CHECK_EQ(w.w(a + off::HitBoxZEnd), 0x20);
    // add.b SubX (:610): X=$0F, SubX=$18 (out of range on purpose): $F0+$18 = $108, but only
    // the low byte is written: d0 = ($00F0 & $FF00) | $08 = $0008.
    s = at(0x0F, 0x10, 0x18, 8, 0);
    a = w.sprite(3, s);
    CHECK_EQ(w.w(a + off::CentreX), 0x0008);
    // Head after load (word add, :626-629): Z $F8, Height $1F -> ZEnd $F8+$1F-1 = $116 (not $16)
    w.player(0x10, 0x10, 8, 8, 0xF8);
    CHECK_EQ(w.w(kPlayer + off::HitBoxZEnd), 0x116);
}

static void test_CollisionDetect() {
    World w;
    w.player();  // box X/Y $101..$10F, Z 0..$1E
    // Sprite 1: X=$10 SubX 6 -> CentreX $106+$10 = $116, XStart $116-8+1 = $10F = player XEnd:
    // inclusive overlap (collision.asm:23-26 bhi/bcs).
    SpawnSpec s = at(0x11, 0x10, 6, 8, 0);
    s.height = 0x10;
    w.sprite(1, s);
    w.r.Terminate(2);
    CollResult cr = CollisionDetect(w.r, 0);
    CHECK(cr.carry);
    CHECK_EQ(cr.a0, 0x80);
    // SubX 7 -> XStart $110 > $10F: no overlap. Loop then stops at the terminator in slot 2:
    // d7 = 2*$80 = $100 (:21-22 with d7 = slot offset).
    s.subX = 7;
    w.sprite(1, s);
    cr = CollisionDetect(w.r, 0);
    CHECK(!cr.carry);
    CHECK_EQ(cr.d7, 0x100);
    // Z: sprite Z = player ZEnd+1 = $1F -> d5 ($1E) < Z ($1F): no overlap (:33-34).
    s.subX = 6; s.z = 0x1F;
    w.sprite(1, s);
    CHECK(!CollisionDetect(w.r, 0).carry);
    // Sprite ZEnd == player Z: sprite Z = -$10 wraps... use player Z $10 and sprite Z 1, Height $10:
    // ZEnd = $10 = player Z -> d6 ($10) > ZEnd ($10)? no -> overlap.
    w.player(0x10, 0x10, 8, 8, 0x10);
    s.z = 1;
    w.sprite(1, s);
    CHECK(CollisionDetect(w.r, 0).carry);
    w.player();
    s.z = 0;
    uint32_t a = w.sprite(1, s);
    // StateFlags != 0: skipped (:36-37) but a1 still records it (:35)
    w.r.sb(a + off::StateFlags, 0x01);
    cr = CollisionDetect(w.r, 0);
    CHECK(!cr.carry);
    CHECK_EQ(cr.a1, 0x80);
    w.r.sb(a + off::StateFlags, 0x00);
    // Rider exemption: SpriteUnderneath == mover (0) -> CollisionDetect skips (:38-39),
    // CheckForCollision does not (collision.asm:55-97).
    w.r.sw(a + off::SpriteUnderneath, 0x0000);
    CHECK(!CollisionDetect(w.r, 0).carry);
    CHECK(CheckForCollision(w.r, 0).carry);
    // Terminator before the overlapping slot: slot 1 X word negative -> stop at d7 = $80.
    w.r.Terminate(1);
    w.sprite(2, s);
    cr = CheckForCollision(w.r, 0);
    CHECK(!cr.carry);
    CHECK_EQ(cr.d7, 0x80);
}

static void test_NonHostile_perRelease() {
    for (int rel = 0; rel < 2; ++rel) {
        World w(rel == 0 ? Config::US() : Config::JP());
        w.player();
        SpawnSpec s = at(0x10, 0x10);
        s.height = 0x10;
        s.interact = 0x80;  // hostile
        uint32_t a = w.sprite(1, s);
        w.r.sw(a + off::ItemDropProbability, 0x0001);  // sentinel: tree / spiked ball
        w.r.sb(a + off::GoldOrChestContents, 0x00);
        w.r.Terminate(2);
        // FIX_COLL_1 (US=1, JP=0; collision.asm:143-149): sentinel hostile stays solid only with the fix.
        CHECK_EQ(CollisionDetectNonHostile(w.r, w.c).carry, rel == 0);
        // Ordinary hostile (gold 5): ignored in both releases.
        w.r.sb(a + off::GoldOrChestContents, 0x05);
        CHECK(!CollisionDetectNonHostile(w.r, w.c).carry);
        // Non-hostile: solid in both.
        w.r.sb(a + off::InteractFlags, 0x00);
        CHECK(CollisionDetectNonHostile(w.r, w.c).carry);
    }
}

static void test_GetClearanceAbove_and_JumpRise() {
    World w;
    w.player();  // head (ZEnd) = $1E
    w.r.Terminate(1);
    // No sprite: d5 = $FFFF -> subq.b -> $FFFE -> - $1E = $FFE0 (gravity.asm:204, :233-234)
    CHECK_EQ(GetClearanceAbove(w.r, kPlayer), 0xFFE0);
    SpawnSpec s = at(0x10, 0x10, 8, 8, 0x30);
    s.height = 0x10;
    w.sprite(1, s);
    w.r.Terminate(2);
    // Sprite Z $30: d5 = $30 -> $2F -> $2F - $1E = $11
    CHECK_EQ(GetClearanceAbove(w.r, kPlayer), 0x11);
    // subq.b borrow quirk: head $F0 (player Z $D2), sprite Z $100: $100 -> ($100 & $FF00) | $FF = $1FF;
    // $1FF - $F0 = $10F (a word subtract would give $F).
    w.player(0x10, 0x10, 8, 8, 0xD2);
    CHECK_EQ(w.w(kPlayer + off::HitBoxZEnd), 0xF0);
    s.z = 0x100;
    w.sprite(1, s);
    CHECK_EQ(GetClearanceAbove(w.r, kPlayer), 0x10F);
    // SF_CARRIED sprite ignored (:211-212)
    w.r.sb(0x80 + off::StateFlags, 0x40);
    CHECK_EQ(GetClearanceAbove(w.r, kPlayer), uint16_t(0xFFFE - 0xF0));

    // HandleJumpRise apex test (playerjump.asm:33-55): frame 0 rises 4.
    // Gap 3 (sprite Z = head + 4 = $22 -> $21 - $1E = 3): 4 > 3 -> apex, no rise,
    // FallRate &= $60, JumpRate &= $E0.
    w.player();
    s.z = 0x22;
    w.sprite(1, s);
    w.r.sb(kPlayer + off::FallRate, 0x85);
    w.r.sb(kPlayer + off::JumpRate, 0x00);
    HandleJumpRise(w.r, kPlayer, 0);
    CHECK_EQ(w.w(kPlayer + off::Z), 0);
    CHECK_EQ(w.b(kPlayer + off::FallRate), 0x00);  // $85 & $60
    // Gap 4 (sprite Z $23): 4 > 4 is false -> rise 4: Z 4, ZEnd $22, JumpRate 1, FallRate |= $80.
    s.z = 0x23;
    w.sprite(1, s);
    HandleJumpRise(w.r, kPlayer, 0);
    CHECK_EQ(w.w(kPlayer + off::Z), 4);
    CHECK_EQ(w.w(kPlayer + off::HitBoxZEnd), 0x22);
    CHECK_EQ(w.b(kPlayer + off::JumpRate), 0x01);
    CHECK_EQ(w.b(kPlayer + off::FallRate), 0x80);
    // Frame $0B (last): rise 1, d0 -> $0C, not < $0C -> apex path: FallRate & $60, JumpRate & $E0
    w.r.Terminate(1);
    w.r.sb(kPlayer + off::JumpRate, 0x0B);
    HandleJumpRise(w.r, kPlayer, 0x0B);
    CHECK_EQ(w.w(kPlayer + off::Z), 5);
    CHECK_EQ(w.b(kPlayer + off::JumpRate), 0x00);
    CHECK_EQ(w.b(kPlayer + off::FallRate), 0x00);
}

static void test_Gravity() {
    World w;
    w.player();
    SpawnSpec s = at(0x14, 0x14, 8, 8, 0x20);
    s.height = 0x10;
    uint32_t a = w.sprite(1, s);
    w.r.Terminate(2);
    // FallAcceleration 1,1,1,2,2,2,2,3,3,3,4,4,4 (gravity.asm:58-61): from Z $20 the cumulative
    // fall is 1,2,3,5,7,9,11,14,17,20,24,28 -> Z after 12 frames = $20-$1C = 4.
    // Frame 13: d2 = 4, drop = 4, 4 > 4 false -> d0 = 0, fall 4 -> Z 0, FallRate 0 (:42-53).
    uint16_t expectZ[13] = {0x1F, 0x1E, 0x1D, 0x1B, 0x19, 0x17, 0x15, 0x12, 0x0F, 0x0C, 0x08, 0x04, 0x00};
    for (int f = 0; f < 13; ++f) {
        uint16_t d = ApplyGravity(w.r, a);
        CHECK_EQ(w.w(a + off::Z), expectZ[f]);
        CHECK_EQ(d, (f == 0 ? 0x20 : expectZ[f - 1]) - expectZ[f]);
    }
    CHECK_EQ(w.b(a + off::FallRate), 0x00);
    CHECK_EQ(w.w(a + off::HitBoxZEnd), 0x0F);
    CHECK(w.b(a + off::Action1) & (1 << ACTB_FALL));
    // At Z == g_RoomMinHeight (0) ProcessGravity returns at once (:24-27)
    CHECK_EQ(ApplyGravity(w.r, a), 0);

    // A sprite settles on another: slot 2 above slot 1 (ZEnd $F) at Z $14:
    // GetSpriteFloorUnder -> $F+1 = $10, drop 4: falls 1,1,1 then d2 = 2 > drop 1 -> fall 1, rate 0.
    s.z = 0x14;
    uint32_t b2 = w.sprite(2, s);
    w.r.Terminate(3);
    uint16_t expect2[4] = {0x13, 0x12, 0x11, 0x10};
    for (int f = 0; f < 4; ++f) { ApplyGravity(w.r, b2); CHECK_EQ(w.w(b2 + off::Z), expect2[f]); }
    CHECK_EQ(w.b(b2 + off::FallRate), 0);
    CHECK_EQ(ApplyGravity(w.r, b2), 0);  // drop 0 -> d2 = 0 -> no move (:46)
    // StateFlags != 0 support is not a floor (gravity.asm:184-185): hide slot 1's flags -> slot 2 falls.
    w.r.sb(a + off::StateFlags, 0x01);
    CHECK_EQ(ApplyGravity(w.r, b2), 1);
    w.r.sb(a + off::StateFlags, 0x00);

    // FallRate bit 7 = no gravity (:28-29)
    s.z = 0x30; s.fallRate = 0x80;
    uint32_t c3 = w.sprite(3, s);
    w.r.Terminate(4);
    CHECK_EQ(ApplyGravity(w.r, c3), 0);

    // GetHighestFloorUnder ignores floors above d7 = Z (gravity.asm:142-146): sprite at Z $08 over
    // cells of height 1 ($10) and 0 -> floor 0, drop 8.
    World v;
    v.player();
    SpawnSpec t = at(0x14, 0x14, 0, 8, 0x08);  // CentreX $140: box X $139..$147 -> cells $13,$14
    t.height = 0x10;
    v.hm.set(0x13, 0x14, 0x01);
    uint32_t d = v.sprite(1, t);
    v.r.Terminate(2);
    CHECK_EQ(GetDropDistance(v.r, d), 8);
    CHECK_EQ(v.b(d + off::FloorHeight), 0);
    // Cached FloorHeight when MovedDirFlags & $0F == 0 (:69-73): FloorHeight $10, Z $08 ->
    // d5 = $08 - $10 = $FFF8 (uint16 wrap) > d2 (1) -> falls 1 to Z 7.
    v.r.sb(d + off::MovedDirFlags, 0xF0);
    v.r.sb(d + off::FloorHeight, 0x10);
    CHECK_EQ(GetDropDistance(v.r, d), 0xFFF8);
    v.r.sb(d + off::FallRate, 0);
    ProcessGravity(v.r, d);
    CHECK_EQ(v.w(d + off::Z), 7);
}

static void test_ValidateSpritePosition_threshold() {
    // Player over a cell of height $D ($D0), Z 0 (gravity.asm:241-255).
    // No sprites: CheckForCollision stops at the terminator in slot 1, d7 = $0080.
    // d7 = $00xx | ROM[$FF] = $00C8 (US): floor $D0 > $C8 is ignored -> d4 = 0 -> valid.
    for (int rel = 0; rel < 2; ++rel) {
        World w(rel == 0 ? Config::US() : Config::JP());
        w.hm.set(0x10, 0x10, 0x0D);
        w.player();
        w.r.Terminate(1);
        CHECK(!ValidateSpritePosition(w.r, w.c, kPlayer).carry);
        // One sprite elsewhere: terminator in slot 2, d7 = $0100 -> threshold $01C8 (US) / $01C2 (JP):
        // floor $D0 counts -> $D0 > Z 0 -> invalid, a1 = 0 (floor case).
        SpawnSpec s = at(0x20, 0x20);
        w.sprite(1, s);
        w.r.Terminate(2);
        ValidateResult v = ValidateSpritePosition(w.r, w.c, kPlayer);
        CHECK(v.carry);
        CHECK_EQ(v.a1, kRomZero);
    }
    // Height $C ($C0) with no sprites: $C0 <= $C8 (US) counts -> invalid; JP ($C2) also counts.
    // Height $C with ROM byte $C2 vs a cell of $C8? Heights are multiples of $10, so $C2 vs $C8
    // never differs: both thresholds lie between $C0 and $D0.
    World w;
    w.hm.set(0x10, 0x10, 0x0C);
    w.player();
    w.r.Terminate(1);
    CHECK(ValidateSpritePosition(w.r, w.c, kPlayer).carry);
    // Barrier bit $40 under the player -> invalid regardless of height (:250-251)
    World b;
    b.hm.set(0x10, 0x10, 0x40);
    b.player();
    b.r.Terminate(1);
    CHECK(ValidateSpritePosition(b.r, b.c, kPlayer).carry);
    // $20 (NPC barrier) is not in the player's mask ($40) but is in a sprite's ($60) (:96-103)
    World n;
    n.hm.set(0x10, 0x10, 0x20);
    n.player(0x20, 0x20);
    SpawnSpec s = at(0x10, 0x10);
    n.sprite(1, s);
    n.r.Terminate(2);
    CHECK(ValidateSpritePosition(n.r, n.c, 0x80).carry);
    n.player(0x10, 0x10);
    n.r.sb(0x80, 0x30);  // move the sprite away (X byte) and recompute
    CalcSpriteHitbox(n.r, 0x80);
    CHECK(!ValidateSpritePosition(n.r, n.c, kPlayer).carry);
}

static void test_FindSpriteUnderneath() {
    World w;
    // Rider = player at Z $10, box X/Y $101..$10F, size 8 -> d0 = Z-1 = $F.
    w.player(0x10, 0x10, 8, 8, 0x10);
    // Slot 1: CentreX $10F (X $10, SubX $F), box X $108..$116, Y $101..$10F, Z 0, Height $10 -> ZEnd $F.
    //   ox = min($116-$101, $10F-$108) = min($15, 7) = 7; oy = min($E, $E) = $E.
    //   7 < 8 -> score 7+$E = $15 (gravity.asm:295-327).
    SpawnSpec s = at(0x10, 0x10, 0x0F, 8, 0);
    s.height = 0x10;
    w.sprite(1, s);
    // Slot 2: CentreX $100 (X $10, SubX 0): box $F9..$107: ox = min($107-$101, $10F-$F9) = 6 -> score $14.
    s.subX = 0;
    w.sprite(2, s);
    w.r.Terminate(3);
    CHECK_EQ(FindSpriteUnderneath(w.r, kPlayer), 0x80);  // largest score wins
    CHECK_EQ(w.r.scratch1800, 0x15);
    // Slot 2 fully under (centre $108): ox = oy = $E >= 8 -> returns slot 2 at once even though
    // slot 1 was scanned first (:314-319).
    s.subX = 8;
    w.sprite(2, s);
    CHECK_EQ(FindSpriteUnderneath(w.r, kPlayer), 0x100);
    // Tie on score: strictly greater replaces (bls, :324-325) -> the earlier slot keeps it.
    s.subX = 0x0F;
    w.sprite(2, s);  // same box as slot 1 -> score $15 again
    CHECK_EQ(FindSpriteUnderneath(w.r, kPlayer), 0x80);
    // ZEnd must be exactly Z-1 (:281-282): lower slot 1 by 1 and slot 2 -> none.
    w.r.sw(0x80 + off::HitBoxZEnd, 0x0E);
    w.r.sw(0x100 + off::HitBoxZEnd, 0x0E);
    CHECK_EQ(FindSpriteUnderneath(w.r, kPlayer), 0xFFFF);
    // No StateFlags test: a hidden support still counts.
    w.r.sw(0x80 + off::HitBoxZEnd, 0x0F);
    w.r.sb(0x80 + off::StateFlags, 0x01);
    CHECK_EQ(FindSpriteUnderneath(w.r, kPlayer), 0x80);
}

static void test_FindAndValidateSpritesUnderneath() {
    World w;
    w.player();  // ZEnd $1E
    // Slot 1: hostile, BehavParam 1, attack $0300, on the player's head (Z $1F):
    //   FindSpriteUnderneath(slot1): d0 = $1E = player ZEnd; ox = oy = $E >= 8 -> 0 (player).
    //   Store 0 -> Z flag -> hostile -> QueueContactDamage(slot 1) (playermovement.asm:1155-1160).
    SpawnSpec s = at(0x10, 0x10, 8, 8, 0x1F);
    s.height = 0x10; s.interact = 0x80; s.behavParam = 0x0001; s.attack = 0x0300;
    w.sprite(1, s);
    // Slot 2: static (BehavParam 0, not liftable) also on the head -> not scanned, $FFFF (:1168-1172).
    s.interact = 0; s.behavParam = 0; s.attack = 0;
    w.sprite(2, s);
    w.r.sw(0x100 + off::SpriteUnderneath, 0x1234);
    // Slot 3: liftable on the head, but parked by its Y byte ($7F) -> $FFFF (:1166-1167).
    s.interact = 0x20;
    w.sprite(3, s);
    w.r.sb(0x180 + off::Y, 0x7F);
    // Slot 4: liftable, BehavParam 0 -> scanned (:1170-1172): stands on the player too.
    w.sprite(4, s);
    w.r.Terminate(5);
    FindSpritesUnderneath(w.r);
    CHECK_EQ(w.w(kPlayer + off::SpriteUnderneath), 0xFFFF);  // player: d0 = $FFFF, nothing has ZEnd $FFFF
    CHECK_EQ(w.w(0x80 + off::SpriteUnderneath), 0x0000);
    CHECK_EQ(w.w(0x100 + off::SpriteUnderneath), 0xFFFF);
    CHECK_EQ(w.w(0x180 + off::SpriteUnderneath), 0xFFFF);
    CHECK_EQ(w.w(0x200 + off::SpriteUnderneath), 0x0000);
    CHECK_EQ(w.r.playerPendingHit, 0x80);
    CHECK_EQ(w.w(kPlayer + off::AttackStrength), 0x0300);

    // ValidateSpritesUnderneath (:1181-1223): player standing on hostile slot 1 still overlapping
    // in XY -> damage again; slot 4 moved away in XY -> cleared. Z is not checked.
    World v;
    v.player(0x10, 0x10, 8, 8, 0x10);
    SpawnSpec h = at(0x10, 0x10);
    h.height = 0x10; h.interact = 0x80; h.attack = 0x0100;
    v.sprite(1, h);
    v.r.Terminate(2);
    v.r.sw(kPlayer + off::SpriteUnderneath, 0x80);
    v.r.sw(0x80 + off::Z, 0x00);  // Z irrelevant
    ValidateSpritesUnderneath(v.r);
    CHECK_EQ(v.w(kPlayer + off::SpriteUnderneath), 0x80);
    CHECK_EQ(v.r.playerPendingHit, 0x80);
    CHECK_EQ(v.w(kPlayer + off::AttackStrength), 0x0100);
    // Move slot 1 so its XStart ($111) > player XEnd ($10F): cleared.
    v.r.sw(0x80 + off::HitBoxXStart, 0x110);
    ValidateSpritesUnderneath(v.r);
    CHECK_EQ(v.w(kPlayer + off::SpriteUnderneath), 0xFFFF);
    // QueueContactDamage with attack 0 latches 0 and leaves PendingHit alone (:1229-1230)
    v.r.playerPendingHit = 0;
    v.r.sw(0x80 + off::AttackStrength, 0);
    QueueContactDamage(v.r, 0x80);
    CHECK_EQ(v.r.playerPendingHit, 0);
    CHECK_EQ(v.w(kPlayer + off::AttackStrength), 0);
}

static void test_MoveWithPlatformZ() {
    World w;
    // Support slot 1 was at Z $10 (ZEnd $1F) with the player on top at Z $20; it fell 3:
    // Z $0D, ZEnd $1C, Action1 FALL. d7 = $20 - $1C - 1 = 3 != 0 (playermovement.asm:60-63).
    // GetDropDistance(player): floor 0; sprite floor = $1C+1 = $1D -> d5 = $20-$1D = 3.
    // d7 = (d7 & $FF00) | 3 -> player Z $1D, ZEnd $3E-3 = $3B; _viewDropZ(3).
    w.player(0x10, 0x10, 8, 8, 0x20);
    SpawnSpec s = at(0x10, 0x10, 8, 8, 0x0D);
    s.height = 0x10;
    uint32_t a = w.sprite(1, s);
    w.r.Terminate(2);
    w.r.sw(kPlayer + off::SpriteUnderneath, 0x80);
    w.r.sb(a + off::Action1, 1 << ACTB_FALL);
    MoveWithPlatformZ(w.r);
    CHECK_EQ(w.w(kPlayer + off::Z), 0x1D);
    CHECK_EQ(w.w(kPlayer + off::HitBoxZEnd), 0x3B);
    CHECK_EQ(w.r.viewDrop, 3);
    // Already on top (Z == ZEnd+1): d7 = 0 -> nothing
    MoveWithPlatformZ(w.r);
    CHECK_EQ(w.w(kPlayer + off::Z), 0x1D);
    // Jump branch (:47-55): support rises to ZEnd $1F: d7 = $1F - $1D + 1 = 3 -> Z $20, ZEnd $3E
    w.r.sb(a + off::Action1, 1 << ACTB_JUMP);
    w.r.sw(a + off::HitBoxZEnd, 0x1F);
    MoveWithPlatformZ(w.r);
    CHECK_EQ(w.w(kPlayer + off::Z), 0x20);
    CHECK_EQ(w.w(kPlayer + off::HitBoxZEnd), 0x3E);
    CHECK_EQ(w.r.viewRise, 3);
    // Not riding: nothing
    w.r.sw(kPlayer + off::SpriteUnderneath, 0xFFFF);
    w.r.sw(a + off::HitBoxZEnd, 0x30);
    MoveWithPlatformZ(w.r);
    CHECK_EQ(w.w(kPlayer + off::Z), 0x20);
}

static void test_Movement_entities() {
    // Player at ($108,$108) moving NE (controller UP|RIGHT = $09 -> HandleUpRight, playermovement.asm:135).
    // Probe: speed 2, YStart $101 -> $FF: old bit3 0, new bit3 1 -> CheckWallNE (flat: passes) -> _neClip.
    // Slot 1 at CentreY $F8 (Y $0F SubY 8): box Y $F1..$FF overlaps the probe ($FF..$10D) -> blocked.
    {
        World w;
        w.player(0x10, 0x10, 8, 8, 0, DIR_SW);
        SpawnSpec s = at(0x10, 0x0F);
        s.height = 0x10;
        uint32_t a = w.sprite(1, s);
        w.r.Terminate(2);
        w.r.controller1 = 0x09;
        HandleDirectionalInput(w.r, w.c);
        CHECK(!(w.r.playerStatus & (1 << STATUS_COLLIDED)));     // unprobed YStart $101 > $FF
        CHECK_EQ(w.w(kPlayer + off::HitBoxYStart), 0x101);       // reverted (:313-322)
        CHECK_EQ(w.w(kPlayer + off::CentreY), 0x108);
        CHECK_EQ(w.b(kPlayer + off::RotationAndSize) & DIR_MASK, DIR_NE);  // _neFinish still faces NE
        CHECK(w.b(kPlayer + off::Action1) & (1 << ACTB_WALK_NE));
        CHECK_EQ(w.r.playerPendingHit, 0);
        // Hostile collider: QueueContactDamage (:309-311)
        w.r.sb(a + off::InteractFlags, 0x80);
        w.r.sw(a + off::AttackStrength, 0x0200);
        HandleDirectionalInput(w.r, w.c);
        CHECK_EQ(w.r.playerPendingHit, 0x80);
        CHECK_EQ(w.w(kPlayer + off::AttackStrength), 0x0200);
        // Rider exemption: slot 1 standing on the player is not an obstacle (collision.asm:38-39):
        // commit -> CentreY $106, SubY 6, Y byte unchanged ($08 -> $06: bit3 1 -> 0), YStart $FF.
        w.r.sb(a + off::InteractFlags, 0x00);
        w.r.sw(a + off::SpriteUnderneath, 0x0000);
        HandleDirectionalInput(w.r, w.c);
        CHECK_EQ(w.w(kPlayer + off::CentreY), 0x106);
        CHECK_EQ(w.b(kPlayer + off::SubY), 6);
        CHECK_EQ(w.b(kPlayer + off::Y), 0x10);
        CHECK_EQ(w.w(kPlayer + off::HitBoxYStart), 0xFF);
        CHECK_EQ(w.w(kPlayer + off::HitBoxYEnd), 0x10D);
    }
    // Y cell change on commit (:338-346): CentreY $121 -> $11F with speed 2: old bit3 ($21) 0, new ($1F) 1
    // -> Y byte $12 -> $11, HMO -= $94, GroundHeight reloaded from the new cell.
    {
        World w;
        w.hm.set(0x10, 0x11, 0x00, 0x05);
        w.player(0x10, 0x12, 8, 1);  // CentreY $121, YStart $11A
        w.r.Terminate(1);
        uint16_t hmo = w.w(kPlayer + off::HeightmapOffset);
        w.r.controller1 = 0x09;
        HandleDirectionalInput(w.r, w.c);
        CHECK_EQ(w.w(kPlayer + off::CentreY), 0x11F);
        CHECK_EQ(w.b(kPlayer + off::Y), 0x11);
        CHECK_EQ(w.w(kPlayer + off::HeightmapOffset), uint16_t(hmo - 0x94));
        CHECK_EQ(w.b(kPlayer + off::GroundType), 0x05);
    }
    // Starting overlapped (STATUS_COLLIDED) with a non-hostile sprite:
    // US (FIX_COLL_2): _neCollide -> _neHurtPush -> NonHostile finds it -> blocked.
    // JP: _neCollide -> _neCommit: walks out (:299-304).
    for (int rel = 0; rel < 2; ++rel) {
        World w(rel == 0 ? Config::US() : Config::JP());
        w.player();
        SpawnSpec s = at(0x10, 0x10);
        s.height = 0x10;
        w.sprite(1, s);
        w.r.Terminate(2);
        w.r.controller1 = 0x09;
        HandleDirectionalInput(w.r, w.c);
        CHECK(w.r.playerStatus & (1 << STATUS_COLLIDED));
        CHECK_EQ(w.w(kPlayer + off::CentreY), rel == 0 ? 0x108 : 0x106);
    }
    // Hurt timer: CollisionDetectNonHostile even without COLLIDED; hostile sentinel blocks only with FIX_COLL_1
    // (US blocks; JP passes).
    for (int rel = 0; rel < 2; ++rel) {
        World w(rel == 0 ? Config::US() : Config::JP());
        w.player();
        SpawnSpec s = at(0x10, 0x0F);
        s.height = 0x10; s.interact = 0x80; s.attack = 0x0100;
        uint32_t a = w.sprite(1, s);
        w.r.sw(a + off::ItemDropProbability, 1);
        w.r.Terminate(2);
        w.r.playerHurtTimer = 5;
        w.r.controller1 = 0x09;
        HandleDirectionalInput(w.r, w.c);
        CHECK_EQ(w.w(kPlayer + off::CentreY), rel == 0 ? 0x108 : 0x106);
        CHECK_EQ(w.r.playerPendingHit, rel == 0 ? 0x80 : 0);
    }
    // SF_HALF_SPEED commit (:325-329): speed 2 -> 1, probe reverted by 1: box moved 1, centre moved 1.
    {
        World w;
        w.player();
        w.r.sb(kPlayer + off::StateFlags, 1 << SF_HALF_SPEED);
        w.r.Terminate(1);
        w.r.controller1 = 0x0A;  // DOWN|RIGHT -> HandleDownRight (SE, +X)
        HandleDirectionalInput(w.r, w.c);
        CHECK_EQ(w.w(kPlayer + off::CentreX), 0x109);
        CHECK_EQ(w.w(kPlayer + off::HitBoxXEnd), 0x110);
        CHECK_EQ(w.b(kPlayer + off::RotationAndSize) & DIR_MASK, DIR_SE);
    }
    // Confusion (status bit 1): UP|RIGHT + $10 = $19 -> HandleDownLeft (:151)
    {
        World w;
        w.player();
        w.r.Terminate(1);
        w.r.playerStatus = 1 << STATUS_CONFUSION;
        w.r.controller1 = 0x09;
        HandleDirectionalInput(w.r, w.c);
        CHECK_EQ(w.w(kPlayer + off::CentreY), 0x10A);
        CHECK_EQ(w.b(kPlayer + off::RotationAndSize) & DIR_MASK, DIR_SW);
    }
}

static void test_Movement_wall_deflect_ladder() {
    // Deflect: player CentreX $50 (X 5, SubX 0) CentreY $58: box X $49..$57 (cells 4 and 5), Y $51..$5F.
    // NE probe: YStart $51 -> $4F crosses bit 3 -> CheckWallNE on row 4:
    //   first cell (4,4) height 2 -> d0 = 2; second (5,4) height 0 -> d1 = 0; d3 = Z>>4 = 0.
    //   0 < 2 -> carry (blocked), d5 = type of (4,4) = 0 (collision.asm:189-200).
    // _neBlocked: revert; SubX 0 -> (0+1)&$FE = 0 != 8 -> _neDeflect: speed 1; d5 != $0E;
    //   d3 >= d0? no; d3 >= d1? yes -> HandleDownRight (SE) at speed 1 (:276-286).
    // SE probe: XEnd $57 -> $58 (bit3 0 -> 1): bls -> _seClip -> no sprites -> commit CentreX $51.
    // _seFinish faces SE and sets WALK_SE; NE's finish never runs.
    {
        World w;
        w.hm.set(4, 4, 0x02);
        w.hm.set(5, 4, 0x00);
        w.player(5, 5, 0, 8);
        w.r.Terminate(1);
        w.r.controller1 = 0x09;
        HandleDirectionalInput(w.r, w.c);
        CHECK_EQ(w.r.playerSpeed, 1);
        CHECK_EQ(w.w(kPlayer + off::CentreX), 0x51);
        CHECK_EQ(w.w(kPlayer + off::HitBoxXStart), 0x4A);
        CHECK_EQ(w.w(kPlayer + off::HitBoxXEnd), 0x58);
        CHECK_EQ(w.w(kPlayer + off::CentreY), 0x58);
        CHECK_EQ(w.w(kPlayer + off::HitBoxYStart), 0x51);
        CHECK_EQ(w.b(kPlayer + off::RotationAndSize) & DIR_MASK, DIR_SE);
        CHECK_EQ(w.b(kPlayer + off::Action1), 1 << ACTB_WALK_SE);
    }
    // Ladder: player CentreX $58 (X 5, SubX 8) -> box X $51..$5F (one cell, 5); cell (5,4) height 2 blocks.
    // SubX 8 -> (8+1)&$FE = 8 and GroundType (cell (5,5) type) = $0C ladder NE (:239-247).
    // GetClearanceAbove = $FFE0 != 0 -> _neLadder: Z 1, ZEnd $1F, CLIMB, AnimationFrame 0,
    // AnimPhase $FF+1 = 0, facing NE, FallRate 0, _viewRiseZ(1).
    {
        World w;
        w.hm.set(5, 4, 0x02);
        w.hm.set(5, 5, 0x00, FLOOR_LADDER_NE);
        w.player(5, 5, 8, 8, 0, DIR_SW);
        w.r.Terminate(1);
        w.r.sb(kPlayer + off::FallRate, 0x07);
        w.r.controller1 = 0x09;
        HandleDirectionalInput(w.r, w.c);
        CHECK_EQ(w.w(kPlayer + off::Z), 1);
        CHECK_EQ(w.w(kPlayer + off::HitBoxZEnd), 0x1F);
        CHECK(w.b(kPlayer + off::QueuedAction) & (1 << ACTBH_CLIMB));
        CHECK_EQ(w.b(kPlayer + off::AnimPhase), 0x00);
        CHECK_EQ(w.b(kPlayer + off::RotationAndSize) & DIR_MASK, DIR_NE);
        CHECK_EQ(w.b(kPlayer + off::FallRate), 0);
        CHECK_EQ(w.r.viewRise, 1);
        CHECK_EQ(w.w(kPlayer + off::HitBoxYStart), 0x51);
    }
    // Ladder headroom: a sprite right above the head (Z = $1E+1 = $1F): gap = ($1F with subq.b -> $1E)
    // - $1E = 0 -> rts: no climb, no facing change, no walk bit (:248-251).
    {
        World w;
        w.hm.set(5, 4, 0x02);
        w.hm.set(5, 5, 0x00, FLOOR_LADDER_NE);
        w.player(5, 5, 8, 8, 0, DIR_SW);
        SpawnSpec s = at(5, 5, 8, 8, 0x1F);
        s.height = 0x10;
        w.sprite(1, s);
        w.r.Terminate(2);
        w.r.controller1 = 0x09;
        HandleDirectionalInput(w.r, w.c);
        CHECK_EQ(w.w(kPlayer + off::Z), 0);
        CHECK(!(w.b(kPlayer + off::QueuedAction) & (1 << ACTBH_CLIMB)));
        CHECK_EQ(w.b(kPlayer + off::RotationAndSize) & DIR_MASK, DIR_SW);
        CHECK_EQ(w.b(kPlayer + off::Action1), 0);
    }
}

static void test_MoveWithPlatform_raft() {
    // Riding a raft (slot 1, Speed 2, walking NE). Player at CentreX $58 CentreY $58, cell (5,4) is a
    // wall of height 2. The raft's GroundHeight has bit 4 (raft track), so _neBlocked is skipped
    // (:232-235) and the move is committed: CentreY $56; RIDING was set -> _neFinish leaves facing.
    World w;
    w.hm.set(5, 4, 0x02);
    w.hm.set(5, 5, 0x10);  // raft track under the raft
    w.player(5, 5, 8, 8, 0x10, DIR_SW);
    SpawnSpec s = at(5, 5, 8, 8, 0);
    s.height = 0x10; s.speed = 2;
    uint32_t a = w.sprite(1, s);
    w.r.Terminate(2);
    w.r.sb(a + off::Action1, 1 << ACTB_WALK_NE);
    w.r.sw(kPlayer + off::SpriteUnderneath, 0x80);
    w.r.sw(a + off::SpriteUnderneath, 0xFFFF);
    // The player stands on the raft: slot 1 would be in the way of a CollisionDetect only if it
    // overlapped in Z; player Z $10 > raft ZEnd $F, so no.
    MoveWithPlatform(w.r, w.c);
    CHECK_EQ(w.w(kPlayer + off::CentreY), 0x56);
    CHECK_EQ(w.b(kPlayer + off::RotationAndSize) & DIR_MASK, DIR_SW);
    CHECK(!(w.b(kPlayer + off::QueuedAction) & (1 << ACTBH_RIDING)));
    // Same, but the raft is not on a raft track: blocked by the wall, deflect: first and second cell
    // are the same cell (5,4) -> neither passable -> _neFinish (RIDING set -> facing kept).
    World v;
    v.hm.set(5, 4, 0x02);
    v.player(5, 5, 8, 8, 0x10, DIR_SW);
    a = v.sprite(1, s);
    v.r.Terminate(2);
    v.r.sb(a + off::Action1, 1 << ACTB_WALK_NE);
    v.r.sw(kPlayer + off::SpriteUnderneath, 0x80);
    MoveWithPlatform(v.r, v.c);
    CHECK_EQ(v.w(kPlayer + off::CentreY), 0x58);
}

static void test_ResetSpriteActions() {
    World w;
    w.player();
    SpawnSpec s = at(0x14, 0x14, 8, 8, 0x20);
    s.height = 0x10;
    uint32_t a1 = w.sprite(1, s);
    w.r.sw(a1 + off::QueuedAction, 0xFFFF);
    // Slot 2 parked by X byte $7F: skipped (playermovement.asm:877-878), but its actions are masked.
    uint32_t a2 = w.sprite(2, s);
    w.r.sb(a2 + off::X, 0x7F);
    w.r.sw(a2 + off::QueuedAction, 0xFFFF);
    // Slot 3: no gravity -> ProcessSpriteJump: JumpRate 0, bit 7 clear -> nothing.
    s.fallRate = 0x80;
    uint32_t a3 = w.sprite(3, s);
    // Slot 4: reviving mummy keeps attack bits ($6700, :864-868).
    s.fallRate = 0; s.type = SPR_MUMMY3;
    uint32_t a4 = w.sprite(4, s);
    w.r.sb(a4 + off::AICounter, 1);
    w.r.sw(a4 + off::QueuedAction, 0xFFFF);
    w.r.Terminate(5);
    ResetSpriteActions(w.r);
    CHECK_EQ(w.w(a1 + off::Z), 0x1F);
    CHECK_EQ(w.w(a1 + off::QueuedAction), 0x6010);  // $FFFF & $6000 | FALL
    CHECK_EQ(w.w(a2 + off::Z), 0x20);
    CHECK_EQ(w.w(a2 + off::QueuedAction), 0x6000);
    CHECK_EQ(w.w(a3 + off::Z), 0x20);
    CHECK_EQ(w.b(a3 + off::Action1), 0);
    CHECK_EQ(w.w(a4 + off::QueuedAction), 0x6710);
    // Slot 3 with the jump latch (JumpRate bit 7): ProcessSpriteJump starts a rise (spritebehaviours.asm:2457-2462)
    w.r.sb(a3 + off::JumpRate, 0x80);
    ResetSpriteActions(w.r);
    CHECK_EQ(w.w(a3 + off::Z), 0x24);  // rise 4 at frame 0
    CHECK_EQ(w.b(a3 + off::JumpRate), 0x01);
    CHECK(w.b(a3 + off::Action1) & (1 << ACTB_JUMP));
}

static void test_InitSpritePositions() {
    World w;
    w.hm.set(0x14, 0x14, 0x20);  // NPC barrier
    w.r.ClearSpriteTable();
    SpawnSpec p;
    p.x = 0x10; p.y = 0x10; p.size = 8; p.height = 0x1F;
    Spawn(w.r, 0, p);
    SpawnSpec s = at(0x14, 0x14);
    s.height = 0x10;
    Spawn(w.r, 1, s);
    // A ghost on a barrier stays: a floor block leaves a1 = 0 (gravity.asm:262-265), so _chkGhost
    // tests InitSpriteGraphic(a1) = ROM byte $4B ($C8), not the sprite's own graphic (:583-586)
    w.r.sb(0x80 + off::InitSpriteGraphic, SpriteB_Ghost);
    Spawn(w.r, 2, s);                                       // in the ghost (the collider a1) -> parked
    Spawn(w.r, 3, s);
    w.r.sb(0x180 + off::InitSpriteGraphic, SpriteB_Ghost);
    w.r.sb(0x180 + off::StateFlags, 1);                     // hidden ghost -> not validated (:567-568)
    w.r.Terminate(4);
    InitSpritePositions(w.r, w.c);
    CHECK_EQ(w.b(0x80 + off::X), 0x14);
    CHECK_EQ(w.b(0x100 + off::X), 0x7F);
    CHECK_EQ(w.b(0x100 + off::Y), 0x7F);
    CHECK_EQ(w.b(0x100 + off::HitBoxXStart), 0x7F);  // high byte only (enemyaicommon.asm:14)
    CHECK_EQ(w.b(0x100 + off::HitBoxYStart), 0x01);  // Y box untouched: $148-8+1 = $141 -> high byte $01
    CHECK_EQ(w.b(0x180 + off::X), 0x14);
    CHECK_EQ(w.w(kPlayer + off::HitBoxZEnd), 0x1E);

    s = at(0x10, 0x10);
    s.height = 8;
    Spawn(w.r, 1, s);
    w.r.Terminate(2);
    InitSpritePositions(w.r, w.c);
    CHECK_EQ(w.w(kPlayer + off::Z), 8);
    CHECK_EQ(w.w(kPlayer + off::HitBoxZEnd), 38);
}

// SetPlayerArrivalZ (mapload.asm:194-243), then InitSprites' InitSpritePositions, as LoadRoom_0 runs
// them (:169-171). The player at (16,16) centre, height $1F.
static void test_SetPlayerArrivalZ() {
    // Mode 1 (a pit), g_RoomMaxHeight 0: d1 = 0 - 8 in a byte = $F8 (:195-198), FallRate $10
    // (:197, :242); _zApply's head is a byte add (:239-240): $F8 + $1F - 1 = $116 -> $0016. Then
    // InitSpritePositions' CalcSpriteHitbox on the player (loadroomsprites.asm:563, a word add):
    // $0116, before anything reads the byte add's.
    {
        World w;
        w.r.ClearSpriteTable();
        w.player(0x10, 0x10, 8, 8, 0x30);
        w.r.Terminate(1);
        w.r.roomMaxHeight = 0x00;
        SetPlayerArrivalZ(w.r, 1, 0xE0);
        CHECK_EQ(w.w(kPlayer + off::Z), 0xF8);
        CHECK_EQ(w.w(kPlayer + off::HitBoxZEnd), 0x0016);
        CHECK_EQ(w.b(kPlayer + off::FallRate), 0x10);
        InitSpritePositions(w.r, w.c);
        CHECK_EQ(w.w(kPlayer + off::Z), 0xF8);
        CHECK_EQ(w.w(kPlayer + off::HitBoxZEnd), 0x0116);
        // Max $F0: Z $E8, head $E8 + $1E = $106 -> $0006, then $0106
        w.player(0x10, 0x10, 8, 8, 0x30);
        w.r.roomMaxHeight = 0xF0;
        SetPlayerArrivalZ(w.r, 1, 0xE0);
        CHECK_EQ(w.w(kPlayer + off::Z), 0xE8);
        CHECK_EQ(w.w(kPlayer + off::HitBoxZEnd), 0x0006);
        InitSpritePositions(w.r, w.c);
        CHECK_EQ(w.w(kPlayer + off::HitBoxZEnd), 0x0106);
    }
    // Mode 3 (a ladder, any mode but 0-2): the highest floor under them, cell height 2 -> $20
    // (GetHighestFloorUnder, :201-206), + 1 in a byte = $21 (:224); FallRate 0 (:225); head
    // $21 + $1E = $3F (:239-241).
    {
        World w;
        w.hm.set(0x10, 0x10, 0x02);
        w.player(0x10, 0x10, 8, 8, 0x05);
        w.r.sb(kPlayer + off::FallRate, 0x0A);
        SetPlayerArrivalZ(w.r, 3, 0);
        CHECK_EQ(w.w(kPlayer + off::Z), 0x21);
        CHECK_EQ(w.w(kPlayer + off::HitBoxZEnd), 0x3F);
        CHECK_EQ(w.b(kPlayer + off::FallRate), 0x00);
    }
    // Mode 0 (a door): Z $35 over FloorHeight $10 keeps its $25 (:229-232) over the new floor,
    // cell height 3 -> $30 (:233-234): Z $55, FloorHeight $30; FallRate kept (:235); head $73
    {
        World w;
        w.hm.set(0x10, 0x10, 0x03);
        w.player(0x10, 0x10, 8, 8, 0x35);
        w.r.sb(kPlayer + off::FloorHeight, 0x10);
        w.r.sb(kPlayer + off::FallRate, 0x07);
        SetPlayerArrivalZ(w.r, 0, 0);
        CHECK_EQ(w.w(kPlayer + off::Z), 0x55);
        CHECK_EQ(w.b(kPlayer + off::FloorHeight), 0x30);
        CHECK_EQ(w.b(kPlayer + off::FallRate), 0x07);
        CHECK_EQ(w.w(kPlayer + off::HitBoxZEnd), 0x73);
    }
    // Mode 2 (an elevator): Z $E1 in a room whose top was $E0 (d3): d2 = 1 (:211-212); the cell's
    // height byte 1 << 4 = $10 is FloorHeight (:213-216); Z $10 + 1 + 7 = $18 (:217-220, :238);
    // FallRate kept; head $18 + $1E = $36
    {
        World w;
        w.hm.set(0x10, 0x10, 0x01);
        w.player(0x10, 0x10, 8, 8, 0xE1);
        w.r.sb(kPlayer + off::FallRate, 0x03);
        SetPlayerArrivalZ(w.r, 2, 0xE0);
        CHECK_EQ(w.w(kPlayer + off::Z), 0x18);
        CHECK_EQ(w.b(kPlayer + off::FloorHeight), 0x10);
        CHECK_EQ(w.b(kPlayer + off::FallRate), 0x03);
        CHECK_EQ(w.w(kPlayer + off::HitBoxZEnd), 0x36);
    }
}

static void test_FloorTransitions() {
    World w;
    w.hm.set(0x10, 0x10, 0x01, FLOOR_PIT);
    w.player(0x10, 0x10, 8, 8, 0x10);  // GroundHeight $01 -> $10 == Z: standing (floortypes.asm:534-541)
    w.r.roomFallDest = 0x0100;
    FloorTransitionResult t = ProcessFloorTypeRiding(w.r);
    CHECK(t.kind == FloorTransition::PitFall);
    CHECK(t.fallSound);  // SpriteUnderneath $FFFF -> SND_Fall (:298-301)
    w.r.sw(kPlayer + off::SpriteUnderneath, 0x80);
    t = ProcessFloorTypeRiding(w.r);
    CHECK(t.kind == FloorTransition::PitFall);
    CHECK(!t.fallSound);
    w.r.roomFallDest = 0xFFFF;
    CHECK(ProcessFloorTypeRiding(w.r).kind == FloorTransition::None);
    // Not standing on the pit floor -> HandleFloorElevator (:291-292)
    w.r.sw(kPlayer + off::Z, 0xA1);
    w.r.roomMaxHeight = 0xA0;
    w.r.roomClimbDest = 0x0200;
    CHECK(ProcessFloorTypeRiding(w.r).kind == FloorTransition::Elevator);  // $A1 > $A0 and riding
    w.r.sw(kPlayer + off::SpriteUnderneath, 0xFFFF);
    CHECK(ProcessFloorTypeRiding(w.r).kind == FloorTransition::None);       // elevator needs riding (:316-317)
    // Elevator floor proper, Z low byte compare: Z $1A0 -> byte $A0 <= $A0 -> none
    w.r.sb(kPlayer + off::GroundType, FLOOR_ELEVATOR);
    w.r.sw(kPlayer + off::SpriteUnderneath, 0x80);
    w.r.sw(kPlayer + off::Z, 0x1A0);
    CHECK(ProcessFloorTypeRiding(w.r).kind == FloorTransition::None);
    // Ladder cell (floortypes.asm:335-367). Ladder NW at ($10,$10) level 1, pit in the +X cell:
    // Z $10 == $01 << 4 (standing) -> HandleFloorPit; SND_Fall unless riding (:298-301).
    World l;
    l.hm.set(0x10, 0x10, 0x01, FLOOR_LADDER_NW);
    l.hm.set(0x11, 0x10, 0x01, FLOOR_PIT);
    l.player(0x10, 0x10, 8, 8, 0x10);
    l.r.roomFallDest = 0x0100;
    l.r.roomMaxHeight = 0x40;
    t = ProcessFloorTypeRiding(l.r);
    CHECK(t.kind == FloorTransition::PitFall);
    CHECK(t.fallSound);
    l.r.sw(kPlayer + off::SpriteUnderneath, 0x80);
    t = ProcessFloorTypeRiding(l.r);
    CHECK(t.kind == FloorTransition::PitFall);
    CHECK(!t.fallSound);
    // No pit beside it (+X cell normal, +Y cell normal) -> nothing (:367)
    l.hm.set(0x11, 0x10, 0x01, 0);
    CHECK(ProcessFloorTypeRiding(l.r).kind == FloorTransition::None);
    // Pit in the +Y cell ($94 bytes on, :359-366) -> the pit again
    l.hm.set(0x10, 0x11, 0x01, FLOOR_PIT);
    CHECK(ProcessFloorTypeRiding(l.r).kind == FloorTransition::PitFall);
    // Z low byte $41 > max $40 with a climb destination -> the room above (:336-348)
    l.r.sw(kPlayer + off::Z, 0x41);
    l.r.roomClimbDest = 0x0200;
    CHECK(ProcessFloorTypeRiding(l.r).kind == FloorTransition::Climb);
    // $40 is not above $40 (bls): back to _ladderChkPit, and Z $40 != $10 -> HandleFloorElevator:
    // $40 <= $40 -> none (:313-315)
    l.r.sw(kPlayer + off::Z, 0x40);
    CHECK(ProcessFloorTypeRiding(l.r).kind == FloorTransition::None);
}

// The floors that lead to other rooms, floortypes.asm:64-225, with PlaybackInput
// (playbackinput.asm:7-22), ProcessControlScript (gameloop.asm:69-104) and CheckForDoorNE/NW
// (doors.asm:15-100). The InputPlayback bytes here are test data of the table's shape (sequences
// 0-3, each to its $80): the scenarios read the release's from its ROM.
static bool LoggedSound(const Ram& r, uint8_t id) {
    for (const std::string& e : r.log) if (e == "Sound:" + std::to_string(id)) return true;
    return false;
}
static void test_DoorFloors() {
    const std::vector<uint8_t> playback = {0x0A, 0x12, 0x80, 0x05, 0x11, 0x80, 0x09, 0x11, 0x80, 0x06, 0x12, 0x80};
    {
        // NE doorway at ($10,$10), level 0: only once SubY is under 7 (:65-66 bcc), then the walk
        // through (sequence 2, :73-76), the latch and the turn (:129-130) and SND_Door (:146-147)
        World w;
        w.r.inputPlayback = playback;
        w.hm.set(0x10, 0x10, 0x00, FLOOR_DOOR_NE);
        w.player(0x10, 0x10, 8, 7);
        CHECK(ProcessFloorType(w.r).kind == FloorTransition::None);
        CHECK(w.r.log.empty());
        w.player(0x10, 0x10, 8, 6);
        CHECK(ProcessFloorType(w.r).kind == FloorTransition::Door);
        CHECK(LoggedSound(w.r, SND_Door));
        CHECK(!LoggedSound(w.r, SND_DoorLock));
        CHECK_EQ(w.r.controllerPlayback, 0x0911);
        CHECK_EQ(w.r.prevGroundHeight, FLOOR_DOOR_NE);
        CHECK(w.r.playerStatus & (1 << STATUS_FLIP_DIR));
        // The walk: 16 frames of up-right, then the pad's again as the $80 ends it (:77-79, :91)
        int held = 0;
        for (int f = 0; f < 20; ++f) {
            ProcessControlScript(w.r, CTRLBF_B);
            if (w.r.controller1 == 0x09) ++held;
        }
        CHECK_EQ(held, 16);
        CHECK_EQ(w.r.controllerPlayback, 0);
        CHECK_EQ(w.r.controller1, CTRLBF_B);
    }
    {
        // A door's graphic: the run of NE door cells back along -X to its near corner ($0F,$10),
        // whose DoorTable entry is found: SND_DoorLock, then Sleep 6 (:67-70), so DoorWarp's sound
        // comes after the frame's VBlank
        World w;
        w.r.inputPlayback = playback;
        w.hm.set(0x0F, 0x10, 0x00, FLOOR_DOOR_NE);
        w.hm.set(0x10, 0x10, 0x00, FLOOR_DOOR_NE);
        int asked_x = -1, asked_y = -1;
        // (size 1, DoorSizes' {4, 1}: two columns of four blocks)
        w.r.doorAt = [&](uint8_t x, uint8_t y) { asked_x = x; asked_y = y; return x == 0x0F && y == 0x10 ? 1 : -1; };
        std::vector<uint16_t> cleared;
        w.r.clearForegroundBlock = [&](uint16_t offset) { cleared.push_back(offset); };
        w.player(0x10, 0x10, 8, 2);
        CHECK(ProcessFloorType(w.r).kind == FloorTransition::Door);
        CHECK_EQ(asked_x, 0x0F);
        CHECK_EQ(asked_y, 0x10);
        CHECK(LoggedSound(w.r, SND_DoorLock));
        CHECK(!LoggedSound(w.r, SND_Door));
        // _doorFound (doors.asm:103-133): the first block at row $10 - 4 - 0 (NE: + 0) = $0C and
        // column $0F - 4 - 0 + 1 = $0C, so $0C * $94 + $0C * 2; ClearDoorColumn's blocks $96 apart up
        // the column, the next column 2 bytes on (NE's d5)
        const std::vector<uint16_t> door_blocks{0x708, 0x79E, 0x834, 0x8CA, 0x70A, 0x7A0, 0x836, 0x8CC};
        CHECK(cleared == door_blocks);
    }
    {
        // NW: the run back along -Y to the corner ($10,$0F) at level 2, size 0 (one column of four);
        // row $0F - 4 - 2 + 1 = $0A, column $10 - 4 - 2 + 1 = $0B
        World w;
        w.r.inputPlayback = playback;
        w.hm.set(0x10, 0x0F, 0x02, FLOOR_DOOR_NW);
        w.hm.set(0x10, 0x10, 0x02, FLOOR_DOOR_NW);
        w.r.doorAt = [&](uint8_t x, uint8_t y) { return x == 0x10 && y == 0x0F ? 0 : -1; };
        std::vector<uint16_t> cleared;
        w.r.clearForegroundBlock = [&](uint16_t offset) { cleared.push_back(offset); };
        w.player(0x10, 0x10, 2, 8, 0x20);
        CHECK(ProcessFloorType(w.r).kind == FloorTransition::Door);
        const std::vector<uint16_t> door_blocks{0x5DE, 0x674, 0x70A, 0x7A0};
        CHECK(cleared == door_blocks);
        CHECK(LoggedSound(w.r, SND_DoorLock));
    }
    {
        // NW doorway: SubX under 7 (:116-117); sequence 1 whatever the playback (:124-125)
        World w;
        w.r.inputPlayback = playback;
        w.hm.set(0x10, 0x10, 0x00, FLOOR_DOOR_NW);
        w.player(0x10, 0x10, 7, 8);
        CHECK(ProcessFloorType(w.r).kind == FloorTransition::None);
        w.player(0x10, 0x10, 6, 8);
        CHECK(ProcessFloorType(w.r).kind == FloorTransition::Door);
        CHECK_EQ(w.r.controllerPlayback, 0x0511);
    }
    {
        // SE opening: past SubX 9 (:80-81 bls) facing SE (:82-85): no room change, the walk out
        // (sequence 0) and the turn; the latch first (:86)
        World w;
        w.r.inputPlayback = playback;
        w.hm.set(0x10, 0x10, 0x00, FLOOR_DOOR_SE);
        w.player(0x10, 0x10, 9, 8, 0, DIR_SE);
        CHECK(ProcessFloorType(w.r).kind == FloorTransition::None);
        CHECK_EQ(w.r.controllerPlayback, 0);
        w.player(0x10, 0x10, 10, 8, 0, DIR_NE);
        CHECK(ProcessFloorType(w.r).kind == FloorTransition::None);
        CHECK_EQ(w.r.controllerPlayback, 0);
        w.player(0x10, 0x10, 10, 8, 0, DIR_SE);
        CHECK(ProcessFloorType(w.r).kind == FloorTransition::None);
        CHECK_EQ(w.r.controllerPlayback, 0x0A12);
        CHECK_EQ(w.r.prevGroundHeight, FLOOR_DOOR_SE);
        CHECK(w.r.playerStatus & (1 << STATUS_FLIP_DIR));
        // A cutscene's held input ($00FE): latched, but no walk and no turn (:87-88)
        World h;
        h.r.inputPlayback = playback;
        h.hm.set(0x10, 0x10, 0x00, FLOOR_LOCKED_DOOR_SE);
        h.player(0x10, 0x10, 10, 8, 0, DIR_SE);
        h.r.controllerPlayback = 0x00FE;
        CHECK(ProcessFloorType(h.r).kind == FloorTransition::None);
        CHECK_EQ(h.r.controllerPlayback, 0x00FE);
        CHECK_EQ(h.r.prevGroundHeight, FLOOR_LOCKED_DOOR_SE);
        CHECK(!(h.r.playerStatus & (1 << STATUS_FLIP_DIR)));
    }
    {
        // SW opening (:96-110): held input skips the walk only; latch and turn either way
        World w;
        w.r.inputPlayback = playback;
        w.hm.set(0x10, 0x10, 0x00, FLOOR_DOOR_SW);
        w.player(0x10, 0x10, 8, 10, 0, DIR_SW);
        w.r.controllerPlayback = 0x00FE;
        CHECK(ProcessFloorType(w.r).kind == FloorTransition::None);
        CHECK_EQ(w.r.controllerPlayback, 0x00FE);
        CHECK(w.r.playerStatus & (1 << STATUS_FLIP_DIR));
        w.r.controllerPlayback = 0;
        CHECK(ProcessFloorType(w.r).kind == FloorTransition::None);
        CHECK_EQ(w.r.controllerPlayback, 0x0612);
    }
    {
        // FLOOR_DOOR: when the walk has 2 frames left (:188-189), unless the last floor latched
        // was a warp pad (:207-210)
        World w;
        w.hm.set(0x10, 0x10, 0x00, FLOOR_DOOR);
        w.player(0x10, 0x10);
        w.r.controllerPlayback = 0x0603;
        CHECK(ProcessFloorType(w.r).kind == FloorTransition::None);
        w.r.controllerPlayback = 0x0602;
        w.r.prevGroundHeight = FLOOR_WARP;
        CHECK(ProcessFloorType(w.r).kind == FloorTransition::None);
        w.r.prevGroundHeight = FLOOR_DOOR_SW;
        CHECK(ProcessFloorType(w.r).kind == FloorTransition::Door);
        CHECK_EQ(w.r.prevGroundHeight, FLOOR_DOOR);
        // Held input: not if the last floor latched was a doorway's (_chkCameFromDoor :176-183)
        w.r.log.clear();
        w.r.controllerPlayback = 0x00FE;
        CHECK(ProcessFloorType(w.r).kind == FloorTransition::None);
        w.r.prevGroundHeight = FLOOR_DOOR_SE;
        CHECK(ProcessFloorType(w.r).kind == FloorTransition::Door);
    }
    {
        // The edge exits: SubY (NE) or SubX (NW) under 8 (:195-202), not off a warp pad
        World w;
        w.hm.set(0x10, 0x10, 0x00, FLOOR_WARP_NE);
        w.player(0x10, 0x10, 8, 8);
        CHECK(ProcessFloorType(w.r).kind == FloorTransition::None);
        w.player(0x10, 0x10, 8, 7);
        w.r.prevGroundHeight = FLOOR_WARP;
        CHECK(ProcessFloorType(w.r).kind == FloorTransition::None);
        w.r.prevGroundHeight = 0;
        CHECK(ProcessFloorType(w.r).kind == FloorTransition::Door);
        World n;
        n.hm.set(0x10, 0x10, 0x00, FLOOR_WARP_NW);
        n.player(0x10, 0x10, 8, 3);
        CHECK(ProcessFloorType(n.r).kind == FloorTransition::None);
        n.player(0x10, 0x10, 7, 3);
        CHECK(ProcessFloorType(n.r).kind == FloorTransition::Door);
    }
    {
        // Stairs and warp pads: only standing on them (_chkStandingOnFloor :534-545)
        World w;
        w.hm.set(0x10, 0x10, 0x01, FLOOR_STAIRS);
        w.player(0x10, 0x10, 8, 8, 0x11);
        CHECK(ProcessFloorType(w.r).kind == FloorTransition::None);
        w.player(0x10, 0x10, 8, 8, 0x10);
        CHECK(ProcessFloorType(w.r).kind == FloorTransition::Stairs);
        CHECK(LoggedSound(w.r, SND_Door));
        World p;
        p.hm.set(0x10, 0x10, 0x00, FLOOR_WARP);
        p.player(0x10, 0x10);
        CHECK(ProcessFloorType(p.r).kind == FloorTransition::WarpPad);
        CHECK(LoggedSound(p.r, SND_WarpPad));
        CHECK_EQ(p.r.prevGroundHeight, FLOOR_WARP);
        CHECK(ProcessFloorType(p.r).kind == FloorTransition::None);  // latched: not again (:218-221)
        World t;
        t.hm.set(0x10, 0x10, 0x00, FLOOR_WARP);
        t.player(0x10, 0x10);
        t.r.treeWarpMusic = true;  // the tree warp's effect instead (:255-257)
        CHECK(ProcessFloorType(t.r).kind == FloorTransition::WarpPad);
        CHECK(!LoggedSound(t.r, SND_WarpPad));
        // A pad under a player who isn't standing on it (Z $04 over level 0): nothing, not even the
        // latch (:222-223 come before :224)
        World a;
        a.hm.set(0x10, 0x10, 0x00, FLOOR_WARP);
        a.player(0x10, 0x10, 8, 8, 0x04);
        a.r.prevGroundHeight = FLOOR_DOOR_SW;
        CHECK(ProcessFloorType(a.r).kind == FloorTransition::None);
        CHECK_EQ(a.r.prevGroundHeight, FLOOR_DOOR_SW);
        CHECK(a.r.log.empty());
    }
    {
        // SW opening past SubY 9 but not facing SW (:99-102): no walk, no latch, no turn
        for (uint8_t dir : {DIR_NE, DIR_SE, DIR_NW}) {
            World w;
            w.r.inputPlayback = playback;
            w.hm.set(0x10, 0x10, 0x00, FLOOR_DOOR_SW);
            w.player(0x10, 0x10, 8, 10, 0, dir);
            w.r.prevGroundHeight = FLOOR_DOOR_NE;
            CHECK(ProcessFloorType(w.r).kind == FloorTransition::None);
            CHECK_EQ(w.r.controllerPlayback, 0);
            CHECK_EQ(w.r.prevGroundHeight, FLOOR_DOOR_NE);
            CHECK(!(w.r.playerStatus & (1 << STATUS_FLIP_DIR)));
        }
    }
    {
        // Held input ($00FE) on the doorways: the NE one starts no walk (:73-74), the NW one has no
        // such test and overwrites the hold with sequence 1 (:123-125); both go on through the door
        World ne;
        ne.r.inputPlayback = playback;
        ne.hm.set(0x10, 0x10, 0x00, FLOOR_DOOR_NE);
        ne.player(0x10, 0x10, 8, 6);
        ne.r.controllerPlayback = 0x00FE;
        CHECK(ProcessFloorType(ne.r).kind == FloorTransition::Door);
        CHECK_EQ(ne.r.controllerPlayback, 0x00FE);
        CHECK(ne.r.playerStatus & (1 << STATUS_FLIP_DIR));
        World nw;
        nw.r.inputPlayback = playback;
        nw.hm.set(0x10, 0x10, 0x00, FLOOR_DOOR_NW);
        nw.player(0x10, 0x10, 6, 8);
        nw.r.controllerPlayback = 0x00FE;
        CHECK(ProcessFloorType(nw.r).kind == FloorTransition::Door);
        CHECK_EQ(nw.r.controllerPlayback, 0x0511);
        // The hold itself: the held buttons every frame, the timer never counted (gameloop.asm:72-74)
        nw.r.controllerPlayback = 0x09FE;
        for (int f = 0; f < 300; ++f) {
            ProcessControlScript(nw.r, CTRLBF_B);
            CHECK_EQ(nw.r.controller1, 0x09);
        }
        CHECK_EQ(nw.r.controllerPlayback, 0x09FE);
    }
    {
        // A sequence of two pairs (a copy of InputPlayback's sequence 4, 0A 11 05 02 80, after the
        // doors' four): the first pair's buttons for its $11 frames, the frame its timer runs out
        // included; that frame loads the next pair from g_InputPlaybackAddr and moves it on
        // (gameloop.asm:75-85); the second's for its 2 frames less the one that reads the $80, which
        // gets the pad (:77-79, :91, :96)
        World w;
        w.r.inputPlayback = playback;
        for (uint8_t b : {0x0A, 0x11, 0x05, 0x02, 0x80}) w.r.inputPlayback.push_back(b);
        PlaybackInput(w.r, 4);
        CHECK_EQ(w.r.controllerPlayback, 0x0A11);
        CHECK_EQ(w.r.inputPlaybackAddr, 14);
        std::vector<uint8_t> seen;
        for (int f = 0; f < 21; ++f) {
            ProcessControlScript(w.r, CTRLBF_B);
            seen.push_back(w.r.controller1);
            if (f == 16) {
                CHECK_EQ(w.r.controllerPlayback, 0x0502);
                CHECK_EQ(w.r.inputPlaybackAddr, 16);
            }
        }
        for (int f = 0; f < 17; ++f) CHECK_EQ(seen[f], 0x0A);
        CHECK_EQ(seen[17], 0x05);
        for (int f = 18; f < 21; ++f) CHECK_EQ(seen[f], CTRLBF_B);
        CHECK_EQ(w.r.controllerPlayback, 0);
    }
}

static void test_PickUp() {
    // Player ($108,$108) facing NE: _interactScanInit row 0 = {$1C,-1,$1E,$18}:
    // front line d2 = YStart-1 = $100; d3 = d2-1 = $FF; target field YEnd; lateral X:
    // a2 = XStart+3 = $104, a3 = XEnd-3 = $10C; d4 = Z 0, d5 = ZEnd $1E (playeractions.asm:468-491).
    // Slot 1 liftable at CentreY $F9 (Y $0F SubY 9): box Y $F2..$100 -> YEnd $100 = d2.
    World w;
    w.player();
    SpawnSpec s = at(0x10, 0x0F, 8, 9, 0);
    s.height = 0x10; s.interact = 0x20;
    w.sprite(1, s);
    w.r.Terminate(2);
    ScanInit si = InteractScanInit(w.r);
    CHECK_EQ(si.d2, 0x100);
    CHECK_EQ(si.d1, 0x1E);
    CHECK_EQ(si.a2, 0x104u);
    CHECK_EQ(si.a3, 0x10Cu);
    ActionResult res = CheckPickUpEntity(w.r, w.c);
    CHECK(res.event == ActionEvent::PickUp);
    CHECK_EQ(res.slot, 0x80);
    // Head raised by the target's Height: $1E + $10 = $2E (:589-592); CarriedEntity $80, controller cleared.
    CHECK_EQ(w.w(kPlayer + off::HitBoxZEnd), 0x2E);
    CHECK_EQ(w.r.carriedEntity, 0x80);
    CHECK_EQ(w.r.carryPhase, 1);
    CHECK_EQ(w.r.swordButtonMask, CTRLBF_AC);

    // Two candidates: slot 1 at Z 4, slot 2 (one unit further, YEnd $FF) at Z 0: lowest Z wins (:577-580).
    // Then a tie at Z 0 in slots 2 and 3: the later slot wins (bcs only skips d6 < Z).
    World v;
    v.player();
    s.z = 4;
    v.sprite(1, s);
    SpawnSpec s2 = at(0x10, 0x0F, 8, 8, 0);  // CentreY $F8: YEnd $FF = d3
    s2.height = 0x10; s2.interact = 0x20;
    v.sprite(2, s2);
    v.r.Terminate(3);
    res = CheckPickUpEntity(v.r, v.c);
    CHECK_EQ(res.slot, 0x100);
    World t;
    t.player();
    t.sprite(1, s);
    t.sprite(2, s2);
    t.sprite(3, s2);
    t.r.Terminate(4);
    res = CheckPickUpEntity(t.r, t.c);
    CHECK_EQ(res.slot, 0x180);

    // Talkable + liftable must face the player (:556-566): facing NE ($00) -> wants $80 -> skip.
    World f;
    f.player();
    SpawnSpec s3 = s;
    s3.z = 0; s3.interact = 0x30; s3.rot = DIR_NE;
    f.sprite(1, s3);
    f.r.Terminate(2);
    CHECK(CheckPickUpEntity(f.r, f.c).event == ActionEvent::None);
    f.r.sb(0x80 + off::RotationAndSize, uint8_t(DIR_SW | 8));
    CHECK(CheckPickUpEntity(f.r, f.c).event == ActionEvent::PickUp);

    // Hidden slots are not skipped by the front scan; BehavCmd $10 is (:544-549).
    World h;
    h.player();
    s3 = s; s3.z = 0; s3.stateFlags = 0x01;
    h.sprite(1, s3);
    h.r.Terminate(2);
    CHECK(CheckPickUpEntity(h.r, h.c).event == ActionEvent::PickUp);
    World h2;
    h2.player();
    s3.stateFlags = 0;
    uint32_t a = h2.sprite(1, s3);
    h2.r.sb(a + off::BehavCmd, BHV_THROWN_OBJECT);
    h2.r.Terminate(2);
    CHECK(CheckPickUpEntity(h2.r, h2.c).event == ActionEvent::None);

    // Raised head collides with a non-liftable sprite above (Z $20 > old head $1E, < new head $2E):
    // ValidateSpritePosition carry, a1 = that sprite -> head restored to $1E, not liftable -> none.
    World c;
    c.player();
    s.z = 0;
    c.sprite(1, s);
    SpawnSpec above = at(0x10, 0x10, 8, 8, 0x20);
    above.height = 0x10;
    c.sprite(2, above);
    c.r.Terminate(3);
    CHECK(CheckPickUpEntity(c.r, c.c).event == ActionEvent::None);
    CHECK_EQ(c.w(kPlayer + off::HitBoxZEnd), 0x1E);

    // A liftable sprite on the player's head (SpriteUnderneath == 0) comes first (:510-531).
    World u;
    u.player();
    u.sprite(1, s);  // front target
    SpawnSpec head = at(0x10, 0x10, 8, 8, 0x1F);
    head.height = 0x08; head.interact = 0x20;
    uint32_t hd = u.sprite(2, head);
    u.r.sw(hd + off::SpriteUnderneath, 0x0000);
    u.r.Terminate(3);
    res = CheckPickUpEntity(u.r, u.c);
    CHECK_EQ(res.slot, 0x100);
    CHECK_EQ(u.w(kPlayer + off::HitBoxZEnd), 0x26);  // $1E + 8
}

static void test_Chest() {
    World w;
    w.player();
    SpawnSpec s = at(0x10, 0x0F, 8, 9, 0);  // YEnd $100 = front line
    s.height = 0x10; s.graphic = SpriteB_Chest; s.interact = 0x01;
    uint32_t a = w.sprite(1, s);
    w.r.sb(a + off::GoldOrChestContents, 0x05);
    w.r.Terminate(2);
    w.r.controller1 = CTRLBF_C;
    ActionResult res = ProcessActionButton(w.r, w.c);
    CHECK(res.event == ActionEvent::Chest);
    CHECK_EQ(res.value, 0x05);
    // _chestOpenAnim: Height $18, ZEnd $F + 8 = $17 (playeractions.asm:998-1005)
    CHECK_EQ(w.b(a + off::Height), 0x18);
    CHECK_EQ(w.w(a + off::HitBoxZEnd), 0x17);
    CHECK_EQ(w.r.controller1, 0);
    // Inventory full (qty 9): the chest closes again: Height $10, ZEnd back to $F (:963-972, :1008-1015)
    World f;
    f.player();
    a = f.sprite(1, s);
    f.r.sb(a + off::GoldOrChestContents, 0x05);
    f.r.Terminate(2);
    res = CheckOpenChest(f.r, f.c, [](uint8_t) { return uint8_t(9); });
    CHECK(res.event == ActionEvent::Chest);
    CHECK_EQ(f.b(a + off::Height), 0x10);
    CHECK_EQ(f.w(a + off::HitBoxZEnd), 0x0F);
    // Already opened ($FF, bmi): none (:875-876); ProcessActionButton then falls to talk, then sword.
    World o;
    o.player();
    a = o.sprite(1, s);
    o.r.sb(a + off::GoldOrChestContents, 0xFF);
    o.r.Terminate(2);
    o.r.controller1 = CTRLBF_C;
    res = ProcessActionButton(o.r, o.c);
    CHECK(res.event == ActionEvent::SwordSwing);
    CHECK_EQ(o.r.swordSwingFrame, 1);
}

static void test_Talk() {
    // NPC 3 units ahead: target YEnd $FE = d2 + 2*(-1) (k = 2, playeractions.asm:660-671).
    // CentreY $F7 (Y $0F, SubY 7): YEnd $F7+7 = $FE.
    World w;
    w.player();
    SpawnSpec s = at(0x10, 0x0F, 8, 7, 0);
    s.height = 0x18; s.interact = 0x10; s.rot = DIR_NE;
    uint32_t a = w.sprite(1, s);
    w.r.sb(a + off::Dialogue, 0x14);  // speaker script id = $14 >> 2 = 5 (:722-724)
    w.r.sw(a + off::AnimationIndex, 0x0003);
    w.r.Terminate(2);
    uint8_t rotDuring = 0;
    uint16_t animDuring = 0;
    uint8_t dirtyDuring = 0xFF;
    ActionResult res = CheckTalk(w.r, w.c, [&](const ActionResult&) {
        rotDuring = w.b(a + off::RotationAndSize);
        animDuring = w.w(a + off::AnimationIndex);
        dirtyDuring = w.b(a + off::AnimCtrl) & 0x80;
    });
    CHECK(res.event == ActionEvent::Talk);
    CHECK_EQ(res.slot, 0x80);
    CHECK_EQ(res.value, 5);
    CHECK(res.turned);
    // Player NE ($00) -> NPC faces $00 ^ $80 = $80 (SW), size bits kept: $88.
    // Talk pose: ($80 + $40) & $80 = $80 -> AnimationIndex 4; hflip = $80 & $40 = 0 (:813-830).
    CHECK_EQ(rotDuring, 0x88);
    CHECK_EQ(animDuring, 4);
    // :733 and :740 call LoadSprites, which clears AC_FRAME_DIRTY (spriterender.asm:177-186,
    // :338-344): the bit _setNpcTalkPose sets (:829) is clear during the dialogue and on return,
    // so the frame's UpdateFrames does not reach _resetFrame (spriteanimation.asm:55-56).
    CHECK_EQ(dirtyDuring, 0);
    CHECK_EQ(w.b(a + off::AnimCtrl) & 0x80, 0);
    // Restored facing $08 and the pose for NE: ($00+$40)&$80 = 0 -> AnimationIndex 0 (not the old 3)
    CHECK_EQ(w.b(a + off::RotationAndSize), 0x08);
    CHECK_EQ(w.w(a + off::AnimationIndex), 0);
    CHECK_EQ(w.b(a + off::TileSource) & 0x08, 0);
    // 5 units ahead (YEnd $FC): out of range k = 0..3 -> none
    World far;
    far.player();
    SpawnSpec s5 = at(0x10, 0x0F, 8, 5, 0);
    s5.height = 0x18; s5.interact = 0x10;
    far.sprite(1, s5);
    far.r.Terminate(2);
    CHECK(CheckTalk(far.r, far.c).event == ActionEvent::None);
    // The last matching slot wins (:682, no Z ordering)
    World two;
    two.player();
    two.sprite(1, s);
    two.sprite(2, s);
    two.r.Terminate(3);
    CHECK_EQ(CheckTalk(two.r, two.c).slot, 0x100);
    // Counter: NPC behind a counter cell. Player cell (16,16); NE neighbour (16,15) has type $0E.
    // a6 += -$94 -> type $0E -> d2 += -1 << 4 = -16: front $100 -> $F0; NPC YEnd $F0 (CentreY $E9).
    World ctr;
    ctr.hm.set(0x10, 0x0F, 0x00, FLOOR_COUNTER);
    ctr.player();
    SpawnSpec sc = at(0x10, 0x0E, 8, 9, 0);  // CentreY $E9 -> YEnd $F0
    sc.height = 0x18; sc.interact = 0x10;
    ctr.sprite(1, sc);
    ctr.r.Terminate(2);
    CHECK_EQ(CheckTalk(ctr.r, ctr.c).slot, 0x80);
    World noctr;
    noctr.player();
    noctr.sprite(1, sc);
    noctr.r.Terminate(2);
    CHECK(CheckTalk(noctr.r, noctr.c).event == ActionEvent::None);
    // IF_NO_ROTATE: no turn (:725-726)
    World nr;
    nr.player();
    s.interact = 0x11;
    a = nr.sprite(1, s);
    nr.r.Terminate(2);
    res = CheckTalk(nr.r, nr.c);
    CHECK(res.event == ActionEvent::Talk);
    CHECK(!res.turned);
    CHECK_EQ(nr.b(a + off::RotationAndSize), 0x08);
    // Not while falling/jumping (:634-636)
    nr.r.sw(kPlayer + off::QueuedAction, 1 << ACTB_FALL);
    CHECK(CheckTalk(nr.r, nr.c).event == ActionEvent::None);
}

// LoadSprites' dirty bits (spriterender.asm:96-201): every sprite it visits ends with RF_LAYOUT_DIRTY
// clear, and AC_FRAME_DIRTY clear but for one SF_HIDDEN with RF_LAYOUT_DIRTY set (_offScreen lists
// it without clearing that, :179-182; LoadSpriteFrames skips a hidden one, :197-198)
static void test_LoadSpritesDirty() {
    World w;
    w.player();
    uint32_t a[4];
    for (int k = 0; k < 4; ++k) a[k] = w.sprite(k + 1, at(uint8_t(0x10 + 2 * k), 0x10));
    w.r.Terminate(5);
    for (int k = 0; k < 4; ++k) {
        w.r.sb(a[k] + off::AnimCtrl, uint8_t(w.b(a[k] + off::AnimCtrl) | 0x80));
        w.r.sb(a[k] + off::RenderFlags, uint8_t((k & 1) ? 0x80 : 0));         // RF_LAYOUT_DIRTY: 1, 3
        w.r.sb(a[k] + off::StateFlags, uint8_t((k & 2) ? 1 << SF_HIDDEN : 0));  // SF_HIDDEN: 2, 3
    }
    w.r.sb(kPlayer + off::AnimCtrl, uint8_t(w.b(kPlayer + off::AnimCtrl) | 0x80));
    w.r.sb(kPlayer + off::RenderFlags, 0x80);
    LoadSpritesClearDirty(w.r);
    CHECK_EQ(w.b(kPlayer + off::AnimCtrl) & 0x80, 0);
    CHECK_EQ(w.b(kPlayer + off::RenderFlags) & 0x80, 0);
    for (int k = 0; k < 4; ++k) {
        CHECK_EQ(w.b(a[k] + off::RenderFlags) & 0x80, 0);
        CHECK_EQ(w.b(a[k] + off::AnimCtrl) & 0x80, k == 3 ? 0x80 : 0);
    }
}

static void test_Signs() {
    struct Case { uint8_t type, dir; bool sign; uint8_t id; };
    // Bank A $11-$18 (:773-789): NW1-4 need dir $00, NE1-4 need dir $C0; id = (type-1) & 3.
    // Bank B $1E-$25 (:748-771): NW5-8 need $00, NE5-8 need $C0; id = ((type-$22) & 3) + 4.
    Case cases[] = {
        {0x11, DIR_NE, true, 0}, {0x14, DIR_NE, true, 3}, {0x11, DIR_NW, false, 0},
        {0x15, DIR_NW, true, 0}, {0x18, DIR_NW, true, 3}, {0x15, DIR_NE, false, 0},
        {0x1E, DIR_NE, true, 4}, {0x21, DIR_NE, true, 7}, {0x23, DIR_NW, true, 5},
        {0x25, DIR_SE, false, 0}, {0x19, DIR_NE, false, 0},
    };
    for (const Case& k : cases) {
        World w;
        w.player(0x10, 0x10, 8, 8, 0, k.dir);
        w.r.sb(kPlayer + off::GroundType, k.type);
        w.r.Terminate(1);
        ActionResult res = CheckTalk(w.r, w.c);
        CHECK_EQ(res.event == ActionEvent::Sign, k.sign);
        if (k.sign) CHECK_EQ(res.value, k.id);
    }
}

static void test_ActionButtonGating() {
    World w;
    w.player();
    w.r.Terminate(1);
    // Mask still holding A: g_SwordButtonMask & pad != 0 -> nothing (playeractions.asm:12-19)
    w.r.controller1 = 0x40;
    w.r.swordButtonMask = 0x40;
    CHECK(ProcessActionButton(w.r, w.c).event == ActionEvent::None);
    // Released then pressed again: mask & 0 = 0, next frame press -> sword
    w.r.controller1 = 0;
    ProcessActionButton(w.r, w.c);
    CHECK_EQ(w.r.swordButtonMask, 0);
    w.r.controller1 = 0x40;
    CHECK(ProcessActionButton(w.r, w.c).event == ActionEvent::SwordSwing);
    // Climbing: btst #4 on the action high byte -> nothing (:10-11)
    World c;
    c.player();
    c.r.Terminate(1);
    c.r.sb(kPlayer + off::QueuedAction, 1 << ACTBH_CLIMB);
    c.r.controller1 = 0x40;
    CHECK(ProcessActionButton(c.r, c.c).event == ActionEvent::None);
    // Curse: no swing (:33-34); LPA_NO_PICKUP skips the pick-up only (:23-24)
    World k;
    k.player();
    k.r.Terminate(1);
    k.r.playerStatus = 1 << STATUS_CURSE;
    k.r.controller1 = 0x40;
    CHECK(ProcessActionButton(k.r, k.c).event == ActionEvent::None);
    World l;
    l.player();
    SpawnSpec s = at(0x10, 0x0F, 8, 9, 0);
    s.height = 0x10; s.interact = 0x20;
    l.sprite(1, s);
    l.r.Terminate(2);
    l.r.lockPlayerActions = 1 << LPA_NO_PICKUP;
    l.r.controller1 = 0x40;
    CHECK(ProcessActionButton(l.r, l.c).event == ActionEvent::SwordSwing);
}

static void test_ProcessJumpAndFall() {
    World w;
    w.player();
    w.r.Terminate(1);
    // B pressed, latch clear: HandleJump -> rise 4 (frame 0), ACTB_JUMP set, view rise 4.
    w.r.controller1 = CTRLBF_B;
    ProcessJumpAndFall(w.r);
    CHECK_EQ(w.w(kPlayer + off::Z), 4);
    CHECK(w.b(kPlayer + off::Action1) & (1 << ACTB_JUMP));
    CHECK_EQ(w.r.jumpButtonLatch, CTRLBF_B);
    CHECK_EQ(w.r.viewRise, 4);
    // Next frame: FallRate bit 7 (set by the rise) blocks gravity; rise frame 1 = 4 -> Z 8.
    ProcessJumpAndFall(w.r);
    CHECK_EQ(w.w(kPlayer + off::Z), 8);
    // Rise table 4,4,3,3,3,2,2,2,2,1,1,1 = 28 over 12 frames; frame 12 ($0C) never runs.
    for (int i = 0; i < 10; ++i) ProcessJumpAndFall(w.r);
    CHECK_EQ(w.w(kPlayer + off::Z), 28);
    CHECK_EQ(w.b(kPlayer + off::FallRate) & 0x80, 0);  // apex path cleared it
}

int main() {
    test_CalcSpriteHitbox();
    test_CollisionDetect();
    test_NonHostile_perRelease();
    test_GetClearanceAbove_and_JumpRise();
    test_Gravity();
    test_ValidateSpritePosition_threshold();
    test_FindSpriteUnderneath();
    test_FindAndValidateSpritesUnderneath();
    test_MoveWithPlatformZ();
    test_Movement_entities();
    test_Movement_wall_deflect_ladder();
    test_MoveWithPlatform_raft();
    test_ResetSpriteActions();
    test_InitSpritePositions();
    test_SetPlayerArrivalZ();
    test_FloorTransitions();
    test_DoorFloors();
    test_PickUp();
    test_Chest();
    test_Talk();
    test_LoadSpritesDirty();
    test_Signs();
    test_ActionButtonGating();
    test_ProcessJumpAndFall();
    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
