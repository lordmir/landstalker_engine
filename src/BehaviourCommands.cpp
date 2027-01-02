#include "BehaviourContext.h"

#include "EnemyStats.h"
#include "SoundQueue.h"

#include <cstdio>

// The behaviour commands of the second batch, as EntityBehaviours.cpp's (the game's handlers,
// spritebehaviours.asm, "SB" below, byte for byte; each moves the script on by its record's size as
// the asm does): repeat blocks, steering to a target, following and fleeing the player, showing,
// hiding and despawning, hostility, another sprite's speed and hostility, walking backwards, the
// flashes and PlaySound. Their code is the same in every release (US, EUR, DE, FR, JP and the beta).

namespace
{
    using namespace behaviour;
    using Stop = BehaviourState::Stop;

    constexpr Flow STAY = Flow::END_TICK;

    // A room sprite's slot as $47 and $48 name it (Sprite1 + BehavParam * $80): the room's entity
    // param, past the player. In the game a slot past the table's 15 reads or writes the RAM after it;
    // here the room's list has no such limit (an entity past the 15th is as any other), and a slot
    // past the room's entities is logged: none.
    SpriteBody* RoomSlot(Context& c, const char* command)
    {
        const std::size_t index = static_cast<std::size_t>(c.state.param) + 1;
        if (index < c.bodies.size())
        {
            return &c.bodies[index];
        }
        c.Log(std::string(command) + " names room slot " + std::to_string(c.state.param) +
                  ", past the room's entities: nothing there (first: " + c.Name() + ")",
              std::string(command) + " slot");
        return nullptr;
    }

    // $0E EB_MakeVisible, $0F EB_MakeInvisible (SB:583-589): IF_NO_DRAW, which only drawing reads
    // (ProjectSpriteToScreen): it stays solid; on at once
    template <bool VISIBLE> Flow SetVisible(Context& c)
    {
        SpriteBody& body = c.Body();
        body.interact = VISIBLE ? static_cast<uint8_t>(body.interact & ~SpriteBody::IF_NO_DRAW)
                                : static_cast<uint8_t>(body.interact | SpriteBody::IF_NO_DRAW);
        return Next(c, 1);
    }

    // $44 EB_Hide (SB:1793-1795): SF_HIDDEN, not drawn and out of every solid test, its script running
    // on; on at once
    Flow Hide(Context& c)
    {
        c.Body().state_flags |= SpriteBody::SF_HIDDEN;
        return Next(c, 1);
    }

    // $45 EB_ShowWhenCollisionClear (SB:1798-1807): waits while any solid sprite, the player too,
    // overlaps its box (CheckForCollision); then shows it (SF_HIDDEN clear) and on at once
    Flow ShowWhenCollisionClear(Context& c)
    {
        if (CheckForCollision(c.bodies, c.self, c.Body().box) >= 0)
        {
            return STAY;
        }
        SpriteBody& body = c.Body();
        body.state_flags = static_cast<uint8_t>(body.state_flags & ~SpriteBody::SF_HIDDEN);
        return Next(c, 1);
    }

    // $47 EB_WaitSpriteNotHostile (SB:1810-1820): waits while room slot param is hostile (its
    // InteractFlags' IF_HOSTILE), then on at once. (An enemy killed without a drop keeps it: the wait
    // never ends.)
    Flow WaitSpriteNotHostile(Context& c)
    {
        const SpriteBody* other = RoomSlot(c, "WaitSpriteNotHostile");
        if (other && (other->interact & SpriteBody::IF_HOSTILE))
        {
            return STAY;
        }
        return Next(c, 2);
    }

    // $48 EB_SetEntitySpeed (SB:1823-1833): room slot param's whole Speed byte the record's third
    // byte; on at once
    Flow SetEntitySpeed(Context& c)
    {
        const uint8_t speed = c.program.GetByte(c.state.ptr + 2);
        if (SpriteBody* other = RoomSlot(c, "SetEntitySpeed"))
        {
            c.SetSpeed(*other, speed);
        }
        return Next(c, 3);
    }

