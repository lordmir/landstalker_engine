#ifndef _ENTITY_BEHAVIOURS_H_
#define _ENTITY_BEHAVIOURS_H_

#include "BehaviourProgram.h"
#include "EntityTypes.h"
#include "GameRandom.h"
#include "RoomGraphics.h"
#include "SpriteCollision.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

// A room entity's behaviour script, as the game keeps it in the entity's sprite struct: where it is
// in the program (BehaviourProgram) and the command there, with the byte after it, which the
// commands count down in place
struct BehaviourState
{
    uint32_t ptr = 0;  // BehaviourLUTPtr: a byte offset in the program
    uint8_t cmd = 0;   // BehavCmd
    uint8_t param = 0; // BehavParam
    // Why the engine no longer runs it (the game would run on): it reached a command the engine
    // doesn't run yet (UNSUPPORTED: it stays there for good, standing), or a record that goes on out
    // of the program, before its first script or past its last (END: likewise, on that record); or
    // this frame's tick went round a loop that would hang the game (LOOP: the tick was undone; tried
    // again next tick)
    enum class Stop : uint8_t
    {
        NONE,
        UNSUPPORTED,
        LOOP,
        END,
    };
    Stop stopped = Stop::NONE;
    bool left_before = false; // END: it went before the first script (else past the last)
    // A command this frame reset its pose (RefreshSpriteFacing's AC_FRAME_DIRTY): for UpdateFrames
    bool refresh_pose = false;
    // The BehavParam:BehavCmd word (move.w BehavParam), which is 0 for a script that has stopped
    // (Pause 0, or behaviour 0's)
    uint16_t Word() const { return static_cast<uint16_t>(param << 8 | cmd); }
};

// The room's entities' behaviour scripts, as the game loads them when the room loads (InitialiseSprites,
// loadroomsprites.asm:193-203, :432-441; LoadSpriteBehaviour, loadspritebehaviour.asm:38-57) and runs
// them each frame (UpdateEntities, playerstats.asm:176-200; RunEnemyAI's dispatch, enemyaidispatch.asm:7-29;
// OnTick and ProcessNextCmd, spritebehaviourjumptable.asm:7-121; the commands, spritebehaviours.asm).
// Entities run in room order, every one of them (no 15-entity cap), each against the others' bodies
// as they are by then.
//
// The commands run are the movement and turning ones (the first step of behaviours): Pause, MoveTimed,
// the turns and set-directions (to a facing, clockwise, anticlockwise, round, at random, immediate or
// not), MoveRelative, GoToInstruction, MoveUntilCollision, Freeze and the SetSpeed commands,
// Enable/DisableRotation, MoveRandomTime, MoveNoClip and UpdateSpriteFacing. Not done yet (the
// engine's, each logged once, the entity standing where it is):
// - any other command: the entity's script stops there for good (Stop::UNSUPPORTED), though the start
//   of its tick (the pit) still runs each frame, as the game's does;
// - enemy AI: an entity that is hostile as it spawns and whose type has enemy AI (BehaviourData's
//   enemy_ai_types, the game's EnemyTable) runs its AI in the game, not its script: it stands. (A
//   hostile one whose type has none runs its script, as in the game.)
// - a chain of commands that never reaches one that ends the tick hangs the game: here a tick that
//   runs any record more than LOOP_VISITS times (EntityBehaviours.cpp) is undone, the entity standing
//   as it was (Stop::LOOP), and is tried again next frame;
// - a script that goes on out of the program (a goto before the first script, or on past the last
//   one's end) runs the bytes there in the game: it stops there (Stop::END).
// Entities that have no body for want of their sprite (RoomEntities::GetBody: parked) run nothing,
// where the game would run them. The game takes a sprite whose X cell byte is $7F as parked, and
// one whose X byte is $80 or more as the end of its sprite list (UpdateEntities, UpdateFrames and
// MoveSpritesWithPlatforms stop there, for it and every later sprite): only a walk out of the
// room's map can take an entity there (through walls, MoveNoClip). The engine's cells aren't bytes
// (rooms may be bigger than the game's): such an entity, and those after it, run on.
class EntityBehaviours
{
public:
    struct Data
    {
        std::shared_ptr<const BehaviourData> behaviours;
        // Which entities are items (EntitySpawnRules::first_item_type), and the types' names, for
        // messages
        std::shared_ptr<const EntitySpawnRules> rules;
        std::shared_ptr<const EntityTypes> types;
        // Each message once
        std::function<void(const std::string&)> log;
    };
    struct Entity
    {
        BehaviourState state;
        uint16_t type = 0;              // RoomEntity::type (Dialogue & $3FF)
        bool initially_hostile = false; // InitInteractFlags bit 7: hostile as it spawned
        bool enemy_ai = false;          // Its type has enemy AI
    };

