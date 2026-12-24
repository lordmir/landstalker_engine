#include "EntityBehaviours.h"

#include "BehaviourContext.h"
#include "EngineWorld.h"
#include "EntityPlacement.h"
#include "SpawnRecord.h"
#include "state/FlagSet.h"

#include <algorithm>
#include <iterator>
#include <string_view>
#include <utility>

// The commands follow the game's handlers (spritebehaviours.asm, "SB" below; the jump table is
// spritebehaviourjumptable.asm), byte for byte: the comments give the asm's lines. Each handler
// moves the script on by its record's size as the asm does (LoadNextCmd with its moveq, or
// ProcessNextCmdImmediately_1/_2), which must be the record size liblandstalker gives the command
// (checked as the handlers are bound to the program's command bytes, by name).

// The helpers the handlers share (BehaviourContext.h)
namespace behaviour
{
    using Stop = BehaviourState::Stop;

    // Out of the program (a goto that leaves it, or a script that runs on past the last one's end),
    // the game runs whatever bytes are there: before it the table of the scripts' lengths
    // (SpriteBehaviourOffsets), after it the code that follows (LookupChestContents). The engine
    // stops the script there instead (Stop::END), on the record that left.
    void LoadNextCmd(Context& c, int32_t advance)
    {
        const int64_t to = static_cast<int64_t>(c.state.ptr) + advance;
        if (to < 0 || to >= static_cast<int64_t>(c.program.GetSize()))
        {
            c.state.stopped = Stop::END;
            c.state.left_before = to < 0;
            return;
        }
        c.state.ptr = static_cast<uint32_t>(to);
        c.state.cmd = c.program.GetByte(c.state.ptr);
        c.state.param = c.program.GetByte(c.state.ptr + 1);
    }

    Flow Next(Context& c, int32_t advance)
    {
        LoadNextCmd(c, advance);
        return c.state.stopped == Stop::END ? Flow::END_TICK : Flow::NEXT_COMMAND;
    }

    uint8_t CountDown(Context& c)
    {
        return --c.state.param;
    }

    // Its command passes the player if it is MoveToTargetPosition (ApplyContactDamage, SB:234-235).
    // g_PlayerHurtTimer: nothing hurts the player yet.
    SpriteStep Step(Context& c, bool no_clip)
    {
        SpriteStepOptions options;
        options.no_clip = no_clip;
        options.passes_player = c.move_to_target >= 0 && c.state.cmd == c.move_to_target;
        return MoveSpriteForward(c.bodies, c.self, c.heightmap, c.hit, options);
    }

    void SetSpriteRotationAnimFlags(Context& c)
    {
        const auto& rules = c.GetData().rules;
        if (!rules)
        {
            return;
        }
        SpriteBody& body = c.Body();
        const auto special = rules->spawn_poses.find(body.graphic);
        if (special != rules->spawn_poses.end() && !special->second.flip_with_facing)
        {
            // move.b #$40,CombatFlags(a1): CF_ALT_ANIM_BANK alone (RoomEntities' alt_bank, which
            // such a sprite always has)
            body.combat_flags = 0;
        }
    }

    void RefreshSpriteFacing(Context& c)
    {
        // AC_FRAME_DIRTY and RF_LAYOUT_DIRTY (spritebehaviours.asm:484-485)
        c.state.refresh_pose = true;
        c.Body().layout_dirty = true;
        SetSpriteRotationAnimFlags(c);
    }

    void RefreshFacingIfRotatable(Context& c)
    {
        if (!(c.Body().interact & SpriteBody::IF_NO_ROTATE))
        {
            RefreshSpriteFacing(c);
        }
    }
}

namespace
{
    using namespace behaviour;

    // The same-tick guard: a tick that runs any one record more than this many times with the same
    // repeat count goes round a loop the game would never leave (it hangs there), and is undone. No
    // release's script runs a record twice in a tick; 4 lets a loop that turns until a way is free
    // (MoveUntilCollision, TurnCWImmediate, GoToInstruction back) try each of the four facings once.
    // A repeat block's rounds each run with another count (RepeatEnd counts down to 0, at most 256
    // rounds), so a block that runs in one tick is never taken for a loop; one that is run again
    // from its RepeatBegin within the tick comes back to the same counts.
    constexpr uint8_t LOOP_VISITS = 4;

    // $00 EB_Pause (SB:40-47): the count down, then on to the next command next tick
    Flow Pause(Context& c)
    {
        if (CountDown(c) == 0)
        {
            LoadNextCmd(c, 2);
        }
        return Flow::END_TICK;
    }

    // $01 EB_MoveTimed (SB:65-72): a step every tick, stopped or not, then on at once (a param of 0
    // counts 256)
    Flow MoveTimed(Context& c)
    {
        Step(c, false);
        if (CountDown(c) != 0)
        {
            return Flow::END_TICK;
        }
        return Next(c, 2);
    }

    // $2A EB_MoveRandomTime (SB:51-62): MoveTimed for base + 1 - random(range) ticks (the record's
    // third byte the base, its param the range, which steps the random numbers even if 0): the
    // script moves on a byte, onto the base, and the command becomes MoveTimed, which runs at once
    Flow MoveRandomTime(Context& c)
    {
        const int drawn = c.random.Next(c.state.param);                       // :52-54
        const uint8_t base = c.program.GetByte(c.state.ptr + 2);              // :55-57
        c.state.param = static_cast<uint8_t>(base - drawn + 1);               // :58-60
        c.state.ptr += 1;                                                     // :61
        c.state.cmd = static_cast<uint8_t>(c.move_timed);                     // :62
        return MoveTimed(c);
    }

