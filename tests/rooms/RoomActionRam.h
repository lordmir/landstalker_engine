// tests/rooms/RoomActionRam.h: the engine's room-action state (the spawn records, the arriving player,
// the flags, the playback word and the chain's inputs: src/rooms/SpawnWorld.h, RoomActions.h) mapped
// onto the game's work RAM as the room-action oracle runs it (RoomActionOracle.h), and back; and the
// comparison of a ROM run with the engine's.
//
// The records keep the sprite fields the chain reads or writes, each as the game's byte: X and Y
// (parked: $7F; the end of the list: X bit 7 set), SubX, SubY, Z, RotationAndSize (facing and size),
// Height, TileSource's palette select, StateFlags, SpriteGraphic, InteractFlags, CombatFlags' bits 0
// and 1, FallRate, SpriteType (Dialogue's low byte; its high bits kept), BehavParam and BehavCmd, and
// RenderFlags' RF_LAYOUT_DIRTY. HideSprite's other bytes (CentreX, CentreY, HitBoxXStart and
// HitBoxXEnd's high bytes, $7F) follow from a record parked by X and Y. What SetSpriteRotationAnimFlags
// writes besides (AnimationIndex, AnimationFrame, TileSource's flip, an ambush's AIState and
// CombatFlags $40) is the pose the engine works out as it places the entity (RoomEntities): the
// comparison checks that the engine asks for it (SpawnRecord::pose_refresh) exactly where the ROM
// wrote it, and leaves those bytes out of the byte-for-byte comparison.
#pragma once

#include "RoomActionOracle.h"

#include "SpawnRecord.h"
#include "rooms/RoomActions.h"
#include "state/GameState.h"

#include <sstream>
#include <string>
#include <vector>

namespace room_action_ram
{
    using namespace cond_oracle;
    namespace ro = room_action_oracle;

    constexpr uint8_t PARKED = 0x7F;
    constexpr uint8_t PALETTE_BITS = 0x60;  // TileSource's high byte: TSBF_PALETTE
    constexpr int PALETTE_SHIFT = 5;
    constexpr uint8_t HFLIP_BIT = 0x08;     // TS_HFLIP
    constexpr uint8_t COMBAT_KEPT = 0x03;   // CF_INVINCIBLE, CF_WALK_BACKWARDS: the record's
    constexpr uint8_t LAYOUT_DIRTY = 0x80;  // RF_LAYOUT_DIRTY
    constexpr uint16_t TYPE_BITS = 0x3FF;   // Dialogue & $3FF

    // HideSprite's MoveSpriteOffscreen bytes besides X and Y (enemyaicommon.asm:9-16)
    inline void ParkBytes(Body b)
    {
        b.SetU8(field::CENTRE_X, PARKED);
        b.SetU8(field::CENTRE_Y, PARKED);
        b.SetU8(field::HITBOX_X_START, PARKED);
        b.SetU8(field::HITBOX_X_END, PARKED);
    }

    // A state the records can hold: a slot parked by X and Y has HideSprite's other bytes too
    inline void Representable(RamState& s, int count)
    {
        for (int k = 0; k < count; ++k)
        {
            Body b = s.Entity(k);
            if (b.U8(field::X) == PARKED && b.U8(field::Y) == PARKED)
            {
                ParkBytes(b);
            }
        }
    }

    inline SpawnRecord Record(RamState& s, int k)
    {
        Body b = s.Entity(k);
        SpawnRecord r;
        const uint8_t x = b.U8(field::X);
        const uint8_t y = b.U8(field::Y);
        r.x = x;
        r.y = y;
        if (x & 0x80)
        {
            r.ends_list = true;
        }
        else if (x == PARKED)
        {
            r.parked = y == PARKED ? SpriteBody::Parked::XY : SpriteBody::Parked::X;
        }
        r.sub_x = b.U8(field::SUB_X);
        r.sub_y = b.U8(field::SUB_Y);
        r.z = b.U16(field::Z);
        const uint8_t rotation = b.U8(field::ROTATION_AND_SIZE);
        r.facing = rotation & SpriteBody::FACING_MASK;
        r.size = rotation & 0x3F;
        r.height = b.U8(field::HEIGHT);
        r.graphic = b.U8(ro::offset::SPRITE_GRAPHIC);
        r.type = b.U16(ro::offset::DIALOGUE) & TYPE_BITS;
        r.palette = static_cast<uint8_t>((b.U8(ro::offset::TILE_SOURCE) & PALETTE_BITS) >> PALETTE_SHIFT);
        r.interact = b.U8(field::INTERACT_FLAGS);
        r.state_flags = b.U8(field::STATE_FLAGS);
        r.combat = b.U8(field::COMBAT_FLAGS) & COMBAT_KEPT;
        r.fall_rate = b.U8(field::FALL_RATE);
        r.script.param = b.U8(ro::offset::BEHAV_PARAM);
        r.script.cmd = b.U8(ro::offset::BEHAV_CMD);
        r.layout_dirty = (b.U8(ro::offset::RENDER_FLAGS) & LAYOUT_DIRTY) != 0;
        return r;
    }

