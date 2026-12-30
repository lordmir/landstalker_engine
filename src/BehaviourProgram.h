#ifndef _BEHAVIOUR_PROGRAM_H_
#define _BEHAVIOUR_PROGRAM_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "conditions/ConditionData.h"

// The behaviour scripts as the game keeps them (SpriteBehaviourOffsets and SpriteBehaviourTable,
// loadspritebehaviour.asm): every script's bytes back to back in id order, so that a script whose
// last command moves on runs on into the next script's bytes, and an empty script is the next one.
// A position in it is a byte offset, as an entity's BehaviourLUTPtr is; LoadSpriteBehaviour starts a
// script at the sum of the lengths before it. A record is a command byte then its parameters' bytes;
// BehavParam is the byte after the command byte, whatever the command. What each command byte is
// (its name, its record's size and whether it is a goto) comes from the archive's reader (liblandstalker's
// Behaviours, through GetBehaviourCommands, src/assets/BehaviourScripts.h), not from the engine.
class BehaviourProgram
{
public:
    // What a command byte is
    struct Command
    {
        std::string name;  // liblandstalker's, as the archive's YAML names it: "MoveRelative"
        uint8_t size = 1;  // Its record's bytes: the command byte and its parameters'
        // Where in its record its goto target is (a signed byte, an offset from the command's own
        // byte, as EB_GoToInstruction adds it), or 0 if it has none
        uint8_t target = 0;
    };
    // By command byte: nullopt for one no script may hold
    using Commands = std::array<std::optional<Command>, 256>;

    // lengths: each script's bytes, in id order; bytes: the scripts back to back; display_names:
    // each script's name for messages (its YAML's Name), or none. Throws std::runtime_error, naming
    // the script and byte, if there are no scripts, the lengths don't add up to the bytes, a script
    // doesn't divide into whole records of commands, or a goto doesn't land on the start of a record
    // of its own script.
    BehaviourProgram(std::vector<std::size_t> lengths, std::vector<uint8_t> bytes, const Commands& commands,
                     std::vector<std::string> display_names = {});

    std::size_t GetScriptCount() const { return starts.size(); }
    // Where script id starts (LoadSpriteBehaviour's BehaviourLUTPtr), and its bytes. Throw
    // std::out_of_range for an id the program doesn't have.
    uint32_t GetScriptStart(std::size_t id) const;
    std::size_t GetScriptSize(std::size_t id) const;
    // "Behaviour005", as the archive names script 5's file
    static std::string GetScriptName(std::size_t id);
    // Its YAML's Name (the disassembly's label for it, or GetScriptName)
    const std::string& GetDisplayName(std::size_t id) const;

    // Every script's bytes, back to back
    const std::vector<uint8_t>& GetBytes() const { return bytes; }
    std::size_t GetSize() const { return bytes.size(); }
    // The byte at offset, or 0 past the end (where the game reads whatever follows its table: no
    // release runs there)
    uint8_t GetByte(uint32_t offset) const { return offset < bytes.size() ? bytes[offset] : 0; }
    // What command byte id is, or nullptr if no script may hold it
    const Command* GetCommand(uint8_t id) const { return commands[id] ? &*commands[id] : nullptr; }
    // Whether a record starts at offset, and how many records the program holds
    bool IsRecordStart(uint32_t offset) const { return offset < record_start.size() && record_start[offset]; }
    std::size_t GetRecordCount() const { return record_count; }

    // Where a byte is, for messages: the script holding it, the offset in that script, and the
    // 1-based number of the command starting there (0 if no record starts there). nullopt past the end.
    struct Location
    {
        std::size_t script = 0;
        uint32_t offset = 0;
        int command = 0;
    };
    std::optional<Location> Locate(uint32_t offset) const;
    // e.g. "Behaviour548 (Spiked ball loop) command 3, MoveRelative" or "Behaviour548 byte 5", for messages
    std::string Describe(uint32_t offset) const;