    // $11 EB_MoveRelative (SB:75-84) and $4F EB_MoveNoClip (SB:87-96, through walls and sprites): a
    // step every tick; a stopped one doesn't count; on next tick once counted down
    template <bool NO_CLIP> Flow MoveRelative(Context& c)
    {
        if (Step(c, NO_CLIP).blocked)
        {
            return Flow::END_TICK;
        }
        if (CountDown(c) == 0)
        {
            LoadNextCmd(c, 2);
        }
        return Flow::END_TICK;
    }

    // $13 EB_MoveUntilCollision (SB:787-793): a step every tick, until one is stopped: then on at once
    Flow MoveUntilCollision(Context& c)
    {
        if (!Step(c, false).blocked)
        {
            return Flow::END_TICK;
        }
        return Next(c, 1);
    }

    // $12 EB_GoToInstruction (SB:796-801): the param, signed, from the command's own byte; on at once
    Flow GoToInstruction(Context& c)
    {
        return Next(c, static_cast<int8_t>(c.state.param));
    }

    // The new facing for each turn and set-direction (SB:512-581): clockwise (+$40) and anticlockwise
    // (-$40), to a facing, at random (GenerateRandomNumber($100) & $C0) and round (bit 7 flipped)
    using Facer = uint8_t (*)(uint8_t facing, GameRandom& random);
    uint8_t Clockwise(uint8_t facing, GameRandom&)
    {
        return static_cast<uint8_t>((facing + 0x40) & SpriteBody::FACING_MASK);
    }
    uint8_t Anticlockwise(uint8_t facing, GameRandom&)
    {
        return static_cast<uint8_t>((facing - 0x40) & SpriteBody::FACING_MASK);
    }
    template <uint8_t FACING> uint8_t To(uint8_t, GameRandom&)
    {
        return FACING;
    }
    uint8_t AtRandom(uint8_t, GameRandom& random)
    {
        return static_cast<uint8_t>(random.Next(0x100) & SpriteBody::FACING_MASK);
    }
    uint8_t Round(uint8_t facing, GameRandom&)
    {
        return static_cast<uint8_t>(facing ^ 0x80);
    }

    // The set-directions ($08-$0D, $15, $24: SB:512-567, :578-581) set the facing and move on (a
    // 1-byte record); the turns ($02-$07, $14, $23: SB:488-510, :556-558, :573-576) then reset the
    // pose for it, unless it keeps to one orientation; the immediate turns ($17-$1D, $25: SB:439-461,
    // :552-554, :569-571) then run the next command at once
    template <Facer FACE, bool TURN, Flow FLOW> Flow Turn(Context& c)
    {
        SpriteBody& body = c.Body();
        body.facing = FACE(body.facing, c.random);
        LoadNextCmd(c, 1);
        if (TURN)
        {
            RefreshFacingIfRotatable(c);
        }
        return FLOW;
    }

    // $1E EB_Freeze, $1F-$22 EB_SetSpeed1/2/4/8 (SB:804-822): the whole Speed byte; on at once
    template <uint8_t SPEED> Flow SetSpeed(Context& c)
    {
        c.Body().speed = SPEED;
        return Next(c, 1);
    }

    // $28 EB_EnableRotation, $29 EB_DisableRotation (SB:1310-1316): IF_NO_ROTATE; on at once
    template <bool ROTATE> Flow SetRotation(Context& c)
    {
        SpriteBody& body = c.Body();
        body.interact = ROTATE ? static_cast<uint8_t>(body.interact & ~SpriteBody::IF_NO_ROTATE)
                               : static_cast<uint8_t>(body.interact | SpriteBody::IF_NO_ROTATE);
        return Next(c, 1);
    }

    // $58 EB_UpdateSpriteFacing (SB:473-475): the pose reset for its facing, rotating or not; on at once
    Flow UpdateSpriteFacing(Context& c)
    {
        RefreshSpriteFacing(c);
        return Next(c, 1);
    }

    // $27 EB_Jump (SB:1306-1308): JumpRate bit 7, a jump to start, which ResetSpriteActions'
    // ProcessSpriteJump starts next frame (if it hasn't fallen then); on at once
    Flow Jump(Context& c)
    {
        constexpr uint8_t JUMP_RATE_START = 0x80;
        c.Body().jump_rate |= JUMP_RATE_START;
        return Next(c, 1);
    }

    // $38 EB_EnableGravity, $39 EB_DisableGravity (SB:1744-1750): FallRate's no-gravity bit; on at once
    template <bool GRAVITY> Flow SetGravity(Context& c)
    {
        SpriteBody& body = c.Body();
        body.fall_rate = GRAVITY ? static_cast<uint8_t>(body.fall_rate & ~SpriteBody::FALL_RATE_NO_GRAVITY)
                                 : static_cast<uint8_t>(body.fall_rate | SpriteBody::FALL_RATE_NO_GRAVITY);
        return Next(c, 1);
    }