    // $51 EB_MakeHostile (SB:1935-1940): IF_HOSTILE in InteractFlags and InitInteractFlags, which
    // UpdateEntities reads from the next tick on (enemy AI then, if its type has any), and its type's
    // enemy stats (GetEnemyStats: what touching it costs); on at once
    Flow MakeHostile(Context& c)
    {
        const EntityBehaviours::Data& data = c.GetData();
        SetHostile(c.Body(), c.entity.spawn.interact, data.types.get(), c.entity.type, data.rules.get(), true);
        return Next(c, 1);
    }

    // $52 EB_MakeNonHostile (SB:1943-1946): IF_HOSTILE cleared in both (its stats as they were); on
    // at once
    Flow MakeNonHostile(Context& c)
    {
        const EntityBehaviours::Data& data = c.GetData();
        SetHostile(c.Body(), c.entity.spawn.interact, data.types.get(), c.entity.type, data.rules.get(), false);
        return Next(c, 1);
    }

    // $3E EB_DespawnEntity (SB:1950-1951): HideSprite (SF_HIDDEN, parked at X and Y $7F), whose rts
    // ends the tick on the command: nothing after it runs (UpdateEntities skips it from then on)
    Flow DespawnEntity(Context& c)
    {
        HideSprite(c.Body());
        return STAY;
    }

    // $53 EB_DisableWalkBackwards, $54 EB_EnableWalkBackwards (SB:1958-1966): CombatFlags'
    // CF_WALK_BACKWARDS, which only its look reads (RoomEntities); on at once
    template <bool BACKWARDS> Flow SetWalkBackwards(Context& c)
    {
        SpriteBody& body = c.Body();
        body.combat_flags = BACKWARDS ? static_cast<uint8_t>(body.combat_flags | SpriteBody::CF_WALK_BACKWARDS)
                                      : static_cast<uint8_t>(body.combat_flags & ~SpriteBody::CF_WALK_BACKWARDS);
        return Next(c, 1);
    }

    // $5D EB_RepeatBegin (SB:2239-2248): the count (param; 0 keeps the count as it is: 256 the first
    // time, as the room loads it 0) and the block's start, the next record; on at once
    Flow RepeatBegin(Context& c)
    {
        if (c.state.param != 0)
        {
            c.state.repeat_count = c.state.param;
        }
        c.state.repeat_ptr = c.state.ptr + 2;
        return Next(c, 2);
    }

    // $5E EB_RepeatEnd (SB:2251-2258): the count down; at 0 on at once, else back to the block's start,
    // whose first command runs at once (this tick)
    Flow RepeatEnd(Context& c)
    {
        if (--c.state.repeat_count == 0)
        {
            return Next(c, 1);
        }
        c.state.ptr = c.state.repeat_ptr;
        return Next(c, 0);
    }

    // $5F EB_DecayFlash (SB:2262-2283): the count up, and IF_NO_DRAW flipped on each tick
    // DecayFlashFrames names; on (next tick) at the entry two before the table's end ($4C: so $54 is
    // never reached from 0), 27 flips from a count of 0, which leave it the other way round
    Flow DecayFlash(Context& c)
    {
        static constexpr uint8_t FRAMES[] = {0x08, 0x09, 0x10, 0x11, 0x17, 0x18, 0x1D, 0x1E, 0x22, 0x23,
                                             0x26, 0x27, 0x29, 0x2A, 0x2B, 0x2D, 0x2E, 0x31, 0x32, 0x36,
                                             0x37, 0x3C, 0x3D, 0x43, 0x44, 0x4B, 0x4C, 0x54, 0xFF, 0xFF};
        constexpr uint8_t END = 0xFF;
        const uint8_t count = ++c.state.param;
        for (std::size_t i = 0; FRAMES[i] != END; ++i)
        {
            if (FRAMES[i] != count)
            {
                continue;
            }
            c.Body().interact ^= SpriteBody::IF_NO_DRAW;
            if (FRAMES[i + 2] == END)
            {
                LoadNextCmd(c, 2);
            }
            break;
        }
        return STAY;
    }