    // The story flags script id's records name in its flag commands (SetFlag, ClearFlag,
    // WaitForFlagSet, WaitForFlagClear: LoadFlagCmdArgs, spritebehaviours.asm:1764-1770, BehavParam
    // * 8 + the third byte mod 8), in order, repeats kept. For the debug keys' flags (StateDebug::
    // FlagsRoomReads); throws std::out_of_range for an id the program doesn't have.
    std::vector<uint16_t> GetScriptFlags(std::size_t id) const;

    // A static walk of the records from offset `from` on, as a script that never waits would run
    // them: each record's step decides (step), a goto goes to its target, any other record on to
    // the next (falling at a script's end into the next script's bytes, as the game's do). It ends
    // at the record a step said RELEASE or STOP at (RELEASES, STOPS), out of the program (STOPS, at
    // the offset left to), or at the first record it comes to again (CYCLES: at is that record,
    // where the cycle goes back to). For the controller playback's softlock guard (PlaybackGuard).
    enum class WalkStep : uint8_t { GO, RELEASE, STOP };
    enum class WalkEnd : uint8_t { RELEASES, STOPS, CYCLES };
    struct WalkResult
    {
        WalkEnd end = WalkEnd::STOPS;
        uint32_t at = 0;
    };
    WalkResult Walk(uint32_t from, const std::function<WalkStep(uint32_t at)>& step) const;

private:
    std::vector<uint8_t> bytes;
    std::vector<uint32_t> starts;  // By script
    std::vector<std::size_t> sizes; // By script
    std::vector<std::string> display_names;
    Commands commands;
    std::vector<bool> record_start;  // By byte
    std::vector<int> command_number; // By byte: the 1-based command number in its script, 0 inside a record
    std::size_t record_count = 0;
};

// What the game's code does with the scripts as it spawns a room's entities (InitialiseSprites,
// loadroomsprites.asm), from entities/spawn_rules.yaml's behaviours (liblandstalker's
// SpriteData::GetEntitySpawnRulesYaml)
struct BehaviourSpawnRules
{
    // An item whose behaviour's low byte (RoomEntity::behaviour & $FF) is 0 loads this script in
    // place of its own (BHVS_ITEM)
    uint16_t item_behaviour = 0;
    // Each entity that loads stagger_behaviour has the stagger taken off its BehavParam (the byte
    // after its first command byte); the stagger, 0 as the room loads, then becomes
    // (stagger + stagger_step) & stagger_mask. Entities count in room order, all of them.
    uint16_t stagger_behaviour = 0;
    uint8_t stagger_step = 0;
    uint8_t stagger_mask = 0;
};

// What the engine runs entities' scripts with, read together from the archive: an entity's
// behaviours work from all of it or not at all (AssetSource::GetBehaviours)
struct BehaviourData
{
    BehaviourProgram program;
    BehaviourSpawnRules spawn;
    // The entity types with enemy AI (entities/enemy_ai.yaml, liblandstalker's
    // SpriteData::GetEnemyAiTypesYaml), in the order of the game's EnemyTable: an initially hostile
    // entity whose type is at position n runs the nth pair of AI routines (RunEnemyAI) in place of
    // its script; one whose type isn't listed runs its script (UpdateEntities, DispatchEnemyAI)
    std::vector<uint8_t> enemy_ai_types;
    // The sound ActivateSwitch plays (EB_ActivateSwitch's trap #0: entities/behaviour_rules.yaml's
    // switch_sound, liblandstalker's SpriteData::GetBehaviourCodeRulesYaml), a sound command
    uint8_t switch_sound = 0;
    // The conditions WaitForCondition waits on (entities/behaviours/conditions/, ConditionData.h):
    // every id a script waits on has one
    Cond::ConditionSet conditions = {};
    // type's position in enemy_ai_types, or nullopt if it has no enemy AI
    std::optional<std::size_t> FindEnemyAi(uint16_t type) const;
    // The pair of AI routines each enemy AI type runs, by name (enemy_ai.yaml's routines: the stock
    // routines' labels, EnemyAI_<name>_A and _B, SpriteData::GetEnemyAiRoutines), one per
    // enemy_ai_types entry (last, so that the tests' aggregates may leave it out)
    std::vector<std::string> enemy_ai_routines = {};
};

#endif // _BEHAVIOUR_PROGRAM_H_