    // The vertical moves (SB:1503-1714), up or down by the whole Speed byte (not & $0F) each tick,
    // the box's top with z. Neither side looks at the heightmap: only sprites stop them
    // (CheckZMoveCollision).
    // RaiseSpriteZ (SB:1529-1543) and LowerSpriteZ (SB:1609-1623): a carry out of z, or a borrow, flips
    // IF_NO_DRAW. With a Speed of 0 nothing moves and the command's tick ends at once, its count
    // untouched (_rzAbort, _lzAbort pop their caller's return): false.
    // UndoRaiseSpriteZ (SB:1518-1522) and UndoLowerSpriteZ (SB:1570-1574) take the step back.
    struct Up
    {
        static constexpr uint16_t ACTION = SpriteBody::ACT_JUMP; // bset #ACTB_JUMP,Action1
        static bool Move(SpriteBody& body)
        {
            const uint16_t step = body.speed;
            if (step == 0)
            {
                return false;
            }
            body.box.z_end = static_cast<uint16_t>(body.box.z_end + step);
            if (body.box.z + step > 0xFFFF)
            {
                body.interact ^= SpriteBody::IF_NO_DRAW;
            }
            body.box.z = static_cast<uint16_t>(body.box.z + step);
            return true;
        }
        static void Undo(SpriteBody& body)
        {
            body.box.z = static_cast<uint16_t>(body.box.z - body.speed);
            body.box.z_end = static_cast<uint16_t>(body.box.z_end - body.speed);
        }
        // MoveUpAbsolute's end: on once z has reached the param (cmp.w d1,d0; bcs, SB:1639-1643)
        static bool Short(uint16_t z, uint8_t to) { return z < to; }
    };
    struct Down
    {
        static constexpr uint16_t ACTION = SpriteBody::ACT_FALL; // bset #ACTB_FALL,Action1
        static bool Move(SpriteBody& body)
        {
            const uint16_t step = body.speed;
            if (step == 0)
            {
                return false;
            }
            body.box.z_end = static_cast<uint16_t>(body.box.z_end - step);
            if (body.box.z < step)
            {
                body.interact ^= SpriteBody::IF_NO_DRAW;
            }
            body.box.z = static_cast<uint16_t>(body.box.z - step);
            return true;
        }
        static void Undo(SpriteBody& body)
        {
            body.box.z = static_cast<uint16_t>(body.box.z + body.speed);
            body.box.z_end = static_cast<uint16_t>(body.box.z_end + body.speed);
        }
        // MoveDownAbsolute's end: on once z has come down to the param (cmp.w d1,d0; bhi, SB:1653-1657)
        static bool Short(uint16_t z, uint8_t to) { return z > to; }
    };

    // Whether another sprite stops the step just made (CheckZMoveCollision): a hostile mover's on the
    // player hits them
    bool ZBlocked(Context& c)
    {
        return CheckZMoveCollision(c.bodies, c.self, c.hit);
    }

    // $30 EB_MoveUpRelative, $31 EB_MoveDownRelative (SB:1503-1515, :1555-1567): a step every tick; a
    // blocked one is taken back and doesn't count. $3A EB_MoveUpTimed, $3B EB_MoveDownTimed
    // (SB:1546-1551, :1626-1631): a blocked one counts too. A step that stays sets the jump or fall
    // bit. On next tick once counted down (a param of 0 counts 256).
    template <class DIRECTION, bool TIMED> Flow MoveVertically(Context& c)
    {
        SpriteBody& body = c.Body();
        if (!DIRECTION::Move(body))
        {
            return Flow::END_TICK;
        }
        if (ZBlocked(c))
        {
            DIRECTION::Undo(c.Body());
            if (!TIMED)
            {
                return Flow::END_TICK;
            }
        }
        else
        {
            c.Body().action |= DIRECTION::ACTION;
        }
        if (CountDown(c) == 0)
        {
            LoadNextCmd(c, 2);
        }
        return Flow::END_TICK;
    }

    // $3C EB_MoveUpAbsolute, $3D EB_MoveDownAbsolute (SB:1634-1659): a step every tick, a blocked one
    // taken back; on next tick once z has reached the param (the Z word, in a byte: up to $FF)
    template <class DIRECTION> Flow MoveVerticallyTo(Context& c)
    {
        SpriteBody& body = c.Body();
        if (!DIRECTION::Move(body))
        {
            return Flow::END_TICK;
        }
        if (ZBlocked(c))
        {
            DIRECTION::Undo(c.Body());
            return Flow::END_TICK;
        }
        SpriteBody& moved = c.Body();
        moved.action |= DIRECTION::ACTION;
        if (!DIRECTION::Short(moved.box.z, c.state.param))
        {
            LoadNextCmd(c, 2);
        }
        return Flow::END_TICK;
    }

    // $3F EB_MoveUpUntilCollision (SB:1663-1673): a step up every tick, until one is blocked: that one
    // is taken back, and the script moves on (next tick)
    Flow MoveUpUntilCollision(Context& c)
    {
        if (!Up::Move(c.Body()))
        {
            return Flow::END_TICK;
        }
        if (!ZBlocked(c))
        {
            c.Body().action |= Up::ACTION;
            return Flow::END_TICK;
        }
        Up::Undo(c.Body());
        LoadNextCmd(c, 1);
        return Flow::END_TICK;
    }

