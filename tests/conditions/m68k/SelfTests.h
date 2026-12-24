// tests/conditions/m68k/SelfTests.h: the oracle checked against results worked out by hand from
// the disassembly, for handlers of every kind (player position, sub-cell, Z, facing, action
// words, flags as bits and as byte masks, items through GetItemQtyAndMaxQty, chests through
// CheckIfChestOpened, entity hostility, health, parking, gravity, ground and floor, standing-on
// scans with the end of the list, the census and its 15-slot quirk, playback, the player's hurt
// timer, memory, and every side effect: sounds through trap #0, flag writes, HideSprite, the
// waiter's StateFlags, the player's CombatFlags, g_TriggerSprite2LastPos).
//
// Lines are code/scripthandling/triggeractions.asm's unless named. Each case runs twice, with
// different garbage in the registers EB_WaitForCondition leaves unset; the results must agree.
#pragma once

#include "ConditionOracle.h"

#include <initializer_list>
#include <iostream>
#include <string>

namespace cond_oracle
{
    class SelfTest
    {
    public:
        SelfTest(const Oracle& oracle_, std::ostream& out_) : oracle(oracle_), out(out_) {}

        int failures = 0;
        int checks = 0;

        struct W
        {
            uint32_t address;
            int size;
            uint32_t old_value, new_value;
        };

        Result Run(int id, const RamState& state, const std::string& what)
        {
            last = what;
            const Result a = oracle.Run(id, state);
            RunOptions other;
            other.register_fill = 0x5A5A0000u;
            const Result b = oracle.Run(id, state, other);
            Expect(a.SameEffects(b), "the result depends on registers the caller leaves unset");
            return a;
        }
        void Expect(bool condition, const std::string& what)
        {
            ++checks;
            if (!condition)
            {
                ++failures;
                out << "  FAIL " << oracle.Release() << ": " << last << ": " << what << "\n";
            }
        }
        // met / not met, and nothing written
        void Pure(int id, const RamState& state, bool met, const std::string& what)
        {
            const Result r = Run(id, state, what);
            Expect(r.met == met, std::string("expected ") + (met ? "met" : "not met") + ", got " + r.Describe());
            Expect(r.writes.empty(), "expected no writes, got " + r.Describe());
        }
        void Effects(int id, const RamState& state, bool met, std::initializer_list<W> writes,
                     std::initializer_list<QueuedSound> sounds, const std::string& what)
        {
            const Result r = Run(id, state, what);
            Expect(r.met == met, std::string("expected ") + (met ? "met" : "not met") + ", got " + r.Describe());
            bool same = r.writes.size() == writes.size();
            size_t i = 0;
            for (const W& w : writes)
            {
                if (same)
                {
                    const RamWrite& got = r.writes[i++];
                    same = got.address == w.address && got.size == w.size && got.old_value == w.old_value &&
                           got.new_value == w.new_value;
                }
            }
            Expect(same, "writes differ from the expected ones: got " + r.Describe());
            Expect(r.sounds == std::vector<QueuedSound>(sounds), "sounds differ: got " + r.Describe());
        }

        static RamState Blank()
        {
            RamState s;
            for (int n = 0; n < ram::SPRITE_SLOTS; ++n)
            {
                s.Sprite(n).SetStandingOnNothing();
            }
            return s;
        }

        void All()
        {
            PlayerPosition();
            Flags();
            Items();
            Entities();
            StandingOn();
            Census();
            SideEffects();
            Memory();
            PlayerState();
        }