    // $60 EB_FlashSpinAppear, $61 EB_FlashSpinDisappear (SB:2287-2326): on each tick whose count
    // (before DecayFlash's) masks to 0 (by $00, $01, $03 or $07 as the count passes $2C, $3C and $46:
    // slower and slower as it appears, faster as it disappears) a quarter turn clockwise, posed for
    // the facing (SetSpriteRotationAnimFlags: RoomEntities::SetRotationPose); then DecayFlash
    template <bool APPEAR> Flow FlashSpin(Context& c)
    {
        const uint8_t count = c.state.param;
        const int stage = count < 0x2C ? 0 : count < 0x3C ? 1 : count < 0x46 ? 2 : 3;
        static constexpr uint8_t MASKS[] = {0x00, 0x01, 0x03, 0x07};
        const uint8_t mask = MASKS[APPEAR ? stage : 3 - stage];
        if ((count & mask) == 0)
        {
            SpriteBody& body = c.Body();
            body.facing = static_cast<uint8_t>((body.facing + 0x40) & SpriteBody::FACING_MASK);
            c.state.rotation_pose = true;
            SetSpriteRotationAnimFlags(c);
            body.layout_dirty = true; // RF_LAYOUT_DIRTY (:2310)
        }
        return DecayFlash(c);
    }

    // $62 EB_PlaySound (SB:2329-2333): d0's low byte, the param, to the sound queue (trap #0) whatever
    // it is (an effect, music or a driver command: SoundQueue sorts them); it writes no g_BGM, so a
    // track it starts (a boss's) plays until the next room load or RestoreBGM. On at once. The game's
    // word is $01pp (the $01 ProcessNextCmd's lsl.w #2 of $62 left in d0); the engine's sounds are
    // bytes, which differs only for a param of 0 (the game queues $0100, sending 0 and pushing it), $FC
    // (the $01 to MUSIC_LEVEL) or one with bit 7 (the $01 to FADE_IN_PARAMETERS): no release has one,
    // and one is logged.
    Flow PlaySound(Context& c)
    {
        const uint8_t id = c.state.param;
        c.sounds.push_back(id);
        if (id == 0 || id == SoundQueue::LEVEL || ((id & SoundQueue::PARAM_BIT) && id < SoundQueue::POP && id != SoundQueue::WAIT))
        {
            char hex[8];
            std::snprintf(hex, sizeof(hex), "$%02X", id);
            c.Log(std::string("PlaySound ") + hex + ": the game's word is $01" + (hex + 1) + ", its $01 not kept (first: " +
                      c.Name() + ")",
                  std::string("sound ") + hex);
        }
        return Next(c, 2);
    }

    // The steering of FollowPlayerStep, FleePlayer and MoveToTargetPosition (_steerToTarget,
    // SB:1006-1302): d2 the way it wants to go along x (SE or NW), d3 along y (NE or SW), NONE for
    // neither. It steps forward if that is a way it wants, turns to the other axis' way if not, or
    // turns round if it faces away; a blocked step tries a jump onto a ledge or a low sprite, then
    // the other ways, up to four steps a tick (TryStepForward). With no way along the axis to turn to,
    // it is there: the script moves on 2 bytes, next tick (_loadNext2).
    constexpr uint8_t NONE = 0xFF;
    constexpr uint8_t FLIP = 0x80;
    constexpr uint8_t MASK = SpriteBody::FACING_MASK;

    struct Steer
    {
        Context& c;
        uint8_t d2;
        uint8_t d3;
        uint8_t d4; // Its facing as it starts