    // $40 EB_MoveDownUntilCollision (SB:1676-1683): a step down every tick (MoveSpriteDownToFloor),
    // until one would go below the floor or into a sprite: then on (next tick)
    Flow MoveDownUntilCollision(Context& c)
    {
        if (MoveSpriteDownToFloor(c.bodies, c.self, c.heightmap, c.hit))
        {
            LoadNextCmd(c, 1);
        }
        return Flow::END_TICK;
    }

    // $56 EB_MoveUpToInitPos (SB:2014-2032): a step up every tick until z is back at the height it
    // spawned at (InitZ), then on (next tick). A blocked step isn't taken back: _muiSink adds Speed
    // again, so it goes up a second step, and no jump bit.
    Flow MoveUpToInitPos(Context& c)
    {
        if (!Up::Move(c.Body()))
        {
            return Flow::END_TICK;
        }
        SpriteBody& body = c.Body();
        if (ZBlocked(c))
        {
            body.box.z = static_cast<uint16_t>(body.box.z + body.speed);
            body.box.z_end = static_cast<uint16_t>(body.box.z_end + body.speed);
            return Flow::END_TICK;
        }
        body.action |= Up::ACTION;
        if (body.box.z >= c.spawn.z)
        {
            LoadNextCmd(c, 1);
        }
        return Flow::END_TICK;
    }

    // CalcSpriteHitbox for the X and Y cell bytes as they are (not always the centre's cell: see
    // SpriteBody::cell_x) and SubX and SubY (the centre's low four bits, as each step leaves them)
    void RecalcBox(Context& c, int x, int y)
    {
        SpriteBody& body = c.Body();
        CalcSpriteHitbox(body, x, y, body.centre_x & 0x0F, body.centre_y & 0x0F, c.heightmap, c.rules);
    }

    // $4B EB_MoveToXYPosImmediate (SB:1850-1858): the X and Y cell bytes the param and the record's
    // third byte, the sub-positions kept, the box worked out again (z as it is); on at once. X $7F
    // parks it as any sprite at X $7F is (and Y $7F too, as HideSprite's). (An X of $80 or more would
    // end the game's sprite list there: see the class's comment.)
    Flow MoveToXYPosImmediate(Context& c)
    {
        constexpr int PARKED_CELL = 0x7F;
        const int x = c.state.param;
        const int y = c.program.GetByte(c.state.ptr + 2);
        RecalcBox(c, x, y);
        SpriteBody& body = c.Body();
        body.parked = x != PARKED_CELL   ? SpriteBody::Parked::NO
                      : y == PARKED_CELL ? SpriteBody::Parked::XY
                                         : SpriteBody::Parked::X;
        return Next(c, 3);
    }

    // $4C EB_MoveToZPosImmediate (SB:1861-1867): z the param (0-$FF), the box worked out again; on at
    // once
    Flow MoveToZPosImmediate(Context& c)
    {
        SpriteBody& body = c.Body();
        body.box.z = c.state.param;
        RecalcBox(c, body.cell_x, body.cell_y);
        return Next(c, 2);
    }

    // $4D EB_ResetToInitParams (SB:1871-1900): back where and as it spawned (its cells and
    // sub-positions, facing, size and height, graphic, InteractFlags and z; its flip or'ed with its
    // spawn's; the box worked out again). If a sprite or the heightmap won't have it there
    // (ValidateSpritePosition) it is hidden (SF_HIDDEN), and stays on the command, which tries again
    // next tick; else it shows, its actions are cleared, its animation starts over
    // (BehaviourState::restart_animation), and on at once.
    Flow ResetToInitParams(Context& c)
    {
        SpriteBody& body = c.Body();
        body.facing = c.spawn.facing; // :1874 InitRotAndSize, and Height
        body.size = c.spawn.size;
        body.height = c.spawn.height;
        c.state.spawn_flip = true;      // :1875-1877 TileSource's flip
        body.graphic = c.spawn.graphic; // :1878 InitAnimCtrl's SpriteGraphic
        body.interact = c.spawn.interact;
        body.combat_flags = c.spawn.combat; // :1884 (walking backwards, InitCombatFlags')
        body.box.z = c.spawn.z;
        CalcSpriteHitbox(body, c.spawn.cell_x, c.spawn.cell_y, c.spawn.sub_x, c.spawn.sub_y, c.heightmap, c.rules);
        // AnimCtrl as it spawned: AC_FRAME_DIRTY clear (:1878)
        c.state.refresh_pose = false;
        if (!ValidateSpritePosition(c.bodies, c.self, c.heightmap))
        {
            c.Body().state_flags |= SpriteBody::SF_HIDDEN; // :1889-1892
            return Flow::END_TICK;
        }
        SpriteBody& valid = c.Body();
        valid.state_flags = static_cast<uint8_t>(valid.state_flags & ~SpriteBody::SF_HIDDEN); // :1895
        valid.action = 0;                                                                     // :1896
        c.state.restart_animation = true;                                                     // :1897-1899
        return Next(c, 1);
    }

