#ifndef _BEHAVIOUR_CONTEXT_H_
#define _BEHAVIOUR_CONTEXT_H_

#include "EntityBehaviours.h"
#include "conditions/ConditionEval.h"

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
        owner.journal.Body(bodies, static_cast<std::size_t>(&other - bodies.data()));
        other.speed = speed;
    }
    // What the tick's writes outside its sprite are kept in, for its undo (see LOOP_VISITS), and
    // what Lua runs on (EntityBehaviours::SetSession)
    TickJournal& Journal() { return owner.journal; }
    const Session& GetSession() const { return owner.session; }
    const Data& GetData() const { return owner.data; }
    // The data's WaitForCondition conditions (BehaviourData::conditions), prepared once
    const cond::Table& Conditions() const { return *owner.conditions; }
    // A message once (or once for each key)
    void Log(const std::string& message, const std::string& key = {}) { owner.Log(message, key); }
    std::string Name() const { return owner.Name(static_cast<std::size_t>(self - 1)); }

    // The game's flags (g_Flags), as the session's state has them (EntityBehaviours::SetFlags).
    // With no state, or past its flags, a flag reads clear and a write is dropped (logged once).
    bool IsFlagSet(uint16_t flag) { return owner.IsFlagSet(flag); }
    // A write, kept for the tick's undo (see LOOP_VISITS)
    void WriteFlag(uint16_t flag, bool set) { owner.WriteFlag(flag, set); }
    // The room's tile swap for trigger applied to its map now (EntityBehaviours::SetTileSwapper),
    // its cells kept for the tick's undo; false if the room has none
    bool TriggerTileSwap(uint8_t trigger) { return owner.TriggerTileSwap(trigger); }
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
    // SetSpriteRotationAnimFlags' part in the body (loadroomsprites.asm:283-326): a sprite given an
    // ambush pose (the spawn rules' poses that don't flip with facing: the mimic's and the
    // mushroom's) has its CombatFlags set to $40 (_initAmbush, :304-306), so neither invincible nor
    // walking backwards. (Its AIState $10 is enemy AI's, which doesn't run yet.) Its pose is
    // RoomEntities' (Sync's reset, SetRotationPose).
    void SetSpriteRotationAnimFlags(Context& c);
    // RefreshSpriteFacing (SB:479-485): its pose is reset for its facing (AC_FRAME_DIRTY, which
    // UpdateFrames sees this frame: _resetFrame gives the pose SetSpriteRotationAnimFlags would; a
    // parked one RoomEntities::Sync poses at once), and SetSpriteRotationAnimFlags' body part
    void RefreshSpriteFacing(Context& c);
    // RefreshFacingIfRotatable (SB:464-469): unless it keeps to one orientation
    void RefreshFacingIfRotatable(Context& c);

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
    // BehaviourStateCommands.cpp's: the flags, the switches and the tile swaps
    const std::vector<Binding>& StateBindings();
    // BehaviourConditions.cpp's: WaitForCondition
    const std::vector<Binding>& ConditionBindings();
}

#endif // _BEHAVIOUR_CONTEXT_H_