        void Face(uint8_t facing) { c.Body().facing = static_cast<uint8_t>(facing & MASK); }
        void Round() { c.Body().facing ^= FLIP; }
        // TryStepForward (SB:1299-1302): whether it was blocked
        bool Blocked(SpriteStep* step = nullptr)
        {
            const SpriteStep result = Step(c, false);
            if (step)
            {
                *step = result;
            }
            return result.blocked;
        }
        // The jump test after a blocked step (_xmLedgeChk, _xmJumpChk: SB:1031-1055, and their copies
        // :1080-1106, :1170-1194, :1219-1245): stopped by a sprite whose top is at most $10 above its
        // z, or by a wall one level above its z's (the cell's level and the $40 barrier & $4F), it
        // jumps (JumpRate bit 7: ProcessSpriteJump starts it next frame), unless falling; already
        // jumping, it does nothing more. Whether it took the jump (else the other ways).
        bool Jumped(const SpriteStep& step)
        {
            SpriteBody& body = c.Body();
            if (step.by_sprite)
            {
                const uint16_t top = c.bodies[static_cast<std::size_t>(step.blocker)].box.z_end;
                if (static_cast<uint16_t>(top - body.box.z) > 0x0010)
                {
                    return false;
                }
            }
            else
            {
                constexpr uint8_t LEDGE_MASK = 0x4F;
                if ((step.wall & LEDGE_MASK) != (body.box.z >> 4) + 1)
                {
                    return false;
                }
            }
            if (body.action & SpriteBody::ACT_FALL)
            {
                return false;
            }
            if (!(body.action & SpriteBody::ACT_JUMP))
            {
                constexpr uint8_t JUMP_RATE_START = 0x80;
                body.jump_rate |= JUMP_RATE_START;
            }
            return true;
        }
        // Forward is a way it wants along x (_fwdXMatch, SB:1028-1073): then sideways along y (d3's
        // bit 7: SW, or NE), the other way along y, and back along x
        void ForwardX()
        {
            SpriteStep step;
            if (!Blocked(&step) || Jumped(step))
            {
                return;
            }
            d3 &= 0x80;
            Face(d3);
            if (!Blocked())
            {
                return;
            }
            d3 = static_cast<uint8_t>((d3 ^ FLIP) & MASK);
            Face(d3);
            if (!Blocked())
            {
                return;
            }
            d2 = static_cast<uint8_t>((d2 ^ FLIP) & MASK);
            Face(d2);
            Blocked();
        }
        // Along y the same (_fwdYMatch, SB:1167-1212), sideways along x (d2 | $40: SE, or NW)
        void ForwardY()
        {
            SpriteStep step;
            if (!Blocked(&step) || Jumped(step))
            {
                return;
            }
            d2 = static_cast<uint8_t>((d2 | 0x40) & MASK);
            Face(d2);
            if (!Blocked())
            {
                return;
            }
            d2 ^= FLIP;
            Face(d2);
            if (!Blocked())
            {
                return;
            }
            d3 = static_cast<uint8_t>((d3 ^ FLIP) & MASK);
            Face(d3);
            Blocked();
        }
        // Facing along x but not a way it wants: turn to y's (_turnToY, SB:1075-1123), and if that's
        // blocked back to its facing, then y's round, then its facing round
        void TurnTo(uint8_t& want)
        {
            if (want == NONE)
            {
                LoadNextCmd(c, 2); // _loadNext2 (SB:948-950)
                return;
            }
            Face(want);
            SpriteStep step;
            if (!Blocked(&step) || Jumped(step))
            {
                return;
            }
            Face(d4);
            if (!Blocked())
            {
                return;
            }
            want &= MASK;
            Face(want);
            Round();
            if (!Blocked())
            {
                return;
            }
            d4 &= MASK;
            Face(d4);
            Round();
            Blocked();
        }
        // Facing away from x's way (_xOpposed, SB:1125-1151): along y (d3's bit 7; with no way along
        // y, one the frame count picks: (g_VBlankCounterLow ror 2) & $C0), then its facing, its
        // facing round, and y's round
        void OpposedX()
        {
            if (d3 == NONE)
            {
                d3 = static_cast<uint8_t>(Ror2(c.vblank) & MASK);
            }
            d3 &= 0x80;
            Face(d3);
            if (!Blocked())
            {
                return;
            }
            d4 &= MASK;
            Face(d4);
            if (!Blocked())
            {
                return;
            }
            Face(d4);
            Round();
            if (!Blocked())
            {
                return;
            }
            Face(d3);
            Round();
            Blocked();
        }
        // Facing away from y's way (_yOpposed, SB:1264-1293): along x (d2 | $40), the same
        void OpposedY()
        {
            if (d2 == NONE)
            {
                d2 = static_cast<uint8_t>(Ror2(c.vblank) & MASK);
            }
            d2 = static_cast<uint8_t>((d2 | 0x40) & MASK);
            Face(d2);
            if (!Blocked())
            {
                return;
            }
            d4 &= MASK;
            Face(d4);
            if (!Blocked())
            {
                return;
            }
            Face(d4);
            Round();
            if (!Blocked())
            {
                return;
            }
            d2 &= MASK;
            Face(d2);
            Round();
            Blocked();
        }
        static uint8_t Ror2(uint8_t v) { return static_cast<uint8_t>((v >> 2) | (v << 6)); }