    inline std::vector<SpawnRecord> Records(RamState& s, int count)
    {
        std::vector<SpawnRecord> records;
        for (int k = 0; k < count; ++k)
        {
            records.push_back(Record(s, k));
        }
        return records;
    }

    // The player as they arrived: their cell, sub-cell and facing (Player_X, Y, SubX, SubY,
    // RotationAndSize), and Z
    inline SpriteBody Player(RamState& s)
    {
        Body p = s.Player();
        SpriteBody body;
        body.cell_x = p.U8(field::X);
        body.cell_y = p.U8(field::Y);
        body.centre_x = static_cast<uint16_t>(body.cell_x * 16 + (p.U8(field::SUB_X) & 0x0F));
        body.centre_y = static_cast<uint16_t>(body.cell_y * 16 + (p.U8(field::SUB_Y) & 0x0F));
        body.facing = p.U8(field::ROTATION_AND_SIZE);
        body.box.z = p.U16(field::Z);
        return body;
    }

    inline RoomAct::Inputs Inputs(const RamState& s, bool has_warp_tree)
    {
        RoomAct::Inputs inputs;
        inputs.room = s.ram.U16(ro::address::CURRENT_ROOM);
        inputs.original_room = s.ram.U16(ro::address::ORIGINAL_ROOM);
        inputs.music = s.ram.U8(ro::address::BGM);
        inputs.has_warp_tree = has_warp_tree;
        inputs.ports.state[0] = s.ram.U8(ro::address::CONTROLLER1_STATE);
        inputs.ports.state[1] = s.ram.U8(ro::address::CONTROLLER2_STATE);
        return inputs;
    }

    inline void CopyFlags(const RamState& s, GameState& state)
    {
        for (std::size_t byte = 0; byte < state.flags.ByteCount() && byte < static_cast<std::size_t>(ram::FLAG_BYTES); ++byte)
        {
            state.flags.SetByte(byte, s.ram.U8(ram::FLAGS + static_cast<uint32_t>(byte)));
        }
    }

    // The records, flags and playback written over s, as the game's bytes
    inline void Apply(RamState& s, const std::vector<SpawnRecord>& records, const GameState& state, uint16_t playback)
    {
        for (std::size_t k = 0; k < records.size(); ++k)
        {
            const SpawnRecord& r = records[k];
            Body b = s.Entity(static_cast<int>(k));
            if (r.ends_list)
            {
                b.SetU8(field::X, static_cast<uint8_t>(r.x | 0x80));
                b.SetU8(field::Y, static_cast<uint8_t>(r.y));
            }
            else if (r.parked == SpriteBody::Parked::XY)
            {
                b.SetU8(field::X, PARKED);
                b.SetU8(field::Y, PARKED);
                ParkBytes(b);
            }
            else if (r.parked == SpriteBody::Parked::X)
            {
                b.SetU8(field::X, PARKED);
                b.SetU8(field::Y, static_cast<uint8_t>(r.y));
            }
            else
            {
                b.SetU8(field::X, static_cast<uint8_t>(r.x));
                b.SetU8(field::Y, static_cast<uint8_t>(r.y));
            }
            b.SetU8(field::SUB_X, r.sub_x);
            b.SetU8(field::SUB_Y, r.sub_y);
            b.SetU16(field::Z, r.z);
            b.SetU8(field::ROTATION_AND_SIZE, static_cast<uint8_t>(r.facing | r.size));
            b.SetU8(field::HEIGHT, r.height);
            b.SetU8(ro::offset::SPRITE_GRAPHIC, r.graphic);
            b.SetU16(ro::offset::DIALOGUE, static_cast<uint16_t>((b.U16(ro::offset::DIALOGUE) & ~TYPE_BITS) | (r.type & TYPE_BITS)));
            b.SetU8(ro::offset::TILE_SOURCE,
                    static_cast<uint8_t>((b.U8(ro::offset::TILE_SOURCE) & ~PALETTE_BITS) | ((r.palette << PALETTE_SHIFT) & PALETTE_BITS)));
            b.SetU8(field::INTERACT_FLAGS, r.interact);
            b.SetU8(field::STATE_FLAGS, r.state_flags);
            b.SetU8(field::COMBAT_FLAGS, static_cast<uint8_t>((b.U8(field::COMBAT_FLAGS) & ~COMBAT_KEPT) | (r.combat & COMBAT_KEPT)));
            b.SetU8(field::FALL_RATE, r.fall_rate);
            b.SetU8(ro::offset::BEHAV_PARAM, r.script.param);
            b.SetU8(ro::offset::BEHAV_CMD, r.script.cmd);
            b.SetU8(ro::offset::RENDER_FLAGS,
                    static_cast<uint8_t>((b.U8(ro::offset::RENDER_FLAGS) & ~LAYOUT_DIRTY) | (r.layout_dirty ? LAYOUT_DIRTY : 0)));
        }
        for (std::size_t byte = 0; byte < state.flags.ByteCount() && byte < static_cast<std::size_t>(ram::FLAG_BYTES); ++byte)
        {
            s.ram.SetU8(ram::FLAGS + static_cast<uint32_t>(byte), state.flags.Byte(byte));
        }
        s.ram.SetU16(ram::CONTROLLER_PLAYBACK, playback);
    }

