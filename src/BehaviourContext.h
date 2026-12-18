#ifndef _BEHAVIOUR_CONTEXT_H_
#define _BEHAVIOUR_CONTEXT_H_

#include "EntityBehaviours.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// What a behaviour command's handler runs on (EntityBehaviours.cpp's handlers, and those of
// BehaviourCommands.cpp): the entity's script and body, the room's other bodies, and the frame's
// state the commands read and write, as the game's handlers have them in a5 and RAM
struct EntityBehaviours::Context
{
    const BehaviourProgram& program;
    BehaviourState& state;
    const Entity::Spawn& spawn; // Its body as it spawned
    SpriteList& bodies;
    int self; // bodies' index
    const HeightmapCells& heightmap;
    const CollisionRules& rules;
    GameRandom& random;
    PendingHit& hit;
    int move_timed;     // MoveTimed's command byte
    int move_to_target; // MoveToTargetPosition's, or -1
    Entity& entity;     // Its type, and its spawn as MakeHostile changes it (InitInteractFlags)
    uint8_t vblank;     // g_VBlankCounterLow: the frame count's low byte
    // The sound commands the scripts queue this frame (trap #0), in order
    std::vector<uint8_t>& sounds;
    EntityBehaviours& owner;

    SpriteBody& Body() { return bodies[static_cast<std::size_t>(self)]; }
    // Another body's Speed (SetEntitySpeed), kept for the tick's undo (see LOOP_VISITS)
    void SetSpeed(SpriteBody& other, uint8_t speed)
    {
        owner.speeds_written.emplace_back(static_cast<std::size_t>(&other - bodies.data()), other.speed);
        other.speed = speed;
    }
    const Data& GetData() const { return owner.data; }
    // A message once (or once for each key)
    void Log(const std::string& message, const std::string& key = {}) { owner.Log(message, key); }
    std::string Name() const { return owner.Name(static_cast<std::size_t>(self - 1)); }
};

// The helpers the handlers share (EntityBehaviours.cpp)
namespace behaviour
{
    using Context = EntityBehaviours::Context;
    using Flow = EntityBehaviours::Flow;

    // LoadNextCmd (SB:31-37): on by advance bytes (signed), then the command and the byte after it
    // (BehaviourState::Stop::END out of the program)
    void LoadNextCmd(Context& c, int32_t advance);
    // ProcessNextCmdImmediately_1/_2 (SB:17-27): on, and the next command this tick
    Flow Next(Context& c, int32_t advance);
    // subq.b #1,BehavParam(a5): the count left
    uint8_t CountDown(Context& c);
    // A step the way it faces: MoveSpriteForward, or MoveSpriteForwardNoClip (SB:100-121)
    SpriteStep Step(Context& c, bool no_clip);

    // A command the engine runs, by liblandstalker's name, with its record's size as the handler
    // takes it
    struct Binding
    {
        std::string_view name;
        uint8_t size;
        EntityBehaviours::Handler run;
    };
    // BehaviourCommands.cpp's
    const std::vector<Binding>& MoreBindings();
}

#endif // _BEHAVIOUR_CONTEXT_H_