        // $07 (169-172), $0E (264-277), $20 (515-529), $2F (718-725), $75 (1524-1533)
        void PlayerPosition()
        {
            RamState s = Blank();
            s.Player().SetCell(0x10, 0x0F);
            Pure(0x07, s, true, "$07 on row $0F");
            s.Player().SetCell(0x10, 0x10);
            Pure(0x07, s, false, "$07 on row $10");

            s = Blank();
            s.Player().SetCell(0x1D, 0x14).SetZ(0x40);
            Pure(0x0E, s, true, "$0E inside, at rest, Z $40");
            s.Player().SetJumpRate(1);
            Pure(0x0E, s, false, "$0E JumpRate 1 (tst.w FallRate covers both bytes)");
            s.Player().SetJumpRate(0).SetCell(0x1B, 0x14);
            Pure(0x0E, s, false, "$0E X $1B (bcs)");
            s.Player().SetCell(0x1E, 0x15);
            Pure(0x0E, s, true, "$0E the box's far corner $1E/$15");
            s.Player().SetCell(0x1F, 0x15);
            Pure(0x0E, s, false, "$0E X $1F (bhi)");
            s.Player().SetCell(0x1E, 0x15).SetZ(0x41);
            Pure(0x0E, s, false, "$0E Z $41");

            // Sprite 2 (entity 1): Action1 & $3F == 0; X < $15 or X == $15 and SubX < 8; Z low byte == floor
            s = Blank();
            s.Entity(1).SetCell(0x15, 0x30).SetSub(7, 8).SetZ(0x0020).SetFloorHeight(0x20);
            Pure(0x20, s, true, "$20 X $15 SubX 7");
            s.Entity(1).SetSub(8, 8);
            Pure(0x20, s, false, "$20 X $15 SubX 8 (bcc)");
            s.Entity(1).SetCell(0x14, 0x30).SetSub(0x0F, 8);
            Pure(0x20, s, true, "$20 X $14 any SubX");
            s.Entity(1).SetCell(0x16, 0x30).SetSub(0, 8);
            Pure(0x20, s, false, "$20 X $16 (bhi)");
            s.Entity(1).SetCell(0x15, 0x30).SetSub(0, 8).SetAction(0x0040);
            Pure(0x20, s, true, "$20 Action1 $40 masked off by $3F");
            s.Entity(1).SetAction(0x0001);
            Pure(0x20, s, false, "$20 Action1 1");
            s.Entity(1).SetAction(0).SetZ(0x0120);
            Pure(0x20, s, true, "$20 Z $0120: only the low byte is compared with the floor");
            s.Entity(1).SetZ(0x0021);
            Pure(0x20, s, false, "$20 Z $21 off the floor");

            s = Blank();
            s.Player().SetCell(0x23, 0x20).SetZ(0x0110);
            Pure(0x2F, s, true, "$2F X&$FE $22, Y&$FE $20, Z low byte $10");
            s.Player().SetZ(0x0111);
            Pure(0x2F, s, false, "$2F Z low byte $11");
            s.Player().SetCell(0x24, 0x20).SetZ(0x10);
            Pure(0x2F, s, false, "$2F X $24");

            s = Blank();
            s.Player().SetCell(0x36, 0x12).SetSub(7, 0);
            Pure(0x75, s, true, "$75 X $36 SubX 7 even row");
            s.Player().SetCell(0x36, 0x13);
            Pure(0x75, s, false, "$75 odd row (btst #0)");
            s.Player().SetCell(0x36, 0x12).SetSub(8, 0);
            Pure(0x75, s, false, "$75 SubX 8");
        }