    // The commands run, by liblandstalker's name, with each record's size as its handler takes it
    // (and BehaviourCommands.cpp's: MoreBindings)
    constexpr uint8_t NE = SpriteBody::FACING_NE;
    constexpr uint8_t SE = SpriteBody::FACING_SE;
    constexpr uint8_t SW = SpriteBody::FACING_SW;
    constexpr uint8_t NW = SpriteBody::FACING_NW;
    constexpr Flow STOP = Flow::END_TICK;
    constexpr Flow GO = Flow::NEXT_COMMAND;
    const Binding BINDINGS[] = {
        {"Pause", 2, &Pause},
        {"MoveTimed", 2, &MoveTimed},
        {"TurnCW", 1, &Turn<&Clockwise, true, STOP>},
        {"TurnCCW", 1, &Turn<&Anticlockwise, true, STOP>},
        {"TurnNE", 1, &Turn<&To<NE>, true, STOP>},
        {"TurnSE", 1, &Turn<&To<SE>, true, STOP>},
        {"TurnSW", 1, &Turn<&To<SW>, true, STOP>},
        {"TurnNW", 1, &Turn<&To<NW>, true, STOP>},
        {"SetDirCW", 1, &Turn<&Clockwise, false, STOP>},
        {"SetDirCCW", 1, &Turn<&Anticlockwise, false, STOP>},
        {"SetDirNE", 1, &Turn<&To<NE>, false, STOP>},
        {"SetDirSE", 1, &Turn<&To<SE>, false, STOP>},
        {"SetDirSW", 1, &Turn<&To<SW>, false, STOP>},
        {"SetDirNW", 1, &Turn<&To<NW>, false, STOP>},
        {"MoveRelative", 2, &MoveRelative<false>},
        {"GoToInstruction", 2, &GoToInstruction},
        {"MoveUntilCollision", 1, &MoveUntilCollision},
        {"TurnRandom", 1, &Turn<&AtRandom, true, STOP>},
        {"SetDirRandom", 1, &Turn<&AtRandom, false, STOP>},
        {"TurnRandomImmediate", 1, &Turn<&AtRandom, true, GO>},
        {"TurnCWImmediate", 1, &Turn<&Clockwise, true, GO>},
        {"TurnCCWImmediate", 1, &Turn<&Anticlockwise, true, GO>},
        {"TurnNEImmediate", 1, &Turn<&To<NE>, true, GO>},
        {"TurnSEImmediate", 1, &Turn<&To<SE>, true, GO>},
        {"TurnSWImmediate", 1, &Turn<&To<SW>, true, GO>},
        {"TurnNWImmediate", 1, &Turn<&To<NW>, true, GO>},
        {"Freeze", 1, &SetSpeed<0>},
        {"SetSpeed1", 1, &SetSpeed<1>},
        {"SetSpeed2", 1, &SetSpeed<2>},
        {"SetSpeed4", 1, &SetSpeed<4>},
        {"SetSpeed8", 1, &SetSpeed<8>},
        {"Turn180", 1, &Turn<&Round, true, STOP>},
        {"SetDir180", 1, &Turn<&Round, false, STOP>},
        {"Turn180Immediate", 1, &Turn<&Round, true, GO>},
        {"EnableRotation", 1, &SetRotation<true>},
        {"DisableRotation", 1, &SetRotation<false>},
        {"MoveRandomTime", 3, &MoveRandomTime},
        {"MoveNoClip", 2, &MoveRelative<true>},
        {"UpdateSpriteFacing", 1, &UpdateSpriteFacing},
        {"Jump", 1, &Jump},
        {"EnableGravity", 1, &SetGravity<true>},
        {"DisableGravity", 1, &SetGravity<false>},
        {"MoveUpRelative", 2, &MoveVertically<Up, false>},
        {"MoveDownRelative", 2, &MoveVertically<Down, false>},
        {"MoveUpTimed", 2, &MoveVertically<Up, true>},
        {"MoveDownTimed", 2, &MoveVertically<Down, true>},
        {"MoveUpAbsolute", 2, &MoveVerticallyTo<Up>},
        {"MoveDownAbsolute", 2, &MoveVerticallyTo<Down>},
        {"MoveUpUntilCollision", 1, &MoveUpUntilCollision},
        {"MoveDownUntilCollision", 1, &MoveDownUntilCollision},
        {"MoveUpToInitPos", 1, &MoveUpToInitPos},
        {"MoveToXYPosImmediate", 3, &MoveToXYPosImmediate},
        {"MoveToZPosImmediate", 2, &MoveToZPosImmediate},
        {"ResetToInitParams", 1, &ResetToInitParams},
    };

    const char* StopName(Stop stop)
    {
        switch (stop)
        {
        case Stop::UNSUPPORTED: return "stopped: a command the engine doesn't run yet";
        case Stop::LOOP: return "this tick went round a loop the game would never leave, and was undone";
        case Stop::END: return "stopped: its script left the behaviour table";
        case Stop::FAULT: return "stopped: its Lua failed (see the log)";
        default: return "";
        }
    }
}