    EntityBehaviours() = default;
    explicit EntityBehaviours(Data data);

    bool HasData() const { return data.behaviours != nullptr; }
    // Each of the room's entities loads its script, as bodies (the player's, then the entities' in room
    // order) have spawned: an item whose behaviour's low byte is 0 the spawn rules' item behaviour
    // (unless that is 0, which the game takes as none: its own then); each
    // that loads the spawn rules' stagger behaviour has the stagger, 0 as the room loads, taken off its
    // param, and the stagger steps on. Its body's behaviour_param is its word.
    void Reset(const RoomGraphics& room, SpriteList& bodies);
    void Clear();
    // UpdateEntities (gameloop.asm:37), unless frozen: each entity's tick, in room order. bodies, hit
    // and random as RoomSession has them at that point of the frame.
    void Run(SpriteList& bodies, const HeightmapCells& heightmap, GameRandom& random, PendingHit& hit);

    const std::vector<Entity>& GetEntities() const { return entities; }
    // MoveToTargetPosition's command byte, or -1 if the program hasn't it: a sprite that isn't hostile
    // and whose script is on it passes the player, whatever moves it (ApplyContactDamage)
    int GetPassesPlayerCommand() const { return move_to_target; }
    // Whether entity index's pose is to be reset this frame (see BehaviourState::refresh_pose), which
    // this clears
    bool TakePoseReset(std::size_t index);

    // For debugging: no script runs while frozen (UpdateEntities is skipped; the rest of the frame
    // runs). Not the game's.
    void SetFrozen(bool frozen) { this->frozen = frozen; }
    bool IsFrozen() const { return frozen; }
    // Entity index's script as it stands, for messages: "Behaviour548 command 2, TurnCCWImmediate,
    // param 0", and why it no longer runs
    std::string Describe(std::size_t index) const;

    // What a command did with the entity's tick (the asm's endings): rts, with or without LoadNextCmd
    // (END_TICK); or on to ProcessNextCmd, the next command this tick (NEXT_COMMAND)
    enum class Flow : uint8_t
    {
        END_TICK,
        NEXT_COMMAND,
    };
    struct Context;
    using Handler = Flow (*)(Context&);

private:
    // Each message once, or each key's first message
    void Log(const std::string& message, const std::string& key = {});
    // Whether key is new (and there's a log): to make a message only the first time
    bool FirstTime(const std::string& key);
    // OnTick (spritebehaviourjumptable.asm:7-16) for entity index
    void Tick(std::size_t index, SpriteList& bodies, const HeightmapCells& heightmap, GameRandom& random, PendingHit& hit);
    std::string Name(std::size_t index) const;

    Data data;
    // The handlers by command byte (nullptr: not run yet), and the command bytes MoveRandomTime and
    // ApplyContactDamage name, from the program's commands by name (liblandstalker's)
    std::array<Handler, 256> handlers{};
    int move_timed = -1;
    int move_to_target = -1;
    std::vector<Entity> entities;
    std::string room_name;
    bool frozen = false;
    std::set<std::string> logged;
    // The same-tick guard's count of each record's runs in the tick being run (by offset), and the
    // offsets counted
    std::vector<uint8_t> visits;
    std::vector<uint32_t> visited;
};

#endif // _ENTITY_BEHAVIOURS_H_
