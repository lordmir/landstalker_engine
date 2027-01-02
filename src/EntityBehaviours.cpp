#include "EntityBehaviours.h"

#include <cstdio>

#include "BehaviourContext.h"
#include "EngineWorld.h"
#include "EntityPlacement.h"
#include "InputPlaybackRules.h"
#include "SpawnRecord.h"
#include "script/ScriptHost.h"
#include "state/FlagSet.h"
#include "state/GameState.h"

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

    // Its command passes the player if it is MoveToTargetPosition (ApplyContactDamage, SB:234-235);
    // while g_PlayerHurtTimer runs (the state's), it is stopped by the player but doesn't hit them
    // (:200-203)
    SpriteStep Step(Context& c, bool no_clip)
    {
        SpriteStepOptions options;
        options.no_clip = no_clip;
        const GameState* state = c.owner.GetSession().state;
        options.player_hurt = state && state->transient.combat.hurt_timer != 0;
        options.passes_player = c.move_to_target >= 0 && c.state.cmd == c.move_to_target;
        // (CB10) The fireballs' burn and Gola's fireballs passing each other (combat.yaml's contact)
        if (const combat::SpawnRules* spawn = c.owner.GetSpawnRules())
        {
            options.burn_types = &spawn->burn_types;
            options.burn_bit = spawn->burn_bit;
            options.pass_type = spawn->pass_type;
        }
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
            // _initAmbush: move.b #$10,AIState(a1); move.b #$40,CombatFlags(a1): CF_ALT_ANIM_BANK
            // alone (also RoomEntities' alt_bank, which such a sprite always has)
            body.ai_state = SpriteBody::AI_STATE_AMBUSH;
            body.combat_flags = SpriteBody::CF_ALT_ANIM_BANK;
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
        return CheckZMoveCollision(c.bodies, c.self, c.hit, c.ZPassType());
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
        if (MoveSpriteDownToFloor(c.bodies, c.self, c.heightmap, c.hit, c.ZPassType()))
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
    // sub-positions, facing, size and height, graphic, InteractFlags, gold, CombatFlags, type and z;
    // its health its MaxHealth, its AIState 0; its flip or'ed with its spawn's; the box worked out
    // again). If a sprite or the heightmap won't have it there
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
        body.box.z = c.spawn.z;                 // :1880
        body.gold = c.spawn.gold;               // :1881
        body.combat_flags = c.spawn.combat;     // :1882
        // :1883 InitDialogue: the type it spawned as, its enemy AI that type's (as Reset finds it)
        c.entity.type = c.spawn.type;
        c.entity.enemy_ai = c.GetData().behaviours->FindEnemyAi(c.entity.type).has_value();
        body.health = body.max_health;          // :1884
        body.ai_state = 0;                      // :1885
        // What CollisionDetectNonHostile reads of it, with its gold back (ApplyEnemyStats)
        body.permanent = body.drop_chance == 1 && body.gold == 0;
        CalcSpriteHitbox(body, c.spawn.cell_x, c.spawn.cell_y, c.spawn.sub_x, c.spawn.sub_y, c.heightmap, c.rules);
        // AnimCtrl as it spawned: AC_FRAME_DIRTY clear (:1878), (CB12A) its low bits 1
        c.state.refresh_pose = false;
        body.anim_ctrl = 1;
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

    // EB_RunSpecialAI ($2B, spritebehaviours.asm): jmp j_RunEnemyAI_B
    Flow RunSpecialAi(Context& c)
    {
        return c.owner.RunSpecialAi(c);
    }

    // EB_PrintText ($59, spritebehaviours.asm:2045-2054): EntityBehaviours::PrintText
    Flow PrintTextCommand(Context& c)
    {
        return c.owner.PrintText(c);
    }

    // EB_StartLoCutscene ($4E) and EB_StartHiCutscene ($64, spritebehaviours.asm): the param, and
    // $100 + the param, to ProcessDialogueScriptAction (EntityBehaviours::StartCutscene)
    template <uint16_t BASE>
    Flow StartCutscene(Context& c)
    {
        return c.owner.StartCutscene(c, static_cast<uint16_t>(BASE + c.state.param));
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
        // $2B (EB_RunSpecialAI): the type's B routine (API 10: EntityBehaviours::RunSpecialAi)
        {"RunSpecialAI", 1, &RunSpecialAi},
        // The cutscene actions (the session's runner: SetCutsceneHost)
        {"StartLoCutscene", 2, &StartCutscene<0x000>},
        {"StartHiCutscene", 2, &StartCutscene<0x100>},
        // The script textbox's instant print (the session's: SetPrintTextHost)
        {"PrintText", 3, &PrintTextCommand},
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
    const std::vector<Binding>& playback_bindings = PlaybackBindings();
    all.insert(all.end(), playback_bindings.begin(), playback_bindings.end());
    const std::vector<Binding>& combat_bindings = CombatBindings();
    all.insert(all.end(), combat_bindings.begin(), combat_bindings.end());
    if (data.actions)
    {
        const std::vector<Binding>& carry_bindings = CarryBindings();
        all.insert(all.end(), carry_bindings.begin(), carry_bindings.end());
    }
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
    if (const auto ai = std::exchange(held_ai, std::nullopt))
    {
        Log("Enemy AI " + ai->routine + "'s tick (" + Name(ai->index) + ") is held by a cutscene or a text as the room is left: it ends there",
            "ai left");
    }
    entities.clear();
    watch.reset();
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
    // (CB10) InitSpritePalettes loads the room's sprite palettes over any projectile's colours
    projectile_palette = 0;
    // (CB12B) A new room: no spawn, no shake owed, LoadPal3Low's colours gone (the room's palettes)
    last_spawned.reset();
    shake_frames = 0;
    pal3_low = false;
    if (!HasData())
    {
        return;
    }
    room_name = room.info.name.empty() ? "Room " + std::to_string(room.info.index) : room.info.name;
    // (CB10) Room for the spawn slots past the room's entities (AiSpawnProjectile appends there,
    // while the run holds references to them): FindFreeSpriteSlot searches SPAWN_SLOTS at most
    entities.reserve(std::max(records.size(), SPAWN_SLOTS));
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
        // Its script as CheckFlags' passes left its word; its Init* as the spawn loaded it (saved
        // before CheckFlags)
        entity.state = record.script;
        entity.init_script = record.init_script;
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
    // (CB9) The frame's draw takes AC_FRAME_DIRTY too (LoadSprites)
    entities[index].ai_frame_dirty = false;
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

std::optional<std::size_t> EntityBehaviours::Run(SpriteList& bodies, const HeightmapCells& heightmap, GameRandom& random,
                                                 PendingHit& hit, const CollisionRules& rules, uint8_t vblank_in, std::size_t first)
{
    // The part before a stop for a sequence has had its sounds taken; its tile swaps stay the run's
    sounds.clear();
    if (first == 0)
    {
        tile_swaps.clear();
    }
    swap_journal.writes.clear();
    modal = false;
    suspended.reset();
    held_ai.reset();
    if (frozen || !HasData())
    {
        return std::nullopt;
    }
    vblank = vblank_in;
    // What the enemy AI's ticks inside the run run with (AiOnTick): the run's only
    run_parts = RunParts{&bodies, &heightmap, &random, &hit, &rules};
    struct EndRun
    {
        std::optional<RunParts>& parts;
        ~EndRun() { parts.reset(); }
    } end_run{run_parts};
    // A loop's stop lasts for the tick it ended
    for (std::size_t k = first; k < entities.size(); ++k)
    {
        if (entities[k].state.stopped == Stop::LOOP)
        {
            entities[k].state.stopped = Stop::NONE;
        }
    }
    // UpdateEntities (playerstats.asm:176-200), from the first entity on, each in room order, to the
    // list's end: move.b (a5),d0; bmi _entDone, tested as each slot is reached (a tick's spawn into
    // the end slot reopens the list at once)
    for (std::size_t k = first; k < entities.size() && k + 1 < bodies.size(); ++k)
    {
        if (PastListEnd(bodies, k + 1))
        {
            break;
        }
        Entity& entity = entities[k];
        const bool parked = bodies[k + 1].parked != SpriteBody::Parked::NO; // X $7F
        if (entity.InitiallyHostile())
        {
            // RunEnemyAI (enemyaidispatch.asm:7-29): a parked one's AI may bring it back
            // (CheckRespawnGhost, CB9), and one whose type (as it is now: DispatchEnemyAI looks it up
            // each tick) has enemy AI runs its A routine; any other runs its script
            if (parked)
            {
                CheckRespawnGhost(k, bodies, random);
                if (suspended)
                {
                    return k;
                }
                if (std::exchange(modal, false) && entity.state.stopped != Stop::LOOP)
                {
                    return k;
                }
                continue;
            }
            if (const auto position = data.behaviours->FindEnemyAi(entity.type))
            {
                // (The body's behaviour word is kept by what changes the script inside the AI's
                // tick: AiLoadBehaviour and AiOnTick, as the game's LoadSpriteBehaviour writes it)
                RunAi(k, *position, bodies, random);
                if (suspended)
                {
                    return k;
                }
                // (CB12B) A ScreenShake in its tick: the frames after it (the session's), then the
                // entities after it
                if (shake_frames > 0)
                {
                    modal = false;
                    return k;
                }
                if (std::exchange(modal, false) && entity.state.stopped != Stop::LOOP)
                {
                    return k;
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
        // A cutscene holds the frame inside the tick (Resume goes on)
        if (suspended)
        {
            return k;
        }
        // (CB12B) A ScreenShake in an AI's B routine its script ran ($2B)
        if (shake_frames > 0)
        {
            modal = false;
            return k;
        }
        // A command stopped the game (its text): the entities after it run once it's over. (A tick
        // that was undone stops nothing: its command's call is undone with it, see Item.)
        if (std::exchange(modal, false) && entity.state.stopped != Stop::LOOP)
        {
            return k;
        }
    }
    return std::nullopt;
}

std::optional<std::size_t> EntityBehaviours::Resume(ResumeMode mode, SpriteList& bodies, const HeightmapCells& heightmap,
                                                    GameRandom& random, PendingHit& hit, const CollisionRules& rules,
                                                    bool same_frame)
{
    if (!suspended)
    {
        return std::nullopt;
    }
    const Suspended was = *std::exchange(suspended, std::nullopt);
    const std::size_t k = was.index;
    const std::size_t place = was.place;
    resume_record = was.kind == Suspended::Kind::PRINT_TEXT ? 3 : 2;
    // The part before has had its sounds taken (as for a stop after a sequence)
    sounds.clear();
    swap_journal.writes.clear();
    if (mode == ResumeMode::ABANDON || k >= entities.size() || k + 1 >= bodies.size())
    {
        if (const auto ai = std::exchange(held_ai, std::nullopt); ai && k < entities.size() && ai->index < entities.size())
        {
            Log("A cutscene that " + Name(k) + "'s script started inside enemy AI " + ai->routine + "'s tick (" + Name(ai->index) +
                    ") failed, or abandoned it (where the game's stack has the AI's calls on it: it crashes): the AI's tick ends there",
                "ai abandon");
        }
        return std::nullopt;
    }
    {
        run_parts = RunParts{&bodies, &heightmap, &random, &hit, &rules};
        struct EndRun
        {
            std::optional<RunParts>& parts;
            ~EndRun() { parts.reset(); }
        } end_run{run_parts};
        resume_same_frame = same_frame;
        Tick(k, bodies, heightmap, random, hit, rules, true);
        bodies[k + 1].behaviour_param = entities[k].state.Word();
        if (held_ai && !suspended)
        {
            const HeldAi ai = *std::exchange(held_ai, std::nullopt);
            script::ScriptHost* host = session.scripts ? session.scripts->Get() : nullptr;
            if (host && ai.index < entities.size() && ai.index + 1 < bodies.size())
            {
                CallAi(*host, ai.index, ai.routine, bodies, random, true);
            }
        }
        resume_same_frame = false;
    }
    if (suspended)
    {
        suspended->place = place;
        return place;
    }
    // (As after an entity's turn in Run)
    if (shake_frames > 0)
    {
        modal = false;
        return place;
    }
    if (std::exchange(modal, false) && entities[place].state.stopped != Stop::LOOP)
    {
        return place;
    }
    // The rest of the tick's sounds come before those of the entities after it
    const std::vector<uint8_t> resumed = sounds;
    const std::optional<std::size_t> stopped = Run(bodies, heightmap, random, hit, rules, vblank, place + 1);
    sounds.insert(sounds.begin(), resumed.begin(), resumed.end());
    return stopped;
}

void EntityBehaviours::SaveBehaviour(std::size_t index, uint8_t speed)
{
    if (index >= entities.size())
    {
        return;
    }
    Entity& entity = entities[index];
    entity.saved = {entity.state.ptr, entity.state.param, entity.state.cmd, speed, entity.state.stopped};
}

void EntityBehaviours::SetWord(std::size_t index, uint16_t word, SpriteList& bodies)
{
    if (index >= entities.size())
    {
        return;
    }
    BehaviourState& state = entities[index].state;
    state.cmd = static_cast<uint8_t>(word & 0xFF);
    state.param = static_cast<uint8_t>(word >> 8);
    state.stopped = Stop::NONE;
    if (index + 1 < bodies.size())
    {
        bodies[index + 1].behaviour_param = word;
    }
}

combat::EnemySlots::Load EntityBehaviours::LoadBehaviourNow(std::size_t index, uint16_t behaviour, SpriteList& bodies)
{
    combat::EnemySlots::Load load;
    if (index >= entities.size() || !HasData())
    {
        return load;
    }
    const BehaviourProgram& program = data.behaviours->program;
    BehaviourState& state = entities[index].state;
    if (behaviour >= program.GetScriptCount())
    {
        // (As AiLoadBehaviour: the game sums the lengths on past the table)
        state.ptr = static_cast<uint32_t>(program.GetSize());
        state.stopped = Stop::END;
        Log(Name(index) + " is given behaviour " + std::to_string(behaviour) + " by combat, which the program hasn't: it runs no script",
            "combat behaviour " + std::to_string(behaviour));
        load.offset = state.ptr;
        return load;
    }
    // LoadSpriteBehaviour: d1 the sum of the lengths before it (its start), d2 the last length added
    load.offset = program.GetScriptStart(behaviour);
    if (behaviour > 0)
    {
        load.length = static_cast<uint8_t>(load.offset - program.GetScriptStart(behaviour - 1u));
    }
    state.ptr = load.offset;
    state.cmd = program.GetByte(state.ptr);
    state.param = program.GetByte(state.ptr + 1);
    state.stopped = Stop::NONE;
    if (index + 1 < bodies.size())
    {
        bodies[index + 1].behaviour_param = state.Word();
    }
    return load;
}

void EntityBehaviours::SetEntityType(std::size_t index, uint16_t type)
{
    if (index >= entities.size())
    {
        return;
    }
    Entity& entity = entities[index];
    entity.type = static_cast<uint16_t>(type & 0x3FF);
    entity.enemy_ai = HasData() && data.behaviours->FindEnemyAi(entity.type).has_value();
}

void EntityBehaviours::SetInitHostile(std::size_t index, bool hostile)
{
    if (index >= entities.size())
    {
        return;
    }
    uint8_t& interact = entities[index].spawn.interact;
    interact = static_cast<uint8_t>(hostile ? interact | SpriteBody::IF_HOSTILE : interact & ~SpriteBody::IF_HOSTILE);
}

void EntityBehaviours::MarkLootFrameDirty(std::size_t index)
{
    if (index < entities.size())
    {
        entities[index].loot_frame_dirty = true;
    }
}

void EntityBehaviours::ClearScriptPosition(std::size_t index)
{
    if (index < entities.size())
    {
        entities[index].state.ptr = BehaviourState::NO_SCRIPT;
    }
}

void EntityBehaviours::RunEnemyAiB(std::size_t index, SpriteList& bodies)
{
    // _MummyRevive's jsr j_RunEnemyAI_B, at :34: DispatchEnemyAI's B routine, then OnTick. The
    // engine runs neither outside UpdateEntities yet: a routine without a body takes the interim
    // (RunSpecialAi: IF_HURT cleared), one with a body is logged
    if (index >= entities.size() || index + 1 >= bodies.size() || !HasData())
    {
        return;
    }
    const auto position = data.behaviours->FindEnemyAi(entities[index].type);
    const std::string routine = position ? RoutineName(*position) : std::string();
    script::ScriptSession* scripts = session.scripts;
    script::ScriptHost* host = scripts ? scripts->Peek() : nullptr;
    if (position && !(host && host->HasAi(routine)))
    {
        bodies[index + 1].interact = static_cast<uint8_t>(bodies[index + 1].interact & ~SpriteBody::IF_HURT);
        return;
    }
    Log("A revived " + Name(index) + " runs RunEnemyAI_B (_MummyRevive) outside UpdateEntities, which the engine doesn't run yet: "
        "it goes on with its A routine next frame", "revive b " + routine);
}

void EntityBehaviours::RunEnemyAiB(std::size_t index, SpriteList& bodies, const HeightmapCells& heightmap, GameRandom& random,
                                   PendingHit& hit, const CollisionRules& rules, const std::string& what)
{
    // _MummyRevive's jsr j_RunEnemyAI_B (combat.asm:747-772), after UpdateEntities: the B routine
    // and OnTick run as inside a run, with the frame's parts
    if (run_parts || index >= entities.size() || index + 1 >= bodies.size() || !HasData())
    {
        RunEnemyAiB(index, bodies);
        return;
    }
    run_parts = RunParts{&bodies, &heightmap, &random, &hit, &rules};
    struct EndRun
    {
        std::optional<RunParts>& parts;
        ~EndRun() { parts.reset(); }
    } end_run{run_parts};
    const auto position = data.behaviours->FindEnemyAi(entities[index].type);
    script::ScriptSession* scripts = session.scripts;
    script::ScriptHost* host = scripts ? scripts->Get() : nullptr;
    if (!position || !host || !host->HasAi(RoutineName(*position)))
    {
        RunEnemyAiB(index, bodies);
        return;
    }
    RunB(index, bodies, random, what);
}

bool EntityBehaviours::RunB(std::size_t index, SpriteList& bodies, GameRandom& random, const std::string& what)
{
    // RunEnemyAI_B (enemyaidispatch.asm:34-36): move.w #4,d1; bsr DispatchEnemyAI; bra j_j_OnTick.
    // A type without enemy AI: DispatchEnemyAI's OnTick, then RunEnemyAI_B's
    Entity& entity = entities[index];
    const auto position = data.behaviours->FindEnemyAi(entity.type);
    const auto tick = [&] {
        try
        {
            AiOnTick(index);
        }
        catch (const std::exception& e)
        {
            Log(Name(index) + "'s OnTick after its B routine (" + what + "): " + e.what(), "b tick " + what);
        }
    };
    script::ScriptSession* scripts = session.scripts;
    script::ScriptHost* host = scripts ? scripts->Get() : nullptr;
    if (!position)
    {
        tick();
        tick();
        return false;
    }
    const std::string& routine = RoutineName(*position);
    if (!host || !host->HasAi(routine))
    {
        // The interim (RunSpecialAi's): IF_HURT cleared
        bodies[index + 1].interact = static_cast<uint8_t>(bodies[index + 1].interact & ~SpriteBody::IF_HURT);
        return false;
    }
    journal.Clear();
    const BehaviourProgram& program = data.behaviours->program;
    Context context{program, entity.state, entity.spawn, bodies, static_cast<int>(index) + 1, *run_parts->heightmap,
                    *run_parts->rules, random, *run_parts->hit, move_timed, move_to_target, entity, vblank, sounds, *this};
    EngineWorld world(context);
    ++ai_depth;
    const script::ScriptHost::Outcome outcome =
        host->CallAi(routine, script::ScriptHost::AiEntry::RESET, world, static_cast<int>(index));
    --ai_depth;
    using Kind = script::ScriptHost::Outcome::Kind;
    if (outcome.kind == Kind::NOT_MET)
    {
        return false;
    }
    if (outcome.kind != Kind::MET)
    {
        Log("Enemy AI " + routine + "'s B routine (" + what + ") failed: " + outcome.message + " (first: " + Name(index) + ")",
            "b fault " + routine + " " + what);
        return false;
    }
    tick();
    return true;
}

void EntityBehaviours::CheckRespawnGhost(std::size_t index, SpriteList& bodies, GameRandom& random)
{
    // GhostGen's values (the code's immediates: cmpi.b #SpriteB_Ghost,InitSpriteGraphic(a5) and
    // cmpi.b #SpriteB_GhostGen,SpriteGraphic(a0)); without them (no Lua, no GhostGen body) no ghost
    // comes back, logged once
    script::ScriptSession* scripts = session.scripts;
    const script::ScriptLibrary::AiBody* gen = nullptr;
    if (scripts)
    {
        for (const auto& body : scripts->GetLibrary().ai_bodies)
        {
            if (body.name == "GhostGen")
            {
                gen = &body;
            }
        }
    }
    const auto value = [&](const char* name) -> std::optional<int64_t> {
        for (const auto& [key, v] : gen->params)
        {
            if (key == name)
            {
                return v;
            }
        }
        return std::nullopt;
    };
    const std::optional<int64_t> ghost = gen ? value("respawn.ghost_graphic") : std::nullopt;
    const std::optional<int64_t> generator = gen ? value("respawn.generator_graphic") : std::nullopt;
    if (!ghost || !generator)
    {
        if (FirstTime("respawn values"))
        {
            data.log("The archive has no GhostGen values (entities/enemy_ai/GhostGen.yaml's respawn.ghost_graphic and "
                     "respawn.generator_graphic): CheckRespawnGhost brings no ghost back");
        }
        return;
    }
    Entity& entity = entities[index];
    if (entity.spawn.graphic != static_cast<uint8_t>(*ghost))
    {
        return; // _noRespawn
    }
    // _genScan: the slots from Sprite1 on, to the list's end (a negative X word), for a generator
    // (its SpriteGraphic); one parked in Y too (the X:Y word's low byte $7F: HideSprite's,
    // MoveSpriteOffscreen's) brings none back
    std::optional<std::size_t> found;
    for (std::size_t s = 1; s < bodies.size() && !bodies[s].list_end; ++s)
    {
        if (bodies[s].graphic == static_cast<uint8_t>(*generator))
        {
            found = s;
            break;
        }
    }
    if (!found || bodies[*found].parked == SpriteBody::Parked::XY)
    {
        return;
    }
    // _genFound (:53-73): back as it spawned
    journal.Clear();
    SpriteBody& body = bodies[index + 1];
    const Entity::Spawn& spawn = entity.spawn;
    constexpr int PARKED_CELL = 0x7F;
    body.parked = spawn.cell_x != PARKED_CELL ? SpriteBody::Parked::NO
                                              : (spawn.cell_y == PARKED_CELL ? SpriteBody::Parked::XY : SpriteBody::Parked::X);
    body.facing = spawn.facing; // InitRotAndSize: facing, size and Height
    body.size = spawn.size;
    body.height = spawn.height;
    body.graphic = spawn.graphic;   // InitAnimCtrl: AC_FRAME_DIRTY as it spawned (clear), SpriteGraphic
    entity.ai_frame_dirty = false;
    body.anim_ctrl = 1; // (CB12A) and its low bits
    body.interact = spawn.interact;
    body.box.z = spawn.z;
    entity.state = entity.init_script; // InitBehavParam, InitBehaviourLUTPtr
    entity.state.spawn_flip = true;    // TileSource's flip or'ed back (after the script's state)
    body.behaviour_param = entity.state.Word();
    body.gold = spawn.gold;
    entity.type = spawn.type; // InitDialogue
    body.sprite_type = static_cast<uint8_t>(spawn.type & 0xFF); // (its low byte: SpriteType)
    entity.enemy_ai = data.behaviours->FindEnemyAi(entity.type).has_value();
    body.health = body.max_health;
    body.state_flags = static_cast<uint8_t>(body.state_flags & ~SpriteBody::SF_HIDDEN);
    body.ai_state = 0;
    body.combat_flags = 0; // clr.b CombatFlags (not InitCombatFlags)
    body.permanent = body.drop_chance == 1 && body.gold == 0;
    // TileSource: andi.b #$1F (the high byte's flips and tile bits kept: a spawn's, if one took the
    // slot) or'ed with InitTileSource's (the room's line); and the room's lists draw it as the room
    // placed it again (its graphic, type and line: a spawn that took the slot while it was hidden,
    // FindFreeSpriteSlot's, wrote none of the Init* fields)
    if (spawn_hooks.respawned)
    {
        spawn_hooks.respawned(index);
    }
    if (entity.ai_tile_source)
    {
        const int line = spawn_hooks.line ? spawn_hooks.line(index) : 0;
        entity.ai_tile_source = static_cast<uint16_t>((*entity.ai_tile_source & 0x1FFF) | ((line & 3) << 13));
    }
    CalcSpriteHitbox(body, spawn.cell_x, spawn.cell_y, spawn.sub_x, spawn.sub_y, *run_parts->heightmap, *run_parts->rules);
    if (!ValidateSpritePosition(bodies, static_cast<int>(index) + 1, *run_parts->heightmap))
    {
        MoveSpriteOffscreen(body); // (falls through into MoveSpriteOffscreen)
        return;
    }
    // FinishGhostRespawn (enemyaicommon.asm:27-42): its actions cleared, its pose to be reset
    // (AC_FRAME_DIRTY) and its animation started over: a ghost's at its materialise (AnimationIndex
    // 8), then its B routine (and OnTick)
    body.action = 0;
    body.prev_action = 0xFFFF;
    body.layout_dirty = true;
    entity.state.restart_animation = true;
    // AC_FRAME_DIRTY: UpdateFrames' _resetFrame poses it afresh (its idle cycle not stepped)
    entity.state.refresh_pose = true;
    entity.ai_frame_dirty = true;
    Log(Name(index) + " comes back (CheckRespawnGhost: its generator, entity " + std::to_string(*found - 1) + ", stands)",
        "respawn " + std::to_string(index));
    if (body.graphic == static_cast<uint8_t>(*ghost))
    {
        // (move.w #$8,AnimationIndex(a5): the frame's animation step, :44, reads PrevAction $FFFF
        // as an action changed and poses the queued action, the materialise never shown: the
        // restart above is that)
        RunB(index, bodies, random, "FinishGhostRespawn");
    }
}

EntityBehaviours::Placed EntityBehaviours::PlaceAtSpawn(SpriteList& bodies, std::size_t index, const Entity::Spawn& spawn,
                                                        std::size_t self, const HeightmapCells& heightmap,
                                                        const CollisionRules& rules)
{
    // The four word copies from the Init fields: X:Y (a $7F cell parked again, the list's end
    // marker, had the slot one, overwritten), SubX:SubY, RotationAndSize:Height, Z
    SpriteBody& body = bodies.at(index + 1);
    constexpr int PARKED_CELL = 0x7F;
    body.parked = spawn.cell_x != PARKED_CELL ? SpriteBody::Parked::NO
                                              : (spawn.cell_y == PARKED_CELL ? SpriteBody::Parked::XY : SpriteBody::Parked::X);
    body.list_end = false;
    body.facing = spawn.facing;
    body.size = spawn.size;
    body.height = spawn.height;
    body.box.z = spawn.z;
    // j_CalcSpriteHitbox (a1, the body), then j_ValidateSpritePosition (a5, the caller)
    CalcSpriteHitbox(body, spawn.cell_x, spawn.cell_y, spawn.sub_x, spawn.sub_y, heightmap, rules);
    const int caller = static_cast<int>(self) + 1;
    if (ValidateSpritePosition(bodies, caller, heightmap))
    {
        return Placed::YES;
    }
    // d7 as ValidateSpritePosition leaves it: 0 only for a collision with the player (slot 0)
    const bool scan_ends = CheckForCollision(bodies, caller, bodies[static_cast<std::size_t>(caller)].box) == 0;
    return scan_ends ? Placed::NO_SCAN_ENDS : Placed::NO;
}

bool EntityBehaviours::AiPositionValid(std::size_t index) const
{
    if (!run_parts)
    {
        throw world::Refused("position_valid runs only while the entities run (an enemy AI's tick)");
    }
    if (index >= entities.size() || index + 1 >= run_parts->bodies->size())
    {
        throw std::out_of_range("no entity " + std::to_string(index));
    }
    return ValidateSpritePosition(*run_parts->bodies, static_cast<int>(index) + 1, *run_parts->heightmap);
}

bool EntityBehaviours::AiSpawnProjectile(std::size_t index, uint8_t kind, uint16_t strength)
{
    if (!run_parts)
    {
        throw world::Refused("spawn_projectile runs only while the entities run (an enemy AI's tick)");
    }
    SpriteList& bodies = *run_parts->bodies;
    if (index >= entities.size() || index + 1 >= bodies.size())
    {
        throw std::out_of_range("no entity " + std::to_string(index));
    }
    if (!spawn_rules)
    {
        throw world::Unsupported{world::ENEMY_AI};
    }
    const combat::SpawnRules& rules = *spawn_rules;
    // _projectileGraphics-1(pc,d0.w): the kind, 1-based
    if (kind == 0 || kind > rules.projectile_types.size())
    {
        throw std::invalid_argument("spawn_projectile's kind " + std::to_string(kind) + " is past SpawnSmallProjectile's " +
                                    std::to_string(rules.projectile_types.size()) + " (combat.yaml's spawn.projectile_types)");
    }
    // FindFreeSpriteSlot (spritebehaviours.asm:2509-2531), the slot made ready (AiFreeSlot)
    const std::optional<std::size_t> slot = AiFreeSlot(bodies);
    if (!slot)
    {
        return false;
    }
    const std::size_t k = *slot;
    const SpriteBody& caster = bodies[index + 1];
    SpriteBody& body = bodies[k + 1];
    Entity& entity = entities[k];
    // One cell ahead of the caster (move.w X(a5),d0: NE Y - 1, SE X + 1, SW Y + 1, NW X - 1), its
    // facing alone in RotationAndSize, AttackStrength, Z + projectile_z, SubX and SubY the
    // caster's, TileSource, BehaviourLUTIndex and Speed (projectilespawn.asm)
    int x = caster.cell_x;
    int y = caster.cell_y;
    switch (caster.facing & SpriteBody::FACING_MASK)
    {
    case SpriteBody::FACING_NE: --y; break;
    case SpriteBody::FACING_SE: ++x; break;
    case SpriteBody::FACING_SW: ++y; break;
    default: --x; break;
    }
    const int sub_x = caster.centre_x & 0x0F;
    const int sub_y = caster.centre_y & 0x0F;
    const uint8_t type = rules.projectile_types[kind - 1u];
    body.parked = SpriteBody::Parked::NO;
    body.list_end = false;
    body.facing = static_cast<uint8_t>(caster.facing & SpriteBody::FACING_MASK);
    body.attack_strength = strength;
    body.box.z = static_cast<uint16_t>(caster.box.z + rules.projectile_z);
    body.speed = rules.projectile_speed;
    entity.ai_tile_source = rules.projectile_tiles; // (CB12B)
    AiInitSpawned(index, k, type, x, y, sub_x, sub_y, rules.projectile_behaviour, rules.ProjectileLine(), bodies);
    return true;
}

std::optional<std::size_t> EntityBehaviours::FindFreeSpriteSlot(const SpriteList& bodies) const
{
    // FindFreeSpriteSlot (spritebehaviours.asm:2509-2531): the first of spawn.slots slots after the
    // player's whose X:Y word is negative (the table's end: past the room's entities, or a sprite a
    // cutscene ended the list at) or $7F7F with SF_HIDDEN (a despawned sprite); none, the carry
    for (std::size_t k = 0; k < spawn_rules->slots; ++k)
    {
        if (k >= entities.size() || k + 1 >= bodies.size())
        {
            return k;
        }
        const SpriteBody& body = bodies[k + 1];
        if (body.list_end || (body.parked == SpriteBody::Parked::XY && (body.state_flags & SpriteBody::SF_HIDDEN)))
        {
            return k;
        }
    }
    return std::nullopt;
}

std::optional<std::size_t> EntityBehaviours::AiFreeSlot(SpriteList& bodies)
{
    const std::optional<std::size_t> slot = FindFreeSpriteSlot(bodies);
    if (!slot)
    {
        return std::nullopt;
    }
    const std::size_t k = *slot;
    const bool appended = k >= entities.size();
    if (appended && k != entities.size())
    {
        throw std::logic_error("a spawn past the room's entities' end");
    }
    // What the spawn writes, kept for the AI call's undo: an appended slot goes again, a reused one
    // is put back (its body, its script and spawn, the room's lists: SpawnHooks::spawned's undo)
    const void* key = reinterpret_cast<const char*>(this) + 1 + k; // (a key of its own for each slot)
    if (appended)
    {
        if (entities.size() == entities.capacity())
        {
            // (The run holds references to the entities: Reset keeps room for the spawn slots, so
            // this never happens; the bodies are named by index)
            throw std::logic_error("no room kept for a spawned sprite");
        }
        entities.emplace_back();
        SpriteBody fresh;
        fresh.moved_dir_flags = 0; // (ClearSpriteTable's zeros, past the table's end)
        bodies.push_back(fresh);
        journal.Undo(key, [this, &bodies, k] {
            if (entities.size() == k + 1 && bodies.size() == k + 2)
            {
                if (spawn_hooks.spawned)
                {
                    spawn_hooks.spawned(k, 0, true);
                }
                entities.pop_back();
                bodies.pop_back();
            }
        });
    }
    else
    {
        journal.Body(bodies, k + 1);
        journal.Undo(key, [this, k, was = entities[k]] {
            if (k < entities.size())
            {
                if (spawn_hooks.spawned)
                {
                    spawn_hooks.spawned(k, 0, true);
                }
                entities[k] = was;
            }
        });
    }
    last_spawned = k; // (CB12B)
    return k;
}

void EntityBehaviours::AiInitSpawned(std::size_t index, std::size_t k, uint8_t type, int x, int y, int sub_x, int sub_y, uint16_t behaviour,
                                     int line, SpriteList& bodies)
{
    SpriteBody& body = bodies[k + 1];
    Entity& entity = entities[k];
    // InitSpawnedSprite (spritebehaviours.asm:2535-2560): StateFlags and InteractFlags cleared,
    // SpriteType, SpriteGraphic (LookupSpriteGfxIndex), size and Height (GetSpriteDims), the
    // hitbox (CalcSpriteHitbox), the pose for its facing (SetSpriteRotationAnimFlags, the room's
    // side), RF_LAYOUT_DIRTY, the table's end after it, its script (LoadSpriteBehaviour)
    body.state_flags = 0;
    body.interact = 0;
    body.sprite_type = type;
    // The Dialogue word's type: SpriteType its low byte, the high bits as they were (an appended
    // slot's entity is a fresh one: 0)
    entity.type = static_cast<uint16_t>((entity.type & 0x300) | type);
    entity.enemy_ai = data.behaviours->FindEnemyAi(entity.type).has_value();
    entity.ai_stopped = false;
    const std::optional<SpawnLook> look = spawn_hooks.look ? spawn_hooks.look(entity.type) : std::nullopt;
    if (look)
    {
        body.graphic = look->graphic;
        body.size = look->size;
        body.height = look->height;
    }
    else
    {
        Log(Name(index) + " spawns entity type " + std::to_string(entity.type) +
                ", which entities/entities.yaml hasn't: it has no graphic, size or height (0)",
            "spawn type " + std::to_string(entity.type));
        body.graphic = 0;
        body.size = 0;
        body.height = 0;
    }
    CalcSpriteHitbox(body, x, y, sub_x, sub_y, *run_parts->heightmap, *run_parts->rules);
    if (data.rules)
    {
        // SetSpriteRotationAnimFlags' body part (_initAmbush), as for a room's sprite
        const auto special = data.rules->spawn_poses.find(body.graphic);
        if (special != data.rules->spawn_poses.end() && !special->second.flip_with_facing)
        {
            body.ai_state = SpriteBody::AI_STATE_AMBUSH;
            body.combat_flags = SpriteBody::CF_ALT_ANIM_BANK;
        }
    }
    body.layout_dirty = true;
    if (k + 2 < bodies.size())
    {
        journal.Body(bodies, k + 2); // (the next slot: the spawn's undo puts it back too)
    }
    CloseListAfterSpawn(bodies, k + 1);
    LoadBehaviourNow(k, behaviour, bodies);
    // (InitSpawnedSprite writes no Init* field: InitBehaviourLUTPtr and InitBehavParam stay the
    // room's, which CheckRespawnGhost puts back into a ghost's slot a spawn took: init_script kept)
    // Then CF_INVINCIBLE, IF_HOSTILE in InteractFlags and InitInteractFlags
    body.combat_flags = static_cast<uint8_t>(body.combat_flags | SpriteBody::CF_INVINCIBLE);
    body.interact = static_cast<uint8_t>(body.interact | SpriteBody::IF_HOSTILE);
    entity.spawn.interact = static_cast<uint8_t>(entity.spawn.interact | SpriteBody::IF_HOSTILE);
    entity.state.rotation_pose = true;
    if (spawn_hooks.spawned)
    {
        spawn_hooks.spawned(k, line, false);
    }
}

std::optional<std::size_t> EntityBehaviours::AiSpawnSprite(std::size_t index, const world::World::SpriteSpawn& spawn)
{
    if (!run_parts)
    {
        throw world::Refused("spawn_sprite runs only while the entities run (an enemy AI's tick)");
    }
    SpriteList& bodies = *run_parts->bodies;
    if (index >= entities.size() || index + 1 >= bodies.size())
    {
        throw std::out_of_range("no entity " + std::to_string(index));
    }
    if (!spawn_rules)
    {
        throw world::Unsupported{world::ENEMY_AI};
    }
    // (CB12B) _spawnFireball (ifrit.asm, gola.asm): FindFreeSpriteSlot, then X and SubX (lsr.w #4 /
    // andi.b #$0F of the fine word: the cell byte), Y and SubY, RotationAndSize the facing alone,
    // AttackStrength, Z, TileSource, BehaviourLUTIndex, Speed, FallRate $80 (no gravity), then
    // InitSpawnedSprite and CF_INVINCIBLE, IF_HOSTILE in InteractFlags and InitInteractFlags
    const std::optional<std::size_t> slot = AiFreeSlot(bodies);
    if (!slot)
    {
        return std::nullopt;
    }
    const std::size_t k = *slot;
    SpriteBody& body = bodies[k + 1];
    Entity& entity = entities[k];
    body.parked = SpriteBody::Parked::NO;
    body.list_end = false;
    body.facing = static_cast<uint8_t>((spawn.facing & 3) << 6);
    body.attack_strength = spawn.strength;
    body.box.z = spawn.z;
    body.speed = spawn.speed;
    if (!spawn.gravity)
    {
        body.fall_rate = SpriteBody::FALL_RATE_NO_GRAVITY;
    }
    entity.ai_tile_source = spawn.tiles;
    AiInitSpawned(index, k, spawn.type, (spawn.fine_x >> 4) & 0xFF, (spawn.fine_y >> 4) & 0xFF, spawn.fine_x & 0x0F, spawn.fine_y & 0x0F,
                  spawn.behaviour, (spawn.tiles >> 13) & 3, bodies);
    return k;
}

uint32_t EntityBehaviours::AiScreenShake()
{
    if (!run_parts)
    {
        throw world::Refused("screen_shake runs only while the entities run (an enemy AI's tick)");
    }
    if (!spawn_rules)
    {
        throw world::Unsupported{world::ENEMY_AI};
    }
    const uint32_t frames = spawn_rules->screen_shake.Frames();
    journal.Undo(&shake_frames, [this, was = shake_frames] { shake_frames = was; });
    shake_frames += frames;
    return frames;
}

void EntityBehaviours::AiTileSwap(uint8_t trigger)
{
    if (!run_parts)
    {
        throw world::Refused("tile_swap runs only while the entities run (an enemy AI's tick)");
    }
    // The map's cells and the run's swaps put back with the AI call's undo (once a call: the first
    // swap's sizes)
    journal.Undo(&swap_journal, [this, writes = swap_journal.writes.size(), swaps = tile_swaps.size()] {
        swap_journal.Undo(writes);
        tile_swaps.resize(std::min(tile_swaps.size(), swaps));
    });
    if (!TriggerTileSwap(trigger))
    {
        throw world::Refused("DoTileSwap " + std::to_string(trigger) + ": the room has no such tile swap (the game hangs)");
    }
}

void EntityBehaviours::AiWriteCram(uint8_t entry, uint16_t colour)
{
    if (!spawn_hooks.cram)
    {
        throw world::Unsupported{world::ENEMY_AI};
    }
    const uint16_t was = spawn_hooks.cram(entry, colour);
    journal.Undo(reinterpret_cast<const char*>(&spawn_hooks) + entry, [this, entry, was] { spawn_hooks.cram(entry, was); });
}

void EntityBehaviours::AiLoadPal3Low()
{
    if (!spawn_hooks.pal3_low || !spawn_rules || !spawn_rules->pal3_low)
    {
        throw world::Unsupported{world::ENEMY_AI};
    }
    journal.Undo(&pal3_low, [this, was = pal3_low] {
        pal3_low = was;
        spawn_hooks.pal3_low(was);
    });
    pal3_low = true;
    spawn_hooks.pal3_low(true);
}

uint16_t EntityBehaviours::AiTileSource(std::size_t index) const
{
    const Entity& entity = entities.at(index);
    if (entity.ai_tile_source)
    {
        return static_cast<uint16_t>(*entity.ai_tile_source & ~0x0800);
    }
    // A room's sprite: its palette line, as the room's lists have it (the tiles' VRAM place is the
    // engine's own: 0)
    const int line = spawn_hooks.line ? spawn_hooks.line(index) : 0;
    return static_cast<uint16_t>((line & 3) << 13);
}

void EntityBehaviours::AiSetTileSource(std::size_t index, uint16_t word)
{
    Entity& entity = entities.at(index);
    const int line = (word >> 13) & 3;
    const int was_line = spawn_hooks.line ? spawn_hooks.line(index) : line;
    journal.Undo(&entity.ai_tile_source, [this, &entity, index, was = entity.ai_tile_source, was_line] {
        entity.ai_tile_source = was;
        if (spawn_hooks.set_line)
        {
            spawn_hooks.set_line(index, was_line);
        }
    });
    entity.ai_tile_source = word;
    if (line != was_line && spawn_hooks.set_line)
    {
        spawn_hooks.set_line(index, line);
    }
}

std::optional<std::size_t> EntityBehaviours::SpawnChargeProjectile(const combat::EnemySlots::ChargeProjectile& spawn, SpriteList& bodies,
                                                                    const HeightmapCells& heightmap, const CollisionRules& rules)
{
    if (!spawn_rules)
    {
        Log("The charged Ice Sword's projectile needs combat.yaml's spawn rules (spawn.slots): none spawns", "charge projectile");
        return std::nullopt;
    }
    // FindFreeSpriteSlot, as AiSpawnProjectile's
    const std::optional<std::size_t> slot = FindFreeSpriteSlot(bodies);
    if (!slot)
    {
        return std::nullopt;
    }
    const std::size_t k = *slot;
    const bool appended = k >= entities.size();
    if (appended)
    {
        if (k != entities.size() || bodies.size() != k + 1)
        {
            throw std::logic_error("a spawn past the room's entities' end");
        }
        entities.emplace_back();
        SpriteBody fresh;
        fresh.moved_dir_flags = 0; // (ClearSpriteTable's zeros, past the table's end)
        bodies.push_back(fresh);
    }
    SpriteBody& body = bodies[k + 1];
    Entity& entity = entities[k];
    // move.w d0,(a1); RotationAndSize = the facing; Z; SubX:SubY; TileSource; BehaviourLUTIndex; Speed
    body.parked = SpriteBody::Parked::NO;
    body.list_end = false;
    body.facing = spawn.facing;
    body.box.z = spawn.z;
    body.speed = spawn.speed;
    // InitSpawnedSprite: StateFlags and InteractFlags cleared, SpriteType, the look, the hitbox,
    // the pose (SetSpriteRotationAnimFlags), RF_LAYOUT_DIRTY, the script
    body.state_flags = 0;
    body.interact = 0;
    body.sprite_type = spawn.type;
    entity.type = static_cast<uint16_t>((appended ? 0 : entity.type & 0x300) | spawn.type);
    entity.enemy_ai = data.behaviours->FindEnemyAi(entity.type).has_value();
    entity.ai_stopped = false;
    const std::optional<SpawnLook> look = spawn_hooks.look ? spawn_hooks.look(entity.type) : std::nullopt;
    if (look)
    {
        body.graphic = look->graphic;
        body.size = look->size;
        body.height = look->height;
    }
    else
    {
        Log("The charged Ice Sword's projectile is entity type " + std::to_string(entity.type) +
                ", which entities/entities.yaml hasn't: it has no graphic, size or height (0)",
            "spawn type " + std::to_string(entity.type));
        body.graphic = 0;
        body.size = 0;
        body.height = 0;
    }
    CalcSpriteHitbox(body, spawn.cell_x, spawn.cell_y, spawn.sub_x, spawn.sub_y, heightmap, rules);
    if (data.rules)
    {
        const auto special = data.rules->spawn_poses.find(body.graphic);
        if (special != data.rules->spawn_poses.end() && !special->second.flip_with_facing)
        {
            body.ai_state = SpriteBody::AI_STATE_AMBUSH;
            body.combat_flags = SpriteBody::CF_ALT_ANIM_BANK;
        }
    }
    body.layout_dirty = true;
    if (k + 2 < bodies.size())
    {
        journal.Body(bodies, k + 2); // (the next slot: the spawn's undo puts it back too)
    }
    CloseListAfterSpawn(bodies, k + 1);
    LoadBehaviourNow(k, spawn.behaviour, bodies);
    // (No Init* field written: init_script stays the room's, as AiInitSpawned's)
    entity.state.rotation_pose = true;
    if (spawn_hooks.spawned)
    {
        spawn_hooks.spawned(k, (spawn.tiles >> 13) & 3, false);
    }
    return k;
}

bool EntityBehaviours::AiTeleportBesidePlayer(std::size_t index, uint16_t height)
{
    if (!run_parts)
    {
        throw world::Refused("teleport_beside_player runs only while the entities run (an enemy AI's tick)");
    }
    SpriteList& bodies = *run_parts->bodies;
    if (index >= entities.size() || index + 1 >= bodies.size())
    {
        throw std::out_of_range("no entity " + std::to_string(index));
    }
    if (!spawn_rules)
    {
        throw world::Unsupported{world::ENEMY_AI};
    }
    const combat::SpawnRules& rules = *spawn_rules;
    GameRandom& random = *run_parts->random;
    journal.Body(bodies, index + 1);
    // TeleportBesidePlayer (enemyteleport.asm): random(7) + 3 cells (addi.b), the other way for a
    // random(2) not 0, then along X (Y the player's) for a random(2) not 0, else along Y. SubX and
    // SubY stay.
    auto offset = static_cast<uint8_t>(random.Next(rules.teleport_spread) + rules.teleport_near);
    if (random.Next(rules.teleport_side_odds) & 0xFF)
    {
        offset = static_cast<uint8_t>(-offset);
    }
    const SpriteBody& player = bodies[0];
    SpriteBody& body = bodies[index + 1];
    int x = player.cell_x;
    int y = player.cell_y;
    if (random.Next(rules.teleport_axis_odds) & 0xFF)
    {
        x += static_cast<int8_t>(offset);
    }
    else
    {
        y += static_cast<int8_t>(offset);
    }
    SetPlaceByX(body, static_cast<uint8_t>(x));
    // j_j_CalcSpriteHitbox (with the Z it had), then Z the player's and HitBoxZEnd Z + height
    CalcSpriteHitbox(body, x, y, body.centre_x & 0x0F, body.centre_y & 0x0F, *run_parts->heightmap, *run_parts->rules);
    body.box.z = player.box.z;
    body.box.z_end = static_cast<uint16_t>(player.box.z + height);
    // j_ValidateSpritePosition: refused (the carry), Z and HitBoxZEnd out of the way, the place
    // kept; else the carry set
    if (!ValidateSpritePosition(bodies, static_cast<int>(index) + 1, *run_parts->heightmap))
    {
        body.box.z = rules.teleport_fail_z;
        body.box.z_end = rules.teleport_fail_z_end;
        return false;
    }
    return true;
}

void EntityBehaviours::AiProjectilePalette(uint8_t entry)
{
    journal.Undo(&projectile_palette, [this, was = projectile_palette] {
        projectile_palette = was;
        if (spawn_hooks.projectile_palette)
        {
            spawn_hooks.projectile_palette(was);
        }
    });
    projectile_palette = entry;
    if (spawn_hooks.projectile_palette)
    {
        spawn_hooks.projectile_palette(entry);
    }
}

void EntityBehaviours::AiCalcHitbox(std::size_t index)
{
    if (!run_parts)
    {
        throw world::Refused("calc_hitbox runs only while the entities run (an enemy AI's tick)");
    }
    SpriteList& bodies = *run_parts->bodies;
    if (index >= entities.size() || index + 1 >= bodies.size())
    {
        throw std::out_of_range("no entity " + std::to_string(index));
    }
    journal.Body(bodies, index + 1);
    SpriteBody& body = bodies[index + 1];
    CalcSpriteHitbox(body, body.cell_x, body.cell_y, body.centre_x & 0x0F, body.centre_y & 0x0F, *run_parts->heightmap,
                     *run_parts->rules);
}

std::optional<EntityBehaviours::AiPose> EntityBehaviours::TakeAiPose(std::size_t index)
{
    if (index >= entities.size())
    {
        return std::nullopt;
    }
    return std::exchange(entities[index].ai_pose, std::nullopt);
}

std::optional<std::pair<uint16_t, uint16_t>> EntityBehaviours::TakeSpecialPose(std::size_t index)
{
    if (index >= entities.size())
    {
        return std::nullopt;
    }
    return std::exchange(entities[index].state.special_pose, std::nullopt);
}

void EntityBehaviours::Tick(std::size_t index, SpriteList& bodies, const HeightmapCells& heightmap, GameRandom& random,
                            PendingHit& hit, const CollisionRules& rules, bool resumed)
{
    BehaviourState& state = entities[index].state;
    const int self = static_cast<int>(index) + 1;
    // OnTick (spritebehaviourjumptable.asm:7-9): parked once it stands in a pit, and nothing more
    // this tick (DespawnSpriteInPit pops OnTick's return); then, carried or grabbed, it follows the
    // player (UpdateCarriedSpritePos)
    if (!resumed && DespawnSpriteInPit(bodies, self))
    {
        return;
    }
    if (!resumed)
    {
        UpdateCarriedSpritePos(bodies, self, data.actions ? data.actions->carry.keeps_facing_graphic : -1);
    }
    if (state.stopped == Stop::UNSUPPORTED || state.stopped == Stop::END || state.stopped == Stop::FAULT)
    {
        return;
    }
    const BehaviourProgram& program = data.behaviours->program;
    Context context{program, state, entities[index].spawn, bodies, self, heightmap, rules, random, hit,
                    move_timed, move_to_target, entities[index], vblank, sounds, *this};
    // After a cutscene: _runScript's ProcessNextCmdImmediately_2, on past its 2-byte record. What the
    // tick did before the cutscene is kept: the undo below goes back to here only.
    if (resumed)
    {
        behaviour::LoadNextCmd(context, resume_record);
    }
    // What the tick may have to undo: see LOOP_VISITS
    const uint32_t entry = state.ptr;
    const BehaviourState state_before = state;
    const Entity::Spawn spawn_before = entities[index].spawn;
    const uint16_t type_before = entities[index].type;
    const bool enemy_ai_before = entities[index].enemy_ai;
    const SpriteBody body_before = bodies[static_cast<std::size_t>(self)];
    // And what it writes outside its sprite: the others' speeds SetEntitySpeed writes
    // (Context::SetSpeed), the flags (WriteFlag) and its Lua's writes (EngineWorld)
    // (A tick inside an enemy AI's call, AiOnTick, keeps the journal: the call's undo needs it)
    if (ai_depth == 0)
    {
        journal.Clear();
    }
    const TickJournal::Mark journal_before = journal.Here(sounds, random);
    // And the map's cells (TriggerTileSwap)
    const std::size_t swap_writes_before = swap_journal.writes.size();
    const std::size_t tile_swaps_before = tile_swaps.size();
    const GameRandom random_before = random;
    const PendingHit hit_before = hit;
    const std::size_t sounds_before = sounds.size();
    // (Resumed in the frame it stopped in, after a cutscene that took no frame: the same tick's
    // counts go on, so a loop back to the cutscene is caught as a loop; so do they in the ticks an
    // enemy AI held there then runs)
    if (!resume_same_frame)
    {
        visits.clear();
    }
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
        // (Kept past it, not counted round to 0: an enemy AI held in this tick may tick the script on and on)
        if (count > LOOP_VISITS || ++count > LOOP_VISITS)
        {
            // The game would never leave this loop: the entity stands, its tick undone
            state = state_before;
            state.stopped = Stop::LOOP;
            entities[index].spawn = spawn_before;
            entities[index].type = type_before;
            entities[index].enemy_ai = enemy_ai_before;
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
        if (watch && watch->entity == index)
        {
            watch->arrivals += state.ptr == watch->record && watch->last != state.ptr ? 1 : 0;
            watch->last = state.ptr;
        }
        const Handler handler = handlers[state.cmd];
        if (!handler)
        {
            state.stopped = Stop::UNSUPPORTED;
            if (FirstTime("unsupported " + std::to_string(state.ptr)))
            {
                const std::string what = program.Describe(state.ptr);
                data.log(what + " is a command the engine doesn't run yet: each entity's script stops there (first: " +
                         Name(index) + ")" + (what.find("Cutscene") != std::string::npos ? "; cutscene actions wait for cutscenes" : ""));
            }
            return;
        }
        const Flow flow = handler(context);
        if (flow == Flow::SUSPEND)
        {
            // The cutscene runs now, the record not done: the tick so far stays (see Resume)
            suspended = Suspended{index, suspend_request.value_or(0)};
            suspended->place = index; // (an AI's: RunAi's, Resume's)
            if (suspend_text)
            {
                suspended->kind = Suspended::Kind::PRINT_TEXT;
                suspended->string = *suspend_text;
            }
            suspend_request.reset();
            suspend_text.reset();
            return;
        }
        if (flow == Flow::END_TICK && state.stopped != Stop::END)
        {
            return;
        }
    }
}

const std::string& EntityBehaviours::RoutineName(std::size_t position) const
{
    static const std::string none;
    const std::vector<std::string>& routines = data.behaviours->enemy_ai_routines;
    return position < routines.size() ? routines[position] : none;
}

void EntityBehaviours::RunAi(std::size_t index, std::size_t position, SpriteList& bodies, GameRandom& random)
{
    Entity& entity = entities[index];
    const std::string& routine = RoutineName(position);
    if (entity.ai_stopped)
    {
        return;
    }
    script::ScriptSession* scripts = session.scripts;
    script::ScriptHost* host = scripts ? scripts->Get() : nullptr;
    if (!host || !host->HasAi(routine))
    {
        if (FirstTime("enemy AI " + routine))
        {
            const auto type = data.types ? data.types->find(entity.type) : EntityTypes::const_iterator{};
            const std::string name = data.types && type != data.types->end() ? type->second.name + " (type " : "type (";
            data.log("Entities of " + name + std::to_string(entity.type) + ") run enemy AI routine " +
                     (routine.empty() ? std::string("(unnamed)") : routine) + " in the game, which " +
                     (!host ? "the archive's Lua can't run (" + (scripts && !scripts->Error().empty() ? scripts->Error() : std::string("no Lua")) + ")"
                            : std::string("the engine has no body for yet")) +
                     ": until it has, they stand, but hurt they run their knockback script (the A routines' shared start), "
                     "and its RunSpecialAI clears IF_HURT");
        }
        // (CB7, the interim) Every A routine starts btst #IF_HURT; bne: OnTick (the knockback
        // script the hit loaded), which ends at its RunSpecialAI
        if (index + 1 < bodies.size() && (bodies[index + 1].interact & SpriteBody::IF_HURT) && run_parts)
        {
            journal.Clear();
            try
            {
                AiOnTick(index);
            }
            catch (const std::exception& e)
            {
                Log(Name(index) + "'s knockback (the interim for enemy AI routine " + routine + "): " + e.what(),
                    "interim " + routine);
            }
        }
        return;
    }
    CallAi(*host, index, routine, bodies, random, false);
}

void EntityBehaviours::CallAi(script::ScriptHost& host, std::size_t index, const std::string& routine, SpriteList& bodies,
                              GameRandom& random, bool resumed)
{
    Entity& entity = entities[index];
    // The tick's writes are the AI call's (its undo, a fault's), its OnTicks' inside it; resumed, those
    // from there on only: what came before, the player has seen
    journal.Clear();
    const BehaviourProgram& program = data.behaviours->program;
    Context context{program, entity.state, entity.spawn, bodies, static_cast<int>(index) + 1, *run_parts->heightmap,
                    *run_parts->rules, random, *run_parts->hit, move_timed, move_to_target, entity, vblank, sounds, *this};
    EngineWorld world(context);
    ++ai_depth;
    const script::ScriptHost::Outcome outcome =
        resumed ? host.ResumeAi(world) : host.CallAi(routine, script::ScriptHost::AiEntry::TICK, world, static_cast<int>(index));
    --ai_depth;
    using Kind = script::ScriptHost::Outcome::Kind;
    if (outcome.kind == Kind::HELD)
    {
        // A cutscene or a text its on_tick's script started: it goes on once that is over (Resume)
        suspended->place = index;
        held_ai = HeldAi{index, routine};
        return;
    }
    if (outcome.kind == Kind::FAULT || outcome.kind == Kind::UNSUPPORTED)
    {
        // Its writes undone (the call's RollBack): it stands from now on in this room
        entity.ai_stopped = true;
        Log("Enemy AI " + routine + (host.IsStockAi(routine) ? " (stock: an engine bug)" : "") + " failed: " + outcome.message +
                ": the entity stands (first: " + Name(index) + ")",
            "ai fault " + routine);
        return;
    }
    if (outcome.kind == Kind::NOT_MET)
    {
        return; // a mod's routine out of the frame's total: it stands this frame
    }
    // enemy_tick (observe-only: its writes are undone, its random numbers drawn back)
    if (host.HasHook("enemy_tick"))
    {
        const std::size_t mark = world.Mark();
        const int64_t args[] = {static_cast<int64_t>(index)};
        world.ObserveOnly("enemy_tick");
        host.CallHook("enemy_tick", world, args);
        world.RollBack(mark);
    }
}

void EntityBehaviours::AiLoadBehaviour(std::size_t index, uint16_t behaviour)
{
    Entity& entity = entities.at(index);
    BehaviourState& state = entity.state;
    journal.Undo(&state, [&state, was = state] { state = was; });
    const BehaviourProgram& program = data.behaviours->program;
    if (behaviour >= program.GetScriptCount())
    {
        // The game would sum the table of lengths on past its end: as a spawn's behaviour past the
        // program (LoadSpawnScripts), the script stops
        state.ptr = static_cast<uint32_t>(program.GetSize());
        state.stopped = Stop::END;
        Log(Name(index) + "'s enemy AI loads behaviour " + std::to_string(behaviour) + ", which the program hasn't: it runs no script",
            "ai behaviour " + std::to_string(behaviour));
        return;
    }
    // LoadSpriteBehaviour (loadspritebehaviour.asm:38-57): BehaviourLUTPtr, BehavCmd, BehavParam.
    // (The engine's stop on the script it leaves is over: the new one runs.)
    state.ptr = program.GetScriptStart(behaviour);
    state.cmd = program.GetByte(state.ptr);
    state.param = program.GetByte(state.ptr + 1);
    state.stopped = Stop::NONE;
    if (run_parts && index + 1 < run_parts->bodies->size())
    {
        SpriteList& bodies = *run_parts->bodies;
        journal.Body(bodies, index + 1);
        bodies[index + 1].behaviour_param = state.Word();
    }
}

bool EntityBehaviours::AiOnTick(std::size_t index, bool may_hold)
{
    if (!run_parts)
    {
        throw world::Refused("on_tick runs only while the entities run (UpdateEntities: an enemy AI's tick, or what runs in one)");
    }
    if (ai_depth >= script::MAX_AI_DEPTH)
    {
        throw world::Refused("on_tick nests more than " + std::to_string(script::MAX_AI_DEPTH) +
                             " deep inside enemy AI (the game's stack would overflow)");
    }
    RunParts parts = *run_parts;
    SpriteList& bodies = *parts.bodies;
    if (index >= entities.size() || index + 1 >= bodies.size())
    {
        throw std::out_of_range("no entity " + std::to_string(index));
    }
    Entity& entity = entities[index];
    // What the tick writes, kept for the AI call's undo: its body, its script and spawn, its type,
    // the pending hit (a hostile's step into the player). (Its tile swaps aren't: a failed call
    // leaves them.)
    journal.Body(bodies, index + 1);
    journal.Undo(&entity, [&entity, state = entity.state, spawn = entity.spawn, type = entity.type, enemy_ai = entity.enemy_ai] {
        entity.state = state;
        entity.spawn = spawn;
        entity.type = type;
        entity.enemy_ai = enemy_ai;
    });
    PendingHit& hit = *parts.hit;
    journal.Undo(&hit, [&hit, was = hit] { hit = was; });
    ++ai_depth;
    const bool outer_may_hold = std::exchange(ai_may_hold, may_hold);
    Tick(index, bodies, *parts.heightmap, *parts.random, hit, *parts.rules);
    ai_may_hold = outer_may_hold;
    --ai_depth;
    bodies[index + 1].behaviour_param = entity.state.Word();
    // ((CB13) One that can't hold it may have a suspension from before it: the cutscene whose
    // RunEnemyAI_B runs it, CSA_0031's)
    return may_hold && suspended.has_value();
}

EntityBehaviours::Flow EntityBehaviours::RunSpecialAi(Context& c)
{
    const std::size_t index = static_cast<std::size_t>(c.self - 1);
    Entity& entity = c.entity;
    const auto position = data.behaviours->FindEnemyAi(entity.type);
    // DispatchEnemyAI with d1 = 4 (RunEnemyAI_B): a type not in EnemyTable runs OnTick there, then
    // RunEnemyAI_B's own bra j_j_OnTick runs it again
    const auto tick = [&] {
        try
        {
            AiOnTick(index);
        }
        catch (const std::exception& e)
        {
            c.state.stopped = Stop::FAULT;
            Log(c.program.Describe(c.state.ptr) + " (behaviour command $2B): " + e.what() + ": the entity's script stops there (first: " +
                    Name(index) + ")",
                "ai b tick");
        }
    };
    if (!position)
    {
        tick();
        tick();
        return Flow::END_TICK;
    }
    const std::string& routine = RoutineName(*position);
    script::ScriptSession* scripts = session.scripts;
    script::ScriptHost* host = scripts ? scripts->Get() : nullptr;
    if (!host || !host->HasAi(routine))
    {
        // (CB7, the interim, for EnemyTable types only) The B routine isn't run: IF_HURT cleared,
        // so the next hit lands, and the entity stands on the record (the A routine's interim runs
        // nothing until it is hurt again)
        journal.Body(c.bodies, static_cast<std::size_t>(c.self));
        c.Body().interact = static_cast<uint8_t>(c.Body().interact & ~SpriteBody::IF_HURT);
        Log(c.program.Describe(c.state.ptr) + " runs enemy AI routine " + routine + "'s B routine, which the engine " +
                (!host ? std::string("can't run (no Lua)") : std::string("has no body for yet")) +
                ": until it has, IF_HURT is cleared there and the entity stands (first: " + Name(index) + ")",
            "ai b " + routine);
        return Flow::END_TICK;
    }
    EngineWorld world(c);
    ++ai_depth;
    const script::ScriptHost::Outcome outcome =
        host->CallAi(routine, script::ScriptHost::AiEntry::RESET, world, static_cast<int>(index));
    --ai_depth;
    using Kind = script::ScriptHost::Outcome::Kind;
    if (outcome.kind == Kind::NOT_MET)
    {
        // A mod's routine out of the frame's total (limits.dispatch): not run this frame. $2B doesn't
        // move the script on, so the next frame's tick reaches it again (as RunAi's: it stands)
        return Flow::END_TICK;
    }
    if (outcome.kind != Kind::MET)
    {
        c.state.stopped = Stop::FAULT;
        Log("Enemy AI " + routine + "'s B routine (behaviour command $2B) failed: " + outcome.message +
                ": the entity's script stops there (first: " + Name(index) + ")",
            "ai b fault " + routine);
        return Flow::END_TICK;
    }
    tick();
    return Flow::END_TICK;
}

BehaviourProgram::WalkResult EntityBehaviours::WalkLock(uint32_t from, WalkMode mode, uint32_t features,
                                                       const InputPlaybackRules& rules, uint32_t target) const
{
    using Step = BehaviourProgram::WalkStep;
    if (!HasData())
    {
        return {};
    }
    const BehaviourProgram& program = data.behaviours->program;
    const auto ends_live = [&rules](std::size_t k) {
        return k < rules.sequences.size() && !rules.sequences[k].steps.empty() && !rules.sequences[k].steps.back().IsHold();
    };
    const auto holds = [&rules](std::size_t k) {
        return k < rules.sequences.size() && !rules.sequences[k].steps.empty() && rules.sequences[k].steps.back().IsHold();
    };
    return program.Walk(from, [&](uint32_t at) {
        if (mode == WalkMode::REACH && at == target)
        {
            return Step::RELEASE;
        }
        const uint8_t cmd = program.GetByte(at);
        const BehaviourProgram::Command* command = program.GetCommand(cmd);
        if (!handlers[cmd] || !command)
        {
            return Step::STOP;
        }
        const std::string& name = command->name;
        const uint8_t param = program.GetByte(at + 1);
        // A cutscene: what it does to the lock (none run: it stops there, as an unbound command)
        if (name == "StartLoCutscene" || name == "StartHiCutscene")
        {
            const uint16_t cutscene = static_cast<uint16_t>((name == "StartHiCutscene" ? 0x100 : 0) + param);
            return cutscene_host.lock ? cutscene_host.lock(cutscene, mode) : Step::STOP;
        }
        // DespawnEntity parks it; Pause 0 (a command word of 0) halts it there for good
        if (name == "DespawnEntity" || (name == "Pause" && param == 0))
        {
            return Step::STOP;
        }
        if (name == "WaitForCondition")
        {
            const cond::Compiled* condition = conditions->Find(param);
            if (!condition || (!condition->condition->lua && (condition->features & ~features) != 0))
            {
                return Step::STOP;
            }
            return Step::GO;
        }
        if (mode == WalkMode::REACH)
        {
            return Step::GO;
        }
        if (name == "ResetPlayback")
        {
            return Step::RELEASE;
        }
        const bool lock = name == "LockPlayerInput";
        if (lock || name == "PlaybackInput")
        {
            const std::size_t k = lock ? rules.lock : (param >= 0x80 ? 0 : param);
            if (ends_live(k))
            {
                return Step::RELEASE;
            }
            return holds(k) && mode == WalkMode::TAKEOVER ? Step::RELEASE : Step::GO;
        }
        return Step::GO;
    });
}

namespace
{
    // Why a cutscene or a text inside an enemy AI's call can't run (see Suspended): no stock script's
    constexpr const char* NO_HOLD_IN_AI = "it is inside an enemy AI's call that can't be held: $2B's (RunSpecialAI), or an "
                                          "e:on_tick() its Lua can't wait in";
}

EntityBehaviours::Flow EntityBehaviours::StartCutscene(Context& c, uint16_t cutscene)
{
    const std::size_t index = static_cast<std::size_t>(c.self - 1);
    std::string why;
    if (!cutscene_host.check)
    {
        why = "the engine runs no cutscenes here";
    }
    else if (ai_depth > 0 && !ai_may_hold)
    {
        why = NO_HOLD_IN_AI;
    }
    else
    {
        why = cutscene_host.check(cutscene, index);
    }
    if (why.empty())
    {
        c.Suspend(cutscene);
        return Flow::SUSPEND;
    }
    // As an unbound command: the script stops on the record for good, nothing of the cutscene run
    c.state.stopped = Stop::UNSUPPORTED;
    char name[16];
    std::snprintf(name, sizeof(name), "%03u", static_cast<unsigned>(cutscene));
    Log(c.program.Describe(c.state.ptr) + " starts Cutscene" + name + ", which the engine doesn't run yet (" + why +
            "): each entity's script stops there (first: " + Name(index) + ")",
        "cutscene " + std::to_string(c.state.ptr) + " " + std::to_string(cutscene));
    return Flow::END_TICK;
}

EntityBehaviours::Flow EntityBehaviours::PrintText(Context& c)
{
    // ReloadTextbox, then PrintStringInstantly of main string BehavParam << 8 | the record's third
    // byte, then LoadNextCmd(3) and ProcessNextCmd: the session's (Suspended, Kind::PRINT_TEXT)
    const std::size_t index = static_cast<std::size_t>(c.self - 1);
    const auto id = static_cast<uint16_t>((c.state.param << 8) | c.program.GetByte(c.state.ptr + 2));
    std::string why = print_text_check ? print_text_check() : "the engine has no script textbox here";
    if (why.empty() && ai_depth > 0 && !ai_may_hold)
    {
        why = NO_HOLD_IN_AI;
    }
    if (why.empty())
    {
        c.SuspendForText(id);
        return Flow::SUSPEND;
    }
    c.state.stopped = Stop::UNSUPPORTED;
    Log(c.program.Describe(c.state.ptr) + " prints main string " + std::to_string(id) + ", which the engine doesn't here (" + why +
            "): each entity's script stops there (first: " + Name(index) + ")",
        "print text " + std::to_string(c.state.ptr));
    return Flow::END_TICK;
}

void EntityBehaviours::Watch(std::size_t index, uint32_t at)
{
    watch = Watched{index, at, index < entities.size() ? entities[index].state.ptr : 0, 0};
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
    if (entity.InitiallyHostile() && data.behaviours->FindEnemyAi(entity.type))
    {
        const auto position = data.behaviours->FindEnemyAi(entity.type);
        text += " (enemy AI " + RoutineName(*position) + (entity.ai_stopped ? ": stopped, it stands)" : ")");
    }
    if (state.stopped != Stop::NONE)
    {
        text += std::string(" (") + StopName(state.stopped) + ")";
    }
    return text;
}
