#include "BehaviourContext.h"

#include <string>

// The behaviour commands that read and change the game's state: the story flags (SetFlag,
// ClearFlag, WaitForFlagSet, WaitForFlagClear), the switches (ActivateSwitch, ResetSwitch) and the
// room's tile swaps (TriggerTileSwap). They follow the game's handlers (spritebehaviours.asm, "SB"
// below, byte for byte; each moves the script on by its record's size as the asm does), the same in
// every release (US, EUR, DE, FR, JP and the beta). The flags are the session's state's
// (EntityBehaviours::SetFlags), the tile swaps the room's (EntityBehaviours::SetTileSwapper); a
// flag past the state's is refused as the archive loads (AssetSource), never wrapped.

namespace
{
    using namespace behaviour;

    // LoadFlagCmdArgs (SB:1764-1770): the flag's byte is BehavParam (0-255), its bit the record's
    // third byte, which bset, bclr and btst on memory take mod 8
    uint16_t FlagOf(Context& c)
    {
        return static_cast<uint16_t>(c.state.param * 8 + (c.program.GetByte(c.state.ptr + 2) & 7));
    }

    // $41 EB_SetFlag (SB:1753-1760) and $43 EB_ClearFlag (SB:1773-1776): bset or bclr, then
    // _flagNext, on by the 3-byte record and the next command this tick
    template <bool SET> Flow WriteFlag(Context& c)
    {
        c.WriteFlag(FlagOf(c), SET);
        return Next(c, 3);
    }

    // $42 EB_WaitForFlagSet (SB:1779-1783) and $46 EB_WaitForFlagClear (SB:1786-1790): once the flag
    // is so, _flagNext (on, and the next command this tick); until then rts on the same record
    template <bool SET> Flow WaitForFlag(Context& c)
    {
        if (c.IsFlagSet(FlagOf(c)) != SET)
        {
            return Flow::END_TICK;
        }
        return Next(c, 3);
    }

    // $49 EB_ActivateSwitch (SB:1836-1841) and $4A EB_ResetSwitch (SB:1844-1847): EB_TurnSW or
    // EB_TurnNE (SB:496-506: the facing, LoadNextCmd by the 1-byte record, the pose reset unless it
    // keeps to one orientation), then RefreshSpriteFacing whatever it is, ActivateSwitch's sound
    // (trap #0, dc.w SND_Switch: BehaviourData::switch_sound, from the game's code), and
    // ProcessNextCmd: the next command this tick
    template <uint8_t FACING, bool SOUND> Flow Switch(Context& c)
    {
        c.Body().facing = FACING;
        LoadNextCmd(c, 1);
        RefreshFacingIfRotatable(c);
        RefreshSpriteFacing(c);
        if (SOUND)
        {
            c.sounds.push_back(c.GetData().behaviours->switch_sound);
        }
        return c.state.stopped == BehaviourState::Stop::END ? Flow::END_TICK : Flow::NEXT_COMMAND;
    }

    // $57 EB_TriggerTileSwap (SB:2035-2042): lsl.b #3 of BehavParam to DoTileSwap (spriterender.asm),
    // whose LoadTileSwap (mapflagchanges.asm:130-151) takes 8 off and looks for the room's swap with
    // that byte $E: param N is the swap whose trigger is (N - 1) & 31 (0 and 32 both name 31). The
    // heightmap and the layers change at once (the screen shows them at the frame's end); then on by
    // the 2-byte record (ProcessNextCmdImmediately_2), the next command this tick. A room with no
    // such swap hangs the game (LoadTileSwap beeps for ever): here the script waits on the record.
    Flow TriggerTileSwap(Context& c)
    {
        const auto trigger = static_cast<uint8_t>((static_cast<uint8_t>(c.state.param << 3) - 8) >> 3 & 0x1F);
        if (!c.TriggerTileSwap(trigger))
        {
            c.Log("TriggerTileSwap " + std::to_string(c.state.param) + " names tile swap " + std::to_string(trigger) +
                      ", which the room hasn't: the game hangs there; the script waits on it (first: " + c.Name() + ")",
                  "tile swap " + c.Name() + " " + std::to_string(trigger));
            return Flow::END_TICK;
        }
        return Next(c, 2);
    }

    constexpr uint8_t NE = SpriteBody::FACING_NE;
    constexpr uint8_t SW = SpriteBody::FACING_SW;
}

namespace behaviour
{
    const std::vector<Binding>& StateBindings()
    {
        static const std::vector<Binding> bindings = {
            {"SetFlag", 3, &WriteFlag<true>},
            {"ClearFlag", 3, &WriteFlag<false>},
            {"WaitForFlagSet", 3, &WaitForFlag<true>},
            {"WaitForFlagClear", 3, &WaitForFlag<false>},
            {"ActivateSwitch", 1, &Switch<SW, true>},
            {"ResetSwitch", 1, &Switch<NE, false>},
            {"TriggerTileSwap", 2, &TriggerTileSwap},
        };
        return bindings;
    }
}
