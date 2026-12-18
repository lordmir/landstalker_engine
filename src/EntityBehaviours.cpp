#include "EntityBehaviours.h"

#include <string_view>
#include <utility>

// The commands follow the game's handlers (spritebehaviours.asm, "SB" below; the jump table is
// spritebehaviourjumptable.asm), byte for byte: the comments give the asm's lines. Each handler
// moves the script on by its record's size as the asm does (LoadNextCmd with its moveq, or
// ProcessNextCmdImmediately_1/_2), which must be the record size liblandstalker gives the command
// (checked as the handlers are bound to the program's command bytes, by name).

struct EntityBehaviours::Context
{
    const BehaviourProgram& program;
    BehaviourState& state;
    SpriteList& bodies;
    int self; // bodies' index
    const HeightmapCells& heightmap;
    GameRandom& random;
    PendingHit& hit;
    int move_timed;     // MoveTimed's command byte
    int move_to_target; // MoveToTargetPosition's, or -1

    SpriteBody& Body() { return bodies[static_cast<std::size_t>(self)]; }
};

namespace
{
    using Context = EntityBehaviours::Context;
    using Flow = EntityBehaviours::Flow;
    using Stop = BehaviourState::Stop;

    // The same-tick guard: a tick that runs any one record more than this many times goes round a
    // loop the game would never leave (it hangs there), and is undone. No release's script runs a
    // record twice in a tick; 4 lets a loop that turns until a way is free (MoveUntilCollision,
    // TurnCWImmediate, GoToInstruction back) try each of the four facings once.
    constexpr uint8_t LOOP_VISITS = 4;

    // LoadNextCmd (SB:31-37): on by advance bytes (signed), then the command and the byte after it.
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

    // ProcessNextCmdImmediately_1/_2 (SB:17-27): on, and the next command this tick
    Flow Next(Context& c, int32_t advance)
    {
        LoadNextCmd(c, advance);
        return c.state.stopped == Stop::END ? Flow::END_TICK : Flow::NEXT_COMMAND;
    }

    // subq.b #1,BehavParam(a5): the count left
    uint8_t CountDown(Context& c)
    {
        return --c.state.param;
    }

    // A step the way it faces: MoveSpriteForward, or MoveSpriteForwardNoClip (SB:100-121). Its
    // command passes the player if it is MoveToTargetPosition (ApplyContactDamage, SB:234-235).
    // g_PlayerHurtTimer: nothing hurts the player yet.
    SpriteStep Step(Context& c, bool no_clip)
    {
        SpriteStepOptions options;
        options.no_clip = no_clip;
        options.passes_player = c.move_to_target >= 0 && c.state.cmd == c.move_to_target;
        return MoveSpriteForward(c.bodies, c.self, c.heightmap, c.hit, options);
    }

    // RefreshSpriteFacing (SB:479-485): its pose is reset for its facing (AC_FRAME_DIRTY, which
    // UpdateFrames sees this frame: _resetFrame gives the pose SetSpriteRotationAnimFlags would)
    void RefreshSpriteFacing(Context& c)
    {
        c.state.refresh_pose = true;
    }
    // RefreshFacingIfRotatable (SB:464-469): unless it keeps to one orientation
    void RefreshFacingIfRotatable(Context& c)
    {
        if (!(c.Body().interact & SpriteBody::IF_NO_ROTATE))
        {
            RefreshSpriteFacing(c);
        }
    }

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

    // The commands run, by liblandstalker's name, with each record's size as its handler takes it
    struct Binding
    {
        std::string_view name;
        uint8_t size;
        EntityBehaviours::Handler run;
    };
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
    };

    const char* StopName(Stop stop)
    {
        switch (stop)
        {
        case Stop::UNSUPPORTED: return "stopped: a command the engine doesn't run yet";
        case Stop::LOOP: return "this tick went round a loop the game would never leave, and was undone";
        case Stop::END: return "stopped: its script left the behaviour table";
        default: return "";
        }
    }
}