EntityBehaviours::EntityBehaviours(Data data_in, const std::vector<ExtraBinding>& extra)
    : data(std::move(data_in))
{
    if (!data.behaviours)
    {
        return;
    }
    // Each command the program has that a handler runs, by name, if the handler takes its record as
    // the program has it
    const BehaviourProgram& program = data.behaviours->program;
    std::vector<Binding> all(std::begin(BINDINGS), std::end(BINDINGS));
    const std::vector<Binding>& more = MoreBindings();
    all.insert(all.end(), more.begin(), more.end());
    const std::vector<Binding>& state_bindings = StateBindings();
    all.insert(all.end(), state_bindings.begin(), state_bindings.end());
    const std::vector<Binding>& condition_bindings = ConditionBindings();
    all.insert(all.end(), condition_bindings.begin(), condition_bindings.end());
    conditions = std::make_shared<const cond::Table>(data.behaviours->conditions);
    // The tests' handlers for commands the engine doesn't bind yet: after the engine's, so its own
    // win (the first match by name)
    for (const ExtraBinding& binding : extra)
    {
        const bool bound = std::any_of(all.begin(), all.end(), [&](const Binding& b) { return b.name == binding.name; });
        if (bound)
        {
            Log("The engine binds behaviour command " + binding.name + " itself: the extra handler given for it is unused");
            continue;
        }
        all.push_back(Binding{binding.name, binding.size, binding.run});
    }
    for (int id = 0; id < static_cast<int>(handlers.size()); ++id)
    {
        const BehaviourProgram::Command* command = program.GetCommand(static_cast<uint8_t>(id));
        if (!command)
        {
            continue;
        }
        for (const Binding& binding : all)
        {
            if (binding.name != command->name)
            {
                continue;
            }
            if (binding.size != command->size)
            {
                Log("The engine doesn't run behaviour command " + command->name + ": its record is " +
                    std::to_string(command->size) + " bytes, where the engine's handler takes " +
                    std::to_string(binding.size));
                break;
            }
            handlers[static_cast<std::size_t>(id)] = binding.run;
            break;
        }
        if (command->name == "MoveTimed")
        {
            move_timed = id;
        }
        if (command->name == "MoveToTargetPosition")
        {
            move_to_target = id;
        }
    }
    // MoveRandomTime becomes MoveTimed
    if (move_timed < 0 || !handlers[static_cast<std::size_t>(move_timed)])
    {
        for (std::size_t id = 0; id < handlers.size(); ++id)
        {
            const BehaviourProgram::Command* command = program.GetCommand(static_cast<uint8_t>(id));
            if (command && command->name == "MoveRandomTime")
            {
                handlers[id] = nullptr;
            }
        }
    }
}

void EntityBehaviours::Log(const std::string& message, const std::string& key)
{
    if (FirstTime(key.empty() ? message : key))
    {
        data.log(message);
    }
}

bool EntityBehaviours::FirstTime(const std::string& key)
{
    return data.log && logged.insert(key).second;
}

std::string EntityBehaviours::Name(std::size_t index) const
{
    return room_name + "'s entity " + std::to_string(index);
}

void EntityBehaviours::Clear()
{
    entities.clear();
}

std::vector<BehaviourState> EntityBehaviours::LoadSpawnScripts(const BehaviourData& behaviours, const EntitySpawnRules* rules,
                                                               const RoomGraphics& room,
                                                               const std::function<void(const std::string&)>& log)
{
    const BehaviourProgram& program = behaviours.program;
    const BehaviourSpawnRules& spawn = behaviours.spawn;
    const std::string name = room.info.name.empty() ? "Room " + std::to_string(room.info.index) : room.info.name;
    std::vector<BehaviourState> scripts;
    scripts.reserve(room.entities.size());
    // g_BehavPhaseStagger, cleared as the room loads (loadroomsprites.asm:51)
    uint8_t stagger = 0;
    for (std::size_t k = 0; k < room.entities.size(); ++k)
    {
        const RoomEntity& placed = room.entities[k];
        BehaviourState& state = scripts.emplace_back();
        // The script (:193-206): an item whose behaviour's low byte is 0 has the room item's (BHVS_ITEM). Then
        // one whose BehaviourLUTIndex is still 0 (cleared, :131) has its own (:407-409): an item
        // rule of 0 so leaves such an item its behaviour.
        uint16_t index = placed.behaviour;
        if (rules && placed.type >= rules->first_item_type && (index & 0xFF) == 0)
        {
            index = spawn.item_behaviour;
        }
        if (index == 0)
        {
            index = placed.behaviour;
        }
        if (index >= program.GetScriptCount())
        {
            // The room's reader takes no such script: a guard
            state.ptr = static_cast<uint32_t>(program.GetSize());
            state.stopped = Stop::END;
            if (log)
            {
                log(name + "'s entity " + std::to_string(k) + " has behaviour " + std::to_string(index) +
                    ", which the program hasn't: it runs no script");
            }
        }
        else
        {
            // LoadSpriteBehaviour (loadspritebehaviour.asm:38-57)
            state.ptr = program.GetScriptStart(index);
            state.cmd = program.GetByte(state.ptr);
            state.param = program.GetByte(state.ptr + 1);
        }
        // The phase stagger (:432-441)
        if (index == spawn.stagger_behaviour)
        {
            state.param = static_cast<uint8_t>(state.param - stagger);
            stagger = static_cast<uint8_t>((stagger + spawn.stagger_step) & spawn.stagger_mask);
        }
    }
    return scripts;
}