        // $0A (205-218: byte mask $18 over flags $013/$014), $0B (225-234: mask $14 == $04), $3C (895-900),
        // $5F (1249-1254), $17 (393-398), $09 (193-198), $48 (1019-1022), $71 (1484-1487)
        void Flags()
        {
            RamState s = Blank();
            s.Player().SetCell(0x30, 0x15).SetSub(8, 6).SetU8(field::ROTATION_AND_SIZE, 0x05);
            s.SetFlag(0x012, true);
            Pure(0x0A, s, true, "$0A SubY 6 facing NE, $012 set");
            s.Player().SetSub(8, 7);
            Pure(0x0A, s, false, "$0A SubY 7 (bcc)");
            s.Player().SetSub(8, 6).SetU8(field::ROTATION_AND_SIZE, 0x45);
            Pure(0x0A, s, false, "$0A facing SE");
            s.Player().SetU8(field::ROTATION_AND_SIZE, 0x05);
            s.SetFlag(0x013, true);
            Pure(0x0A, s, false, "$0A $013 set");
            s.SetFlag(0x013, false);
            s.SetFlag(0x012, false);
            Pure(0x0A, s, false, "$0A $012 clear");

            s = Blank();
            s.Player().SetCell(0x16, 0x28).SetSub(0, 7);
            s.SetFlag(0x012, true);
            Pure(0x0B, s, true, "$0B SubY 7, $012 set, $014 clear");
            s.SetFlag(0x013, true);
            Pure(0x0B, s, true, "$0B ignores $013");
            s.SetFlag(0x014, true);
            Pure(0x0B, s, false, "$0B $014 set");
            s.SetFlag(0x014, false);
            s.Player().SetSub(0, 6);
            Pure(0x0B, s, false, "$0B SubY 6 (bcs)");

            s = Blank();
            Pure(0x3C, s, false, "$3C neither flag");
            s.SetFlag(0x0B7, true);
            Pure(0x3C, s, true, "$3C $0B7");
            s.SetFlag(0x0B7, false);
            s.SetFlag(0x008, true);
            Pure(0x3C, s, true, "$3C $008");

            s = Blank();
            s.ram.SetU8(ram::FLAGS + 1, 0x1F);
            Pure(0x5F, s, true, "$5F g_Flags+1 $1F");
            s.ram.SetU8(ram::FLAGS + 1, 0x0E);
            Pure(0x5F, s, false, "$5F g_Flags+1 $0E");

            s = Blank();
            s.SetPlayback(0x0A00);
            Pure(0x17, s, true, "$17 input $0A, $021 clear");
            s.SetFlag(0x021, true);
            Pure(0x17, s, false, "$17 $021 set");
            s.SetFlag(0x021, false);
            s.SetPlayback(0x0B00);
            Pure(0x17, s, false, "$17 input $0B");

            s = Blank();
            s.Player().SetCell(0x10, 0x30);
            Pure(0x09, s, true, "$09 row $30, playback word 0");
            s.SetPlayback(0x0001);
            Pure(0x09, s, false, "$09 playback timer 1");

            s = Blank();
            s.SetPlayback(0x01FE);
            Pure(0x48, s, true, "$48 timer $FE");
            Pure(0x71, s, false, "$71 word $01FE");
            s.SetPlayback(0x00FE);
            Pure(0x71, s, true, "$71 word $00FE");
            s.SetPlayback(0x00FD);
            Pure(0x48, s, false, "$48 timer $FD");
        }

        // GetItemQtyAndMaxQty (scriptfuncs_items.asm:47-65, 166-183): d1 = nibble - 1.
        // $3A (870-875, Armlet $1F: high nibble of g_Inventory+$0F), $72 (1492-1498, Key $32: low nibble
        // of +$19), $77 (1588-1603, Logs $2F), $86 (1738-1755, $37/$38/$39)
        void Items()
        {
            RamState s = Blank();
            Pure(0x3A, s, false, "$3A Armlet never carried");
            s.SetItemCount(0x1F, 0);
            Expect(s.ram.U8(ram::INVENTORY + 0x0F) == 0x10, "Armlet is the high nibble of g_Inventory+$0F");
            Pure(0x3A, s, true, "$3A Armlet carried, none left (nibble 1)");

            s = Blank();
            s.SetItemCount(0x32, 0);
            Pure(0x72, s, false, "$72 Key count 0 (beq)");
            s.SetItemCount(0x32, 1);
            Expect(s.ram.U8(ram::INVENTORY + 0x19) == 0x02, "Key is the low nibble of g_Inventory+$19");
            Pure(0x72, s, true, "$72 Key count 1");
            s.SetItemNibble(0x33, 0xF); // the neighbouring item's nibble
            Pure(0x72, s, true, "$72 the other nibble ignored");

            s = Blank();
            s.SetFlag(0x14D, true);
            s.Player().SetCell(0x14, 0x20);
            Pure(0x77, s, true, "$77 Logs never carried (bmi _met)");
            s.SetItemCount(0x2F, 1);
            Pure(0x77, s, true, "$77 one Log");
            s.SetItemCount(0x2F, 2);
            Pure(0x77, s, false, "$77 two Logs (bcc)");
            s.SetItemCount(0x2F, 0);
            s.SetFlag(0x159, true);
            Pure(0x77, s, false, "$77 $159 set");

            s = Blank();
            s.Player().SetCell(0x18, 0x16);
            s.SetItemCount(0x37, 0);
            s.SetItemCount(0x38, 0);
            s.SetItemCount(0x39, 0);
            Pure(0x86, s, true, "$86 all three carried");
            s.SetItemCount(0x39, -1);
            Pure(0x86, s, false, "$86 Gola's Fang never carried");
            s.SetItemCount(0x39, 3);
            s.Player().SetCell(0x19, 0x16);
            Pure(0x86, s, false, "$86 X $19 (bcc)");
        }