        // _steerToTarget's dispatch on its facing (SB:1006-1026, :1153-1165)
        void Run()
        {
            switch (d4)
            {
            case SpriteBody::FACING_NE:
                return d3 == SpriteBody::FACING_NE ? ForwardY() : d3 == SpriteBody::FACING_SW ? OpposedY() : TurnTo(d2);
            case SpriteBody::FACING_SW:
                return d3 == SpriteBody::FACING_SW ? ForwardY() : d3 == SpriteBody::FACING_NE ? OpposedY() : TurnTo(d2);
            case SpriteBody::FACING_SE:
                return d2 == SpriteBody::FACING_SE ? ForwardX() : d2 == SpriteBody::FACING_NW ? OpposedX() : TurnTo(d3);
            default:
                return d2 == SpriteBody::FACING_NW ? ForwardX() : d2 == SpriteBody::FACING_SE ? OpposedX() : TurnTo(d3);
            }
        }
    };

    void SteerToTarget(Context& c, uint8_t d2, uint8_t d3)
    {
        Steer steer{c, d2, d3, static_cast<uint8_t>(c.Body().facing & MASK)};
        steer.Run();
    }

    // The way along an axis towards a delta's sign (position less target): the way it lessens, or
    // NONE at 0. Positive x is south-east, positive y south-west.
    uint8_t TowardsX(uint16_t delta)
    {
        return delta == 0 ? NONE : (delta & 0x8000) ? SpriteBody::FACING_SE : SpriteBody::FACING_NW;
    }
    uint8_t TowardsY(uint16_t delta)
    {
        return delta == 0 ? NONE : (delta & 0x8000) ? SpriteBody::FACING_SW : SpriteBody::FACING_NE;
    }
    uint8_t Away(uint8_t way)
    {
        return way == NONE ? NONE : static_cast<uint8_t>(way ^ FLIP);
    }

    // $5B EB_SetTargetPosition (SB:866-875): the target, TargetX and TargetY, from the record's four
    // bytes (big-endian words); on at once
    Flow SetTargetPosition(Context& c)
    {
        const auto word = [&](uint32_t at)
        { return static_cast<uint16_t>(c.program.GetByte(c.state.ptr + at) << 8 | c.program.GetByte(c.state.ptr + at + 1)); };
        c.state.target_x = word(1);
        c.state.target_y = word(3);
        return Next(c, 5);
    }

    // $5C EB_MoveToTargetPosition (SB:879-930): steers to the target a step a tick until its centre
    // is there, both compared & $FFFC; then on at once. (A sprite on it that isn't hostile passes the
    // player: Step.)
    Flow MoveToTargetPosition(Context& c)
    {
        constexpr uint16_t GRAIN = 0xFFFC;
        const SpriteBody& body = c.Body();
        const auto x = static_cast<uint16_t>(body.centre_x & GRAIN);
        const auto y = static_cast<uint16_t>(body.centre_y & GRAIN);
        const auto to_x = static_cast<uint16_t>(c.state.target_x & GRAIN);
        const auto to_y = static_cast<uint16_t>(c.state.target_y & GRAIN);
        if (x == to_x && y == to_y)
        {
            return Next(c, 1);
        }
        SteerToTarget(c, TowardsX(static_cast<uint16_t>(x - to_x)), TowardsY(static_cast<uint16_t>(y - to_y)));
        return STAY;
    }