EntityBehaviours::EntityBehaviours(Data data_in)
    : data(std::move(data_in))
{
    if (!data.behaviours)
    {
        return;
    }
    // Each command the program has that a handler runs, by name, if the handler takes its record as
    // the program has it
    const BehaviourProgram& program = data.behaviours->program;
    for (int id = 0; id < static_cast<int>(handlers.size()); ++id)
    {
        const BehaviourProgram::Command* command = program.GetCommand(static_cast<uint8_t>(id));
        if (!command)
        {
            continue;
        }
        for (const Binding& binding : BINDINGS)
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

void EntityBehaviours::Reset(const RoomGraphics& room, SpriteList& bodies)
{
    Clear();
    if (!HasData())
    {
        return;
    }
    room_name = room.info.name.empty() ? "Room " + std::to_string(room.info.index) : room.info.name;
    const BehaviourProgram& program = data.behaviours->program;
    const BehaviourSpawnRules& spawn = data.behaviours->spawn;
    // g_BehavPhaseStagger, cleared as the room loads (loadroomsprites.asm:51)
    uint8_t stagger = 0;
    entities.reserve(room.entities.size());
    for (std::size_t k = 0; k < room.entities.size() && k + 1 < bodies.size(); ++k)
    {
        const RoomEntity& placed = room.entities[k];
        SpriteBody& body = bodies[k + 1];
        Entity& entity = entities.emplace_back();
        entity.type = placed.type;
        // _saveInitState (:530) keeps InteractFlags as InitialiseSprites left them (a chest's are
        // IF_NO_ROTATE alone)
        entity.initially_hostile = body.interact & SpriteBody::IF_HOSTILE;
        entity.enemy_ai = data.behaviours->FindEnemyAi(placed.type).has_value();
        // The script (:193-206): an item whose behaviour's low byte is 0 has the shop item's. Then
        // one whose BehaviourLUTIndex is still 0 (cleared, :131) has its own (:407-409): an item
        // rule of 0 so leaves such an item its behaviour.
        uint16_t index = placed.behaviour;
        if (data.rules && placed.type >= data.rules->first_item_type && (index & 0xFF) == 0)
        {
            index = spawn.item_behaviour;
        }
        if (index == 0)
        {
            index = placed.behaviour;
        }
        BehaviourState& state = entity.state;
        if (index >= program.GetScriptCount())
        {
            // The room's reader takes no such script: a guard
            state.ptr = static_cast<uint32_t>(program.GetSize());
            state.stopped = Stop::END;
            Log(Name(k) + " has behaviour " + std::to_string(index) + ", which the program hasn't: it runs no script");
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
        body.behaviour_param = state.Word();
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

void EntityBehaviours::Run(SpriteList& bodies, const HeightmapCells& heightmap, GameRandom& random, PendingHit& hit)
{
    if (frozen || !HasData())
    {
        return;
    }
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
        if (entity.initially_hostile)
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
        Tick(k, bodies, heightmap, random, hit);
        bodies[k + 1].behaviour_param = entity.state.Word();
    }
}

void EntityBehaviours::Tick(std::size_t index, SpriteList& bodies, const HeightmapCells& heightmap, GameRandom& random,
                            PendingHit& hit)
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
    if (state.stopped == Stop::UNSUPPORTED || state.stopped == Stop::END)
    {
        return;
    }
    const BehaviourProgram& program = data.behaviours->program;
    Context context{program, state, bodies, self, heightmap, random, hit, move_timed, move_to_target};
    // What the tick may have to undo: see LOOP_VISITS
    const uint32_t entry = state.ptr;
    const BehaviourState state_before = state;
    const SpriteBody body_before = bodies[static_cast<std::size_t>(self)];
    const GameRandom random_before = random;
    const PendingHit hit_before = hit;
    visits.resize(program.GetSize());
    for (const uint32_t ptr : visited) // The last tick's counts
    {
        visits[ptr] = 0;
    }
    visited.clear();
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
        uint8_t& count = visits[state.ptr];
        if (count == 0)
        {
            visited.push_back(state.ptr);
        }
        if (++count > LOOP_VISITS)
        {
            // The game would never leave this loop: the entity stands, its tick undone
            state = state_before;
            state.stopped = Stop::LOOP;
            bodies[static_cast<std::size_t>(self)] = body_before;
            random = random_before;
            hit = hit_before;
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
    if (entity.initially_hostile && entity.enemy_ai)
    {
        text += " (enemy AI: stands)";
    }
    if (state.stopped != Stop::NONE)
    {
        text += std::string(" (") + StopName(state.stopped) + ")";
    }
    return text;
}