        // $43 (963-966), $6A (1397-1415), $37 (819-834, CheckIfChestOpened openchest.asm:24-32),
        // $22 (555-571), $00's test (33-46)
        void Entities()
        {
            RamState s = Blank();
            s.Sprite(9).SetHealth(0x63FF);
            Pure(0x43, s, true, "$43 sprite 9 health $63FF");
            s.Sprite(9).SetHealth(0x6400);
            Pure(0x43, s, false, "$43 health $6400");
            s.Sprite(9).SetHealth(0xFF00);
            Pure(0x43, s, false, "$43 health $FF00 (unsigned)");

            s = Blank();
            for (int n : {1, 2, 3, 4, 9, 10, 11, 12})
            {
                s.Sprite(n).SetCell(0x7F, 0x10);
            }
            Pure(0x6A, s, true, "$6A eight sprites X $7F");
            s.Sprite(10).SetCell(0x7E, 0x10);
            Pure(0x6A, s, false, "$6A sprite 10 X $7E");

            s = Blank();
            s.Sprite(3).SetChestIndex(0x2B);
            Pure(0x37, s, false, "$37 no chest open");
            s.SetChestOpened(0x2B, true);
            Expect(s.ram.U8(ram::CHEST_OPEN_FLAGS + 5) == 0x08, "chest $2B is g_ChestOpenFlags+5 bit 3");
            Pure(0x37, s, true, "$37 sprite 3's chest $2B open");
            s.Sprite(3).SetChestIndex(0x2C);
            Pure(0x37, s, false, "$37 sprite 3's chest $2C closed");
            s.Sprite(5).SetChestIndex(0x2B);
            Pure(0x37, s, false, "$37 sprite 5 is not looked at");
            s.Sprite(4).SetChestIndex(0x2B);
            Pure(0x37, s, true, "$37 sprite 4's chest");

            s = Blank();
            for (int n = 1; n <= 7; ++n)
            {
                s.Sprite(n).SetGroundType(0x4E).SetZ(static_cast<uint16_t>(0x0100 + n)).SetFloorHeight(static_cast<uint8_t>(n));
            }
            Pure(0x22, s, true, "$22 sprites 1-7 on ground $0E (masked by $3F), on their floors");
            s.Sprite(7).SetGroundType(0x0F);
            Pure(0x22, s, false, "$22 sprite 7 ground $0F");
            s.Sprite(7).SetGroundType(0x0E).SetFloorHeight(0);
            Pure(0x22, s, false, "$22 sprite 7 above its floor");
        }

        // $01 (69-86), $06 (146-163): SpriteUnderneath against a5 - Player_X; the scan stops at an
        // X word with bit 15 set
        void StandingOn()
        {
            RamState s = Blank();
            s.self_entity = 2; // sprite 3: $0180
            Pure(0x01, s, false, "$01 nothing on sprite 3");
            Pure(0x06, s, true, "$06 nothing on sprite 3");
            s.Player().SetStandingOn(s.Entity(2));
            Expect(s.Player().Underneath() == 0x0180, "sprite 3 is $0180");
            Pure(0x01, s, true, "$01 the player on sprite 3");
            Pure(0x06, s, false, "$06 the player on sprite 3");
            s.Player().SetStandingOnNothing();
            s.Sprite(5).SetStandingOn(s.Entity(2));
            Pure(0x01, s, true, "$01 sprite 5 on sprite 3");
            Pure(0x1E, s, false, "$1E sprite 5 on sprite 3");
            s.SetEntityCount(3);
            Pure(0x01, s, false, "$01 sprite 5 past the end of the list");
            Pure(0x1E, s, true, "$1E sprite 5 past the end of the list");
            s = Blank();
            s.self_entity = 0;
            s.Sprite(15).SetStandingOn(s.Entity(0));
            Pure(0x01, s, true, "$01 sprite 15 (the scan's last) on sprite 1");
        }