    // FollowPlayerStep (SB:958-1004): steers towards the player; within $0F of them both ways (the
    // distances' low bytes compared, a quirk) away instead, standing off
    void FollowPlayerStep(Context& c)
    {
        const SpriteBody& body = c.Body();
        const SpriteBody& player = c.bodies[0];
        const auto dx = static_cast<uint16_t>(body.centre_x - player.centre_x);
        const auto dy = static_cast<uint16_t>(body.centre_y - player.centre_y);
        uint8_t d2 = TowardsX(dx);
        uint8_t d3 = TowardsY(dy);
        const auto low = [](uint16_t delta) { return static_cast<uint8_t>((delta & 0x8000) ? -delta : delta); };
        constexpr uint8_t NEAR = 0x0F;
        if (low(dx) <= NEAR && low(dy) <= NEAR) // _fpNearChk (SB:993-1004)
        {
            d2 = Away(d2);
            d3 = Away(d3);
        }
        SteerToTarget(c, d2, d3);
    }

    // $26 EB_FollowPlayerWithJump (SB:941-951): param ticks (0: 255) following the player, jumping
    // onto ledges and low sprites in the way; then on at once
    Flow FollowPlayerWithJump(Context& c)
    {
        if (CountDown(c) == 0)
        {
            return Next(c, 2);
        }
        FollowPlayerStep(c);
        return STAY;
    }

    // $2C EB_FollowPlayerNoJump (SB:933-938): the same, its jump cancelled (JumpRate bit 7): it stands
    // where it would jump
    Flow FollowPlayerNoJump(Context& c)
    {
        if (CountDown(c) == 0)
        {
            return Next(c, 2);
        }
        FollowPlayerStep(c);
        constexpr uint8_t JUMP_RATE_START = 0x80;
        c.Body().jump_rate &= static_cast<uint8_t>(~JUMP_RATE_START);
        return STAY;
    }

    // $33 EB_FleePlayer (SB:827-862): param ticks steering away from the player (no stand-off); then on
    // at once
    Flow FleePlayer(Context& c)
    {
        if (CountDown(c) == 0)
        {
            return Next(c, 2);
        }
        const SpriteBody& body = c.Body();
        const SpriteBody& player = c.bodies[0];
        SteerToTarget(c, Away(TowardsX(static_cast<uint16_t>(body.centre_x - player.centre_x))),
                      Away(TowardsY(static_cast<uint16_t>(body.centre_y - player.centre_y))));
        return STAY;
    }

    // (CB10) The projectiles' commands (SB:2102-2232). A step stopped by a sprite of its own
    // SpriteType (d7 $FF, a0's) goes on; one stopped otherwise despawns it (EB_DespawnEntity:
    // HideSprite, the tick over).
    bool SameTypeBlocker(Context& c, const SpriteStep& step)
    {
        return step.by_sprite && step.blocker >= 0 &&
               c.bodies.at(static_cast<std::size_t>(step.blocker)).sprite_type == c.Body().sprite_type;
    }

    // RotateFacingCW / RotateFacingCCW (SB:2161-2176): RotationAndSize's facing bits a quarter
    // turn, the pose untouched
    void RotateFacing(Context& c, bool clockwise)
    {
        SpriteBody& body = c.Body();
        const auto turned = static_cast<uint8_t>((clockwise ? body.facing + 0x40 : body.facing - 0x40) & SpriteBody::FACING_MASK);
        body.facing = static_cast<uint8_t>((body.facing & ~SpriteBody::FACING_MASK) | turned);
    }

    Flow DespawnProjectile(Context& c)
    {
        HideSprite(c.Body());
        return STAY;
    }

    // The count (BehavParam) down: the next command at once at 0 (ProcessNextCmdImmediately_2)
    Flow ProjectileCount(Context& c)
    {
        if (CountDown(c) != 0)
        {
            return STAY;
        }
        return Next(c, 2);
    }

    // $63 EB_ProjectileMove (SB:2102-2128): a step; on through its own kind, counted
    Flow ProjectileMove(Context& c)
    {
        const SpriteStep step = Step(c, false);
        if (step.blocked && !SameTypeBlocker(c, step))
        {
            return DespawnProjectile(c);
        }
        return ProjectileCount(c);
    }