void EntityBehaviours::Reset(const RoomGraphics& room, const std::vector<SpawnRecord>& records, SpriteList& bodies)
{
    Clear();
    if (!HasData())
    {
        return;
    }
    room_name = room.info.name.empty() ? "Room " + std::to_string(room.info.index) : room.info.name;
    entities.reserve(records.size());
    for (std::size_t k = 0; k < records.size() && k + 1 < bodies.size(); ++k)
    {
        const SpawnRecord& record = records[k];
        Entity& entity = entities.emplace_back();
        entity.type = record.type;
        entity.enemy_ai = data.behaviours->FindEnemyAi(record.type).has_value();
        // _saveInitState (:524-537), before CheckFlags: a record the flag tables hid keeps the place
        // the room has it at, one the item rules hid X $7F, and one the overlap parking moves
        // (InitSpritePositions, after) the place it spawned at
        entity.spawn = record.init;
        // Its script as the spawn loaded it, and as CheckFlags' passes left its word
        entity.state = record.script;
        bodies[k + 1].behaviour_param = entity.state.Word();
    }
}

bool EntityBehaviours::TakePoseReset(std::size_t index)
{
    if (index >= entities.size())
    {
        return false;
    }
    return std::exchange(entities[index].state.refresh_pose, false);
}

bool EntityBehaviours::TakeSpawnFlip(std::size_t index)
{
    if (index >= entities.size())
    {
        return false;
    }
    return std::exchange(entities[index].state.spawn_flip, false);
}

bool EntityBehaviours::TakeAnimationRestart(std::size_t index)
{
    if (index >= entities.size())
    {
        return false;
    }
    return std::exchange(entities[index].state.restart_animation, false);
}

bool EntityBehaviours::TakeRotationPose(std::size_t index)
{
    if (index >= entities.size())
    {
        return false;
    }
    return std::exchange(entities[index].state.rotation_pose, false);
}

void EntityBehaviours::Run(SpriteList& bodies, const HeightmapCells& heightmap, GameRandom& random, PendingHit& hit,
                           const CollisionRules& rules, uint8_t vblank_in)
{
    sounds.clear();
    tile_swaps.clear();
    swap_journal.writes.clear();
    if (frozen || !HasData())
    {
        return;
    }
    vblank = vblank_in;
    // A loop's stop lasts for the tick it ended
    for (Entity& entity : entities)
    {
        if (entity.state.stopped == Stop::LOOP)
        {
            entity.state.stopped = Stop::NONE;
        }
    }
    // UpdateEntities (playerstats.asm:176-200), from the first entity on, each in room order
    for (std::size_t k = 0; k < entities.size() && k + 1 < bodies.size(); ++k)
    {
        Entity& entity = entities[k];
        const bool parked = bodies[k + 1].parked != SpriteBody::Parked::NO; // X $7F
        if (entity.InitiallyHostile())
        {
            // RunEnemyAI (enemyaidispatch.asm:7-29): a parked one's AI may bring it back
            // (CheckRespawnGhost), and one whose type has enemy AI runs that: not done yet (it
            // stands); any other runs its script
            if (parked)
            {
                continue;
            }
            if (entity.enemy_ai)
            {
                if (FirstTime("enemy AI " + std::to_string(entity.type)))
                {
                    const auto type = data.types ? data.types->find(entity.type) : EntityTypes::const_iterator{};
                    const std::string name = data.types && type != data.types->end() ? type->second.name + " (type " : "type (";
                    data.log("Entities of " + name + std::to_string(entity.type) +
                             ") run enemy AI in the game, which the engine doesn't run yet: they stand");
                }
                continue;
            }
        }
        else if (parked)
        {
            continue;
        }
        Tick(k, bodies, heightmap, random, hit, rules);
        bodies[k + 1].behaviour_param = entity.state.Word();
    }
}

void EntityBehaviours::Tick(std::size_t index, SpriteList& bodies, const HeightmapCells& heightmap, GameRandom& random,
                            PendingHit& hit, const CollisionRules& rules)
{
    BehaviourState& state = entities[index].state;
    const int self = static_cast<int>(index) + 1;
    // OnTick (spritebehaviourjumptable.asm:7-9): parked once it stands in a pit, and nothing more
    // this tick (DespawnSpriteInPit pops OnTick's return). (UpdateCarriedSpritePos, :9, moves only a
    // sprite the player carries or grabs: nothing does yet.)
    if (DespawnSpriteInPit(bodies, self))
    {
        return;
    }
    if (state.stopped == Stop::UNSUPPORTED || state.stopped == Stop::END || state.stopped == Stop::FAULT)
    {
        return;
    }
    const BehaviourProgram& program = data.behaviours->program;
    Context context{program, state, entities[index].spawn, bodies, self, heightmap, rules, random, hit,
                    move_timed, move_to_target, entities[index], vblank, sounds, *this};
    // What the tick may have to undo: see LOOP_VISITS
    const uint32_t entry = state.ptr;
    const BehaviourState state_before = state;
    const Entity::Spawn spawn_before = entities[index].spawn;
    const SpriteBody body_before = bodies[static_cast<std::size_t>(self)];
    // And what it writes outside its sprite: the others' speeds SetEntitySpeed writes
    // (Context::SetSpeed), the flags (WriteFlag) and its Lua's writes (EngineWorld)
    journal.Clear();
    const TickJournal::Mark journal_before = journal.Here(sounds, random);
    // And the map's cells (TriggerTileSwap)
    const std::size_t swap_writes_before = swap_journal.writes.size();
    const std::size_t tile_swaps_before = tile_swaps.size();
    const GameRandom random_before = random;
    const PendingHit hit_before = hit;
    const std::size_t sounds_before = sounds.size();
    visits.clear();
    // ProcessNextCmd (:10-15): the command the word names, until one ends the tick; a word of 0
    // (EB_NULL) runs nothing
    for (;;)
    {
        if (state.stopped == Stop::END)
        {
            Log(program.Describe(state.ptr) + (state.left_before ?
                " goes on before the first behaviour script, where the game would run the table of the scripts' lengths: " :
                " goes on past the last behaviour script, where the game would run the code that follows its table: ") +
                "its script stops there (first: " + Name(index) + ")",
                "end " + std::to_string(state.ptr));
            return;
        }
        if (state.Word() == 0)
        {
            return;
        }
        uint8_t& count = visits[(static_cast<uint64_t>(state.ptr) << 8) | state.repeat_count];
        if (++count > LOOP_VISITS)
        {
            // The game would never leave this loop: the entity stands, its tick undone
            state = state_before;
            state.stopped = Stop::LOOP;
            entities[index].spawn = spawn_before;
            journal.RollBack(journal_before, bodies, sounds, random);
            bodies[static_cast<std::size_t>(self)] = body_before;
            random = random_before;
            hit = hit_before;
            sounds.resize(sounds_before);
            swap_journal.Undo(swap_writes_before);
            tile_swaps.resize(tile_swaps_before);
            if (FirstTime("loop " + std::to_string(entry)))
            {
                data.log(program.Describe(entry) + " starts a tick that goes round a loop the game would never leave (it "
                         "hangs): each such tick is undone, the entity standing (first: " + Name(index) + ")");
            }
            return;
        }
        const Handler handler = handlers[state.cmd];
        if (!handler)
        {
            state.stopped = Stop::UNSUPPORTED;
            if (FirstTime("unsupported " + std::to_string(state.ptr)))
            {
                data.log(program.Describe(state.ptr) + " is a command the engine doesn't run yet: each entity's script "
                         "stops there (first: " + Name(index) + ")");
            }
            return;
        }
        if (handler(context) == Flow::END_TICK && state.stopped != Stop::END)
        {
            return;
        }
    }
}