        // $02 (94-111) and $62 (1284-1302)
        void Census()
        {
            RamState s = Blank();
            s.SetEntityCount(3);
            Pure(0x02, s, true, "$02 three entities, none hostile");
            Pure(0x62, s, false, "$62 three entities, none hostile");
            s.Entity(1).SetHostile(true).SetHealth(0x0500);
            Pure(0x02, s, false, "$02 sprite 2 hostile, health 5");
            Pure(0x62, s, true, "$62 sprite 2 hostile, health 5");
            s.Entity(1).SetHealth(0xFF00);
            Pure(0x02, s, true, "$02 sprite 2 invincible (health high byte $FF)");
            Pure(0x62, s, false, "$62 sprite 2 invincible");
            s.Entity(1).SetHealth(0x0500).Park();
            Pure(0x02, s, true, "$02 sprite 2 parked at $7F7F");
            Pure(0x62, s, false, "$62 sprite 2 parked at $7F7F");
            s.Entity(1).SetCell(0x7F, 0x10);
            Pure(0x02, s, false, "$02 sprite 2 parked on X only counts as alive");
            Pure(0x62, s, true, "$62 sprite 2 parked on X only counts as alive");
            s.SetEntityCount(0);
            Pure(0x02, s, true, "$02 no entities");
            Pure(0x62, s, false, "$62 no entities");

            // 15 entities and no end marker: the scan looks at sprites 1-15, then dbf runs out
            // (1299-1302: dbf; bra.w _notMet)
            s = Blank();
            Pure(0x02, s, true, "$02 15 entities, none hostile");
            Pure(0x62, s, false, "$62 15 entities, none hostile");
            s.Sprite(15).SetHostile(true).SetHealth(0xFF00);
            Pure(0x02, s, true, "$02 15 entities, sprite 15 invincible");
            Pure(0x62, s, false, "$62 15 entities, sprite 15 invincible");
            s.Sprite(15).SetHealth(0x0100);
            Pure(0x02, s, false, "$02 15 entities, sprite 15 live (the scan's last)");
            Pure(0x62, s, true, "$62 15 entities, sprite 15 live (the scan's last)");
            s.SetEntityCount(14);
            Pure(0x02, s, true, "$02 14 entities: sprite 15 is past the end");
            Pure(0x62, s, false, "$62 14 entities: sprite 15 is past the end");
        }