    // $65 EB_ProjectileDiagRight, $66 EB_ProjectileDiagLeft (SB:2133-2205): a step, then a second
    // turned a quarter (CW for the right, CCW for the left) and turned back. A step stopped by its
    // own kind goes to the second step again, from the facing it has then (so one stopped on the
    // second step turns a further quarter: the game's); one stopped otherwise turns back the
    // other way (from the second step, to the facing it had; from the first, a quarter past it
    // for the right, as _pdrDespawn's CCW alone; for the left _pdlDespawn's CW then _pdrDespawn's
    // CCW, none) and despawns.
    template <bool RIGHT> Flow ProjectileDiag(Context& c)
    {
        const auto despawn = [&c]()
        {
            if (!RIGHT)
            {
                RotateFacing(c, true); // _pdlDespawn: bsr RotateFacingCW; bra _pdrHit
            }
            RotateFacing(c, false);    // _pdrDespawn: bsr RotateFacingCCW; bra _pmHit
            return DespawnProjectile(c);
        };
        SpriteStep step = Step(c, false);
        if (step.blocked && !SameTypeBlocker(c, step))
        {
            return despawn();
        }
        // _pdrStep2 / _pdlStep2, again for each of its own kind it meets (the game loops so; a
        // sprite boxed in by its own kind on every side would hang it, here it stops)
        constexpr int TURNS_AT_MOST = 0x1000;
        for (int turns = 0; turns < TURNS_AT_MOST; ++turns)
        {
            RotateFacing(c, RIGHT);
            step = Step(c, false);
            if (!step.blocked)
            {
                RotateFacing(c, !RIGHT);
                return ProjectileCount(c);
            }
            if (!SameTypeBlocker(c, step))
            {
                return despawn();
            }
        }
        c.Log(c.Name() + "'s diagonal step meets its own kind on every side: the game would hang there; it stays", "projectile diag");
        return STAY;
    }

    // $67 EB_ProjectileLevel (SB:2211-2232): a step, then MoveSpriteDownToFloor; despawns when it
    // lands or a step is stopped but by its own kind; never moves on to the next command
    Flow ProjectileLevel(Context& c)
    {
        const SpriteStep step = Step(c, false);
        if (step.blocked)
        {
            return SameTypeBlocker(c, step) ? STAY : DespawnProjectile(c);
        }
        if (MoveSpriteDownToFloor(c.bodies, c.self, c.heightmap, c.hit, c.ZPassType()))
        {
            return DespawnProjectile(c);
        }
        return STAY;
    }
}

namespace behaviour
{
    const std::vector<Binding>& MoreBindings()
    {
        static const std::vector<Binding> bindings = {
            {"MakeVisible", 1, &SetVisible<true>},
            {"MakeInvisible", 1, &SetVisible<false>},
            {"FollowPlayerWithJump", 2, &FollowPlayerWithJump},
            {"FollowPlayerNoJump", 2, &FollowPlayerNoJump},
            {"FleePlayer", 2, &FleePlayer},
            {"DespawnEntity", 1, &DespawnEntity},
            {"Hide", 1, &Hide},
            {"ShowWhenCollisionClear", 1, &ShowWhenCollisionClear},
            {"WaitSpriteNotHostile", 2, &WaitSpriteNotHostile},
            {"SetEntitySpeed", 3, &SetEntitySpeed},
            {"MakeHostile", 1, &MakeHostile},
            {"MakeNonHostile", 1, &MakeNonHostile},
            {"DisableWalkBackwards", 1, &SetWalkBackwards<false>},
            {"EnableWalkBackwards", 1, &SetWalkBackwards<true>},
            {"SetTargetPosition", 5, &SetTargetPosition},
            {"MoveToTargetPosition", 1, &MoveToTargetPosition},
            {"RepeatBegin", 2, &RepeatBegin},
            {"RepeatEnd", 1, &RepeatEnd},
            {"DecayFlash", 2, &DecayFlash},
            {"FlashSpinAppear", 2, &FlashSpin<true>},
            {"FlashSpinDisappear", 2, &FlashSpin<false>},
            {"PlaySound", 2, &PlaySound},
            {"ProjectileMove", 2, &ProjectileMove},
            {"ProjectileDiagRight", 2, &ProjectileDiag<true>},
            {"ProjectileDiagLeft", 2, &ProjectileDiag<false>},
            {"ProjectileLevel", 1, &ProjectileLevel},
        };
        return bindings;
    }
}
