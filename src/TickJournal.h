#ifndef _TICK_JOURNAL_H_
#define _TICK_JOURNAL_H_

#include "ControllerPlayback.h"
#include "GameRandom.h"
#include "SpriteCollision.h"
#include "state/GameState.h"
#include "world/World.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

// The game state's declared values of a lifetime: saved (values), the session's (transient.values),
// the room's (transient.room_values)
GameState::Values& DeclaredValues(GameState& state, world::Lifetime lifetime);
const GameState::Values& DeclaredValues(const GameState& state, world::Lifetime lifetime);

// What an entity's tick wrote outside its own sprite's script state, each value as it was before the
// write, so that the tick, or a part of it, can be undone: a tick that goes round a loop the game
// would never leave (EntityBehaviours' LOOP_VISITS), or a Lua call that failed (world::World::Mark
// and RollBack, EngineWorld). One journal, newest first, so that two writers of the same value
// (a SetFlag command and a script's set_flag) undo in the right order. A value written again since
// the latest mark (Here) or rollback isn't journaled again: undoing to any mark restores what its
// first entry kept, so a loop of writes (a script's game.gold = i, a million times) keeps one entry
// per value it wrote, not one per write.
class TickJournal
{
public:
    // Where the journal stands, and what isn't kept entry by entry: the frame's sound queue's
    // length, and the random numbers' state
    struct Mark
    {
        std::size_t entries = 0;
        std::size_t sounds = 0;
        GameRandom random;
    };
    Mark Here(const std::vector<uint8_t>& sounds, const GameRandom& random)
    {
        journaled.clear();
        return Mark{entries.size(), sounds.size(), random};
    }
    // What was kept so far is undone after what comes now, whatever it is: a write from here on is
    // journaled anew, even to what has an entry (a swap, which moves written values elsewhere)
    void Fence() { journaled.clear(); }
    // A body as it is, before a write to it (any of its fields: HideSprite writes several)
    void Body(const SpriteList& bodies, std::size_t index);
    // A flag of flags as it is, before a write
    void Flag(FlagSet& flags, uint16_t id);
    // A declared value of state as it is (or its absence: its initial value), before a write
    void Value(GameState& state, world::Lifetime lifetime, std::string_view key);
    // The story's numbers, flags, inventory and equipment as they are, before a Lua write of them
    // (game.gold = ..., give_item: GameRules may touch several)
    void Story(GameState& state);
    // The combat RAM of state as it is (GameState::Transient::Combat), before a write of any of it
    void Combat(GameState& state);
    // Friday's animation of state as it is (GameState::Transient::Friday), before a write of any of
    // it (her state started: friday::Start)
    void Friday(GameState& state);
    // A byte or a bool outside the bodies (an entity's spawn interact flags, its rotation pose)
    void Byte(uint8_t& target);
    void Bool(bool& target);
    // The controller playback as it is (its word, offset and owner), before a command starts,
    // locks or stops it (PlaybackInput, ResetPlayback, LockPlayerInput)
    void Playback(ControllerPlayback& playback);
    // A word outside the bodies (the player's own Player_Action, Player::State::action)
    void U16(uint16_t& target);
    // What can't be kept as a value (the player's facing and animation, RotatePlayer's): undo puts
    // it back as it is now, once per key since the latest mark
    void Undo(const void* key, std::function<void()> undo);
    // Every entry since mark undone, newest first, then the sound queue cut back and the random
    // numbers restored; the entries go
    void RollBack(const Mark& mark, SpriteList& bodies, std::vector<uint8_t>& sounds, GameRandom& random);
    void Clear()
    {
        entries.clear();
        journaled.clear();
    }
    std::size_t Size() const { return entries.size(); }

private:
    struct Entry
    {
        enum class Kind : uint8_t { BODY, FLAG, VALUE, STORY, BYTE, BOOL, COMBAT, PLAYBACK, U16, UNDO, FRIDAY } kind = Kind::BODY;
        std::size_t index = 0; // BODY: the bodies' index
        SpriteBody body;       // BODY
        FlagSet* flags = nullptr;
        uint16_t flag = 0;     // FLAG
        bool was_set = false;
        GameState* state = nullptr;
        world::Lifetime lifetime = world::Lifetime::SAVED; // VALUE
        std::string key;
        std::optional<int64_t> value;
        std::optional<GameState> story; // STORY: the state as it was, its values maps left empty
        uint8_t* byte = nullptr;          // BYTE
        bool* flag_bool = nullptr;        // BOOL
        GameState::Transient::Combat combat; // COMBAT (with state)
        GameState::Transient::Friday friday; // FRIDAY (with state)
        ControllerPlayback* playback = nullptr; // PLAYBACK
        ControllerPlayback::Saved playback_was;
        uint16_t* word = nullptr;              // U16
        uint16_t word_was = 0;
        std::function<void()> undo;            // UNDO
    };
    std::vector<Entry> entries;
    // What has an entry since the latest mark or rollback: the kind, the object (the bodies, the
    // flag set, the state, the byte), and the index, flag or lifetime and key
    using Target = std::tuple<Entry::Kind, const void*, std::size_t, std::string>;
    std::set<Target> journaled;
    // Whether target has an entry since the latest mark (and, if not, it now will)
    bool Journaled(Entry::Kind kind, const void* object, std::size_t index, std::string_view key = {});
};

#endif // _TICK_JOURNAL_H_