bool EntityBehaviours::IsFlagSet(uint16_t flag)
{
    if (!flags || flag >= flags->Count())
    {
        if (FirstTime("flag read " + std::to_string(flag)))
        {
            data.log("A behaviour script reads flag " + std::to_string(flag) + (flags ? ", past the game's " +
                     std::to_string(flags->Count()) + " flags" : std::string(" with no game state")) + ": it reads clear");
        }
        return false;
    }
    return flags->IsSet(flag);
}

void EntityBehaviours::WriteFlag(uint16_t flag, bool set)
{
    if (!flags || flag >= flags->Count())
    {
        if (FirstTime("flag write " + std::to_string(flag)))
        {
            data.log("A behaviour script " + std::string(set ? "sets" : "clears") + " flag " + std::to_string(flag) +
                     (flags ? ", past the game's " + std::to_string(flags->Count()) + " flags" : std::string(" with no game state")) +
                     ": nothing changes");
        }
        return;
    }
    journal.Flag(*flags, flag);
    set ? flags->Set(flag) : flags->Clear(flag);
}

bool EntityBehaviours::TriggerTileSwap(uint8_t trigger)
{
    if (!tile_swapper || !tile_swapper(trigger, swap_journal))
    {
        return false;
    }
    tile_swaps.push_back(trigger);
    return true;
}

std::string EntityBehaviours::Describe(std::size_t index, const SpriteList& bodies) const
{
    std::string text = Describe(index);
    if (!HasData() || index >= entities.size() || index + 1 >= bodies.size())
    {
        return text;
    }
    const BehaviourState& state = entities[index].state;
    const BehaviourProgram::Command* command = data.behaviours->program.GetCommand(state.cmd);
    if (!command || command->name != "WaitForCondition")
    {
        return text;
    }
    const cond::Compiled* condition = conditions->Find(state.param);
    if (!condition)
    {
        return text + ": no condition " + std::to_string(state.param);
    }
    // Read only, over copies (EngineWorld reads a handler's Context; nothing here is written)
    SpriteList view = bodies;
    BehaviourState state_copy = state;
    Entity entity = entities[index];
    const HeightmapCells no_heightmap;
    const CollisionRules no_rules{};
    GameRandom random;
    PendingHit hit{};
    std::vector<uint8_t> no_sounds;
    Context context{data.behaviours->program, state_copy, entity.spawn, view, static_cast<int>(index) + 1, no_heightmap,
                    no_rules, random, hit, move_timed, move_to_target, entity, vblank, no_sounds,
                    const_cast<EntityBehaviours&>(*this)};
    const EngineWorld world(context);
    return text + ": " + condition->label + ": " + cond::Explain(*condition->condition, world, static_cast<int>(index));
}

std::string EntityBehaviours::Describe(std::size_t index) const
{
    if (!HasData() || index >= entities.size())
    {
        return Name(index) + ": no script";
    }
    const Entity& entity = entities[index];
    const BehaviourState& state = entity.state;
    std::string text = Name(index) + ": " + data.behaviours->program.Describe(state.ptr) + ", param " +
                       std::to_string(state.param);
    if (state.Word() == 0)
    {
        text += " (halted)";
    }
    if (entity.InitiallyHostile() && entity.enemy_ai)
    {
        text += " (enemy AI: stands)";
    }
    if (state.stopped != Stop::NONE)
    {
        text += std::string(" (") + StopName(state.stopped) + ")";
    }
    return text;
}