    // Whether a byte of slot k is one of the pose's (left out of the byte comparison): AnimationIndex,
    // AnimationFrame, AIState, TileSource's flip and CombatFlags' bits the record doesn't keep
    inline uint8_t PoseMask(uint32_t offset)
    {
        switch (offset)
        {
        case ro::offset::ANIMATION_INDEX:
        case ro::offset::ANIMATION_INDEX + 1:
        case ro::offset::ANIMATION_FRAME:
        case ro::offset::ANIMATION_FRAME + 1:
        case ro::offset::AI_STATE: return 0xFF;
        case ro::offset::TILE_SOURCE: return HFLIP_BIT;
        case field::COMBAT_FLAGS: return static_cast<uint8_t>(~COMBAT_KEPT);
        default: return 0;
        }
    }

    // The ROM's run (rom: its writes, over before) against the engine's records, flags and playback
    // after its run, over every byte of work RAM but the pose's; and the pose asked for where the ROM
    // wrote it. "" if they agree, else what differs (the first few).
    inline std::string Compare(const RamState& before, const Result& rom, const std::vector<SpawnRecord>& records, const GameState& state,
                               uint16_t playback)
    {
        RamState code = before;
        rom.ApplyTo(code);
        RamState engine = before;
        Apply(engine, records, state, playback);
        std::ostringstream why;
        int shown = 0;
        for (uint32_t a = code.ram.NextDifference(engine.ram, ram::BASE); a < ram::BASE + ram::SIZE && shown < 4;
             a = code.ram.NextDifference(engine.ram, a + 1))
        {
            uint8_t mask = 0xFF;
            if (a >= ram::SPRITE1_X && a < ram::END_OF_SPRITE_TABLE)
            {
                mask = static_cast<uint8_t>(~PoseMask((a - ram::PLAYER_X) % ram::SPRITE_SIZE));
            }
            if ((code.ram.U8(a) & mask) != (engine.ram.U8(a) & mask))
            {
                why << " " << Symbol(a) << " code " << m68k::Hex(code.ram.U8(a), 2) << " engine " << m68k::Hex(engine.ram.U8(a), 2) << ";";
                ++shown;
            }
        }
        // SetSpriteRotationAnimFlags' writes: the pose asked for
        for (std::size_t k = 0; k < records.size(); ++k)
        {
            const uint32_t base = RamState::SpriteBase(static_cast<int>(k) + 1);
            bool posed = false;
            for (const RamWrite& w : rom.writes)
            {
                if (w.address >= base + ro::offset::ANIMATION_INDEX && w.address < base + ro::offset::ANIMATION_FRAME + 2)
                {
                    posed = true;
                }
            }
            if (posed != records[k].pose_refresh)
            {
                why << " entity " << k << "'s pose: the code " << (posed ? "sets" : "doesn't set") << " it, the engine "
                    << (records[k].pose_refresh ? "does" : "doesn't") << ";";
            }
        }
        return why.str();
    }
}