        // $00 (33-61), $16 (376-387), $1A (423-430), $27 (620-632), $21 (535-551), $36 (794-815),
        // $38 (838-855, HideSprite enemyaicommon.asm:9-22), $76 (1539-1582). Trap #0: startup.asm:276-294.
        void SideEffects()
        {
            const uint32_t q = ram::SOUND_QUEUE;
            RamState s = Blank();
            for (int n = 1; n <= 6; ++n)
            {
                s.Sprite(n).SetFallRate(0x80);
            }
            Pure(0x00, s, false, "$00 no boulder has gravity");
            s.Sprite(4).SetFallRate(0x00);
            Effects(0x00, s, true,
                    {{0xFF54A0, 1, 0x80, 0x00}, {0xFF5520, 1, 0x80, 0x00}, {0xFF55A0, 1, 0x80, 0x00},
                     {0xFF5620, 1, 0x00, 0x00}, {0xFF56A0, 1, 0x80, 0x00}, {0xFF5720, 1, 0x80, 0x00}, {q, 2, 0, 0x59}},
                    {{0x59, q}}, "$00 sprite 4 has gravity: all six get it, and the rumble");
            s.SetFlag(0x156, true);
            Effects(0x00, s, true,
                    {{0xFF54A0, 1, 0x80, 0x00}, {0xFF5520, 1, 0x80, 0x00}, {0xFF55A0, 1, 0x80, 0x00},
                     {0xFF5620, 1, 0x00, 0x00}, {0xFF56A0, 1, 0x80, 0x00}, {0xFF5720, 1, 0x80, 0x00}},
                    {}, "$00 with $156 set: no rumble");

            s = Blank();
            s.self_entity = 3; // sprite 4
            s.Player().SetCell(0x18, 0x19).SetSub(6, 8);
            s.Entity(3).SetStateFlags(0x11);
            s.SetSoundQueue(0, 0x0041);
            Effects(0x16, s, true, {{q + 2, 2, 0, 0x59}, {0xFF5608, 1, 0x11, 0x01}}, {{0x59, q + 2}},
                    "$16: the rumble in the queue's first free slot, the waiter's StateFlags bit 4 cleared");
            for (int i = 0; i < 4; ++i)
            {
                s.SetSoundQueue(i, static_cast<uint16_t>(i + 1));
            }
            Effects(0x16, s, true, {{q + 6, 2, 4, 0x59}, {0xFF5608, 1, 0x11, 0x01}}, {{0x59, q + 6}},
                    "$16 with the queue full: the last slot is overwritten");
            s.Player().SetSub(7, 8);
            Pure(0x16, s, false, "$16 SubX 7");

            s = Blank();
            s.Player().SetCell(0x24, 0x00);
            Effects(0x1A, s, true, {{q, 2, 0, 0x16}}, {{0x16, q}}, "$1A Kayla's music");

            s = Blank();
            s.Player().SetCell(0x19, 0x0D);
            Effects(0x27, s, true, {{q, 2, 0, 0x16}, {0xFF5438, 1, 0x00, 0x02}}, {{0x16, q}},
                    "$27 music, then the player walks backwards (CombatFlags bit 1)");
            s.Player().SetCell(0x1A, 0x0D);
            Pure(0x27, s, false, "$27 X $1A");

            s = Blank();
            s.Entity(1).SetStandingOn(s.Sprite(4));
            Effects(0x21, s, true, {{0xFF1001, 1, 0x00, 0x04}}, {}, "$21 sprite 2 on sprite 4: flag $00A");
            s.Entity(1).SetStandingOn(s.Sprite(3));
            Effects(0x21, s, true, {{0xFF1001, 1, 0x00, 0x02}}, {}, "$21 sprite 2 on sprite 3: flag $009");
            s.Entity(1).SetStandingOn(s.Sprite(5));
            Effects(0x21, s, true, {{0xFF1001, 1, 0x00, 0x08}}, {}, "$21 sprite 2 on sprite 5: flag $00B");
            s.Entity(1).SetStandingOn(s.Sprite(6));
            Pure(0x21, s, false, "$21 sprite 2 on sprite 6");

            s = Blank();
            s.Player().SetCell(0x13, 0x15);
            Effects(0x36, s, false, {{0xFF1015, 1, 0x00, 0x10}}, {}, "$36 a listed tile: the latch $0AC is set, not met");
            s.Player().SetCell(0x13, 0x16);
            Pure(0x36, s, true, "$36 off the listed tiles");
            s.SetFlag(0x0AC, true);
            Pure(0x36, s, false, "$36 latched");

            s = Blank();
            for (int n = 2; n <= 4; ++n)
            {
                s.Sprite(n).SetHostile(true).SetCell(static_cast<uint8_t>(0x10 + n), 0x20).SetStateFlags(0x10);
            }
            std::initializer_list<W> hides = {
                {0xFF5508, 1, 0x10, 0x11}, {0xFF5500, 1, 0x12, 0x7F}, {0xFF5501, 1, 0x20, 0x7F}, {0xFF5514, 1, 0, 0x7F},
                {0xFF5516, 1, 0, 0x7F},    {0xFF5518, 1, 0, 0x7F},    {0xFF551A, 1, 0, 0x7F},
                {0xFF5588, 1, 0x10, 0x11}, {0xFF5580, 1, 0x13, 0x7F}, {0xFF5581, 1, 0x20, 0x7F}, {0xFF5594, 1, 0, 0x7F},
                {0xFF5596, 1, 0, 0x7F},    {0xFF5598, 1, 0, 0x7F},    {0xFF559A, 1, 0, 0x7F},
                {0xFF5608, 1, 0x10, 0x11}, {0xFF5600, 1, 0x14, 0x7F}, {0xFF5601, 1, 0x20, 0x7F}, {0xFF5614, 1, 0, 0x7F},
                {0xFF5616, 1, 0, 0x7F},    {0xFF5618, 1, 0, 0x7F},    {0xFF561A, 1, 0, 0x7F}};
            Effects(0x38, s, true, hides, {}, "$38 hides sprites 2-4 (StateFlags bit 0, then X, Y, CentreX/Y, HitBoxXStart/End $7F)");
            s.Sprite(1).SetHostile(true);
            Pure(0x38, s, false, "$38 sprite 1 hostile");

            s = Blank();
            s.Sprite(2).SetCell(0x0D, 0x10);
            s.Sprite(3).SetCell(0x0E, 0x10);
            s.Player().SetStandingOn(s.Sprite(3));
            Effects(0x76, s, true, {{0xFF1001, 1, 0x00, 0x08}}, {}, "$76 sprite 3 at $0E, the player on it: $00B set");
            s.Player().SetStandingOn(s.Sprite(2));
            s.SetFlag(0x00B, true);
            Effects(0x76, s, true, {{0xFF1001, 1, 0x08, 0x00}}, {}, "$76 the player on another: $00B cleared");
            s.Sprite(2).SetCell(0x0E, 0x10);
            s.Player().SetStandingOn(s.Sprite(3));
            s.SetFlag(0x00B, false);
            Effects(0x76, s, true, {{0xFF1001, 1, 0x00, 0x00}}, {}, "$76 sprite 2 at $0E decides first");
            s.Sprite(2).SetCell(0x0D, 0x10);
            s.Sprite(3).SetCell(0x0F, 0x10);
            Pure(0x76, s, false, "$76 none of sprites 2-5 at $0E");
        }

