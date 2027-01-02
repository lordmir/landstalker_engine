#ifndef _CONTROLLER_PLAYBACK_H_
#define _CONTROLLER_PLAYBACK_H_

#include "InputPlaybackRules.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// The controller playback (g_ControllerPlayback, g_InputPlaybackAddr): scripted pad input from the
// release's table (InputPlaybackRules) that replaces the whole pad while it runs. Its state is the
// game's word, W (the buttons high, the timer low: 0 is off, anything else runs, a pause step with
// no buttons and the lock $00FE included), and where the next step is read from, the game's
// g_InputPlaybackAddr as an offset into the table packed as the ROM holds it (each step two bytes,
// each sequence ended by $80: Offset). Each change records who made it (Owner: who last started,
// locked, wrote or stopped it, kept as a sequence ends on its own; none after Reset), for the log,
// the debug line and Lua's game.playback_owner. Free of SDL: the player (Player) reads it once a frame, the doors, the behaviours and
// the rest start, lock and stop it.
class ControllerPlayback
{
public:
    // W while locked: no buttons, held (EB_LockPlayerInput's sequence, the cutscenes' move.w #$FE,
    // the new game's; the doors, FLOOR_DOOR and conditions 113 test the whole word for it)
    static constexpr uint16_t LOCK_WORD = InputPlaybackRules::HOLD_TIMER;

    // Who started, locked, wrote or stopped the playback
    struct Owner
    {
        enum class Kind : uint8_t
        {
            NONE,
            DOOR,      // A door's walk (ProcessFloorType)
            ICE,       // An ice floor's slide
            BEHAVIOUR, // A behaviour script's command (slot, behaviour, room_serial)
            CSA,       // A cutscene action
            RECOIL,    // A hit's recoil (ProcessPlayerDamage)
            DEATH,     // PlayerDeath
            STUN,      // An enemy's quake (Gola, the Stone Warrior)
            ROOM,      // A room's load (its room actions, DoCustomRoomActions)
            LUA,       // A mod's Lua
            SCENARIO,  // A test's set-up
            DEBUG,     // The debug keys
            GUARD,     // The softlock guard (PlaybackGuard, the engine's): a lock no script will release
        };
        Kind kind = Kind::NONE;
        int slot = -1;              // BEHAVIOUR: the entity's index among the room's (0 the first)
        int behaviour = -1;         // BEHAVIOUR: its script's index
        uint32_t room_serial = 0;   // BEHAVIOUR: the room it ran in (RoomSession's serial)

        bool operator==(const Owner&) const = default;
    };

    // The whole state, for the journal (Snapshot, Restore)
    struct Saved
    {
        uint16_t word = 0;
        uint32_t offset = 0;
        Owner owner;
        std::optional<std::size_t> started; // The sequence last started, while it runs
        std::optional<std::size_t> ended;   // It, ended on its own but not logged yet
        bool operator==(const Saved&) const = default;
    };

    // A line about a start, a lock, a write or a stop, once per change (see SetLog)
    using Log = std::function<void(const std::string&)>;

    // No table: every Start is refused
    ControllerPlayback() = default;
    explicit ControllerPlayback(std::shared_ptr<const InputPlaybackRules> rules);

    // The table's sequences
    std::size_t Count() const;
    const InputPlaybackRules* GetRules() const { return rules.get(); }

    // PlaybackInput (playbackinput.asm:7-22): sequence k's first step loaded into W, whatever runs
    // (a lock included), the offset just past it. k must be one of the table's: else nothing changes
    // and it returns false (logged). (The behaviour command's ext.w, a k of $80 or more playing
    // sequence 0, is its caller's.)
    bool Start(std::size_t k, const Owner& owner);
    // W = $00FE, the offset kept (a cutscene's move.w #$FE,(g_ControllerPlayback))
    void Lock(const Owner& owner);
    // W written whole, the offset kept (a room action's or a cutscene's write of the word). (Before
    // any start the offset is 0: a counted word then goes on to sequence 0's first step, where the
    // game's g_InputPlaybackAddr, 0 as the RAM is cleared, would read ROM address 0. The engine starts
    // at the intro's end, which the game reaches with the offset its cutscenes left; only Lua writes
    // such a word.)
    void SetWord(uint16_t word, const Owner& owner);
    // W = 0, the offset kept (ResetPlayback's clr.w, a cutscene's), by its owner from then
    void Stop(const Owner& by);
    void Stop() { Stop(Owner{}); }
    // As a new game or a loaded game starts: W cleared, the offset kept (InitLoadGameState's two
    // clr.b, mapload.asm:113-114), no owner, nothing logged
    void Reset();

    // ProcessControlScript (gameloop.asm:69-106), once a game frame: the buttons played this frame,
    // or nothing for a frame that reads the real pad (W 0, or the sequence's end reached on this
    // very frame: its last step plays its timer - 1 frames). A step's timer counts down a byte at a
    // time ($FE holds; 0 counts 0, $FF, $FE and then holds), and the step after it is read from the
    // offset as its timer runs out, on that same frame.
    std::optional<uint8_t> Read();

    uint16_t Word() const { return word; }
    uint8_t Buttons() const { return static_cast<uint8_t>(word >> 8); }
    uint8_t Timer() const { return static_cast<uint8_t>(word); }
    bool Active() const { return word != 0; }
    bool Locked() const { return word == LOCK_WORD; }
    // g_InputPlaybackAddr less the table's start, in the table packed as the ROM holds it: just past
    // the step W was last loaded from (at the $80 that ends its sequence after the last); 0 before
    // any start
    uint32_t Offset() const { return offset; }
    const Owner& GetOwner() const { return owner; }
    // Where the offset is: the sequence, and the step W was loaded from (0-based; with a W that no
    // step loaded, as a lock written over a finished sequence leaves it, still the last loaded)
    std::optional<std::size_t> Sequence() const;
    std::size_t Step() const;

    Saved Snapshot() const;
    void Restore(const Saved& saved);

    // Where Start, Lock, SetWord and Stop say what they did, and a sequence that ends says so: once
    // per change (a door that starts the same sequence each frame says so once). A sequence's end is
    // said at the next change or frame, and not at all if its owner starts it again first, nor is that
    // start (an ice floor's slide, every 9 frames)
    void SetLog(Log to) { log = std::move(to); }

    // A line for the debug keys: "off", "locked (B138 e0)", or "seq 47 step 3/9 UL t=12 W=$050C
    // off=$175 (B663 e2)"; a hold reached "... hold ..."
    std::string Describe() const;
    // An owner as the log names it ("door", "B663 e2", ...)
    static std::string Name(const Owner& owner);
    // The buttons as letters (U, D, L, R, A, B, C, S: "-" for none)
    static std::string ButtonLetters(uint8_t buttons);

private:
    // Where sequence k starts, packed (each step two bytes, each sequence ended by $80)
    uint32_t PackedStart(std::size_t k) const;
    // The sequence whose bytes hold offset (its steps' and its $80), if any
    std::optional<std::size_t> SequenceAt(uint32_t at) const;
    std::string SequenceName(std::size_t k) const;
    void Say(const std::string& line) const;
    // Log the end Read left unsaid, if any
    void SayEnded();

    std::shared_ptr<const InputPlaybackRules> rules;
    std::vector<uint32_t> starts; // PackedStart(k), and the packed table's end
    uint16_t word = 0;
    uint32_t offset = 0;
    Owner owner;
    std::optional<std::size_t> started;
    std::optional<std::size_t> ended; // See Saved
    Log log;
};

#endif // _CONTROLLER_PLAYBACK_H_