        // $74 (1513-1518)
        void Memory()
        {
            RamState s = Blank();
            s.Entity(1).SetCell(0x12, 0x34);
            s.SetTriggerSprite2LastPos(0x1234);
            Pure(0x74, s, false, "$74 sprite 2 where it was");
            s.SetTriggerSprite2LastPos(0x1235);
            Effects(0x74, s, true, {{ram::TRIGGER_SPRITE2_LAST_POS, 2, 0x1235, 0x1234}}, {}, "$74 sprite 2 moved");
        }

        // $11 (314-319), $33 (765-769), $58 (1178-1182), $8A (1800-1805)
        void PlayerState()
        {
            RamState s = Blank();
            s.Player().SetZ(8);
            Pure(0x11, s, true, "$11 Z 8, the action long 0");
            s.Player().SetPrevAction(0x0001);
            Pure(0x11, s, false, "$11 AnimAction1 1 (tst.l covers $2C-$2F)");
            Pure(0x15, s, false, "$15 the same");

            s = Blank();
            s.Player().SetAction(0x0010);
            Pure(0x33, s, true, "$33 action bit 4");
            Pure(0x58, s, true, "$58 action bit 4");
            s.Player().SetAction(0x0001);
            Pure(0x33, s, false, "$33 action bit 0");
            Pure(0x58, s, true, "$58 action bit 0");
            s.Player().SetAction(0x2000);
            Pure(0x33, s, true, "$33 action bit 13");
            Pure(0x58, s, false, "$58 action bit 13 (only Action1's low six bits)");

            s = Blank();
            Pure(0x8A, s, true, "$8A not hurt, no special animation");
            s.SetPlayerHurtTimer(1);
            Pure(0x8A, s, false, "$8A hurt");
            s.SetPlayerHurtTimer(0);
            s.SetPlayerAnimation(1);
            Pure(0x8A, s, false, "$8A special animation");
        }

    private:
        const Oracle& oracle;
        std::ostream& out;
        std::string last;
    };
} // namespace cond_oracle
