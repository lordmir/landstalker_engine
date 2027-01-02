// ai_cutscene_oracle_test: a cutscene that an enemy's script starts inside its AI's tick, against each
// release's own code. The one of the original game is the Silver Knight's (Room226's entity 0,
// Behaviour161): hostile as the room loads, its first tick is EnemyAI_Knight2_A's _idle, whose
// bsr j_j_OnTick runs MakeNonHostile, WaitForCondition 24 (PlayerNearThievesBoss: met at once by a
// player who comes in from Room224), StartLoCutscene 32, LockPlayerInput and MoveNoClip's first step;
// then CheckPlayerInRange, on where he has moved to, and StartEnemyChase if the player is in the box.
// - The game's side: UpdateEntities itself (playerstats.asm:176) on the 68000 core
//   (conditions/m68k/Cpu.h) over 64 KB of RAM holding the room's sprites as the engine spawns them,
//   the player where the case puts them; only LoadCutsceneDialogue is a stub (it returns), and
//   trap #0 is passed over.
// - The engine's: EntityBehaviours' Run on the same room from the archive, its Lua AI, and Resume at
//   once where it suspends for the cutscene.
// - Compared: at the cutscene (its id, and what has run by then: every entity, the AIState, the lock),
//   and after each frame, until the knight follows the player ($26: its steps read the heightmap, which
//   the game's side here hasn't; they are other tests'): every entity's script (BehaviourLUTPtr,
//   BehavCmd, BehavParam), AIState, centre, facing, InitInteractFlags' IF_HOSTILE, and
//   g_ControllerPlayback.
// - The cases: the player standing at every centre along X (the detection box's ends and the
//   condition's), along Y, and over the cells of the warp from Room224 as a walk through its door
//   leaves them (one step in: in the box, so the chase replaces the script under the lock). What they
//   reach is counted: the cutscene in the AI's tick, with and without the chase after it.
// - Which entities of all rooms could start a cutscene or print a text inside their AI's tick
//   (hostile as they load, of a type with AI, such a command in their script) against the golden list
//   (--golden), and that no script the AI's values name holds one.
//
// Usage: ai_cutscene_oracle_test [--golden FILE | --list] ARCHIVE.zip ROM.bin [ARCHIVE.zip ROM.bin]...
#include "conditions/m68k/Cpu.h"
#include "cutscenes/RamWorld.h"

#include "AssetSource.h"
#include "EntityBehaviours.h"
#include "NewGame.h"
#include "Player.h"
#include "RoomEntities.h"
#include "script/ScriptHost.h"
#include "script/ScriptLibrary.h"

#include <landstalker/cutscenes/CutsceneCode.h>
#include <landstalker/main/Rom.h>

#include <cstdio>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
using cutscene_test::Symbol;

constexpr uint16_t ROOM = 226;
constexpr uint16_t CUTSCENE = 32;
constexpr uint8_t FOLLOW_PLAYER = 0x26; // EB_FollowPlayerWithJump
constexpr int FRAMES = 80;              // Past the script's walk (48 steps) and its MakeHostile
constexpr uint32_t J_UPDATE_ENTITIES = 0x010300; // spritefuncsjumptable.asm: jmp UpdateEntities(pc)
constexpr uint32_t J_LOAD_BEHAVIOUR = 0x09B000;  // loadspritebehaviour.asm: jmp LoadSpriteBehaviour(pc)
constexpr uint32_t RETURN = 0xF00000;

int checks = 0;
int failures = 0;
void Check(bool ok, const std::string& what)
{
    ++checks;
    if (!ok && ++failures <= 30)
    {
        std::printf("FAIL %s\n", what.c_str());
    }
}

// What both sides are compared by
struct State
{
    struct Entity
    {
        uint32_t ptr = 0; // in the scripts' table
        int cmd = 0, param = 0, ai_state = 0, x = 0, y = 0, facing = 0;
        bool hostile = false;
        bool operator==(const Entity&) const = default;
    };
    std::vector<Entity> entities;
    uint32_t playback = 0;
    bool operator==(const State&) const = default;
    std::string Text() const
    {
        std::string text = "playback " + std::to_string(playback);
        for (const Entity& e : entities)
        {
            text += " [" + std::to_string(e.ptr) + " $" + std::to_string(e.cmd) + "," + std::to_string(e.param) + " ai " +
                    std::to_string(e.ai_state) + " at " + std::to_string(e.x) + "," + std::to_string(e.y) + " f" + std::to_string(e.facing) +
                    (e.hostile ? " hostile]" : "]");
        }
        return text;
    }
};
// A frame: its state after, and the cutscenes it ran, each with the state it found
struct Frame
{
    State after;
    std::vector<std::pair<int, State>> cutscenes;
};

// The game's side
class Game : public m68k::Bus
{
public:
    Game(const std::vector<uint8_t>& rom_in, uint32_t dialogue_in) : rom(rom_in), program(rom_in), dialogue(dialogue_in) {}

    uint32_t Read(uint32_t address, int size) override
    {
        uint32_t value = 0;
        for (int i = 0; i < size; ++i)
        {
            const uint32_t at = (address + static_cast<uint32_t>(i)) & 0xFFFFFF;
            value = value << 8 | (at >= 0xFF0000 ? ram[at - 0xFF0000] : at < rom.size() ? rom[at] : 0u);
        }
        return value;
    }
    void Write(uint32_t address, int size, uint32_t value) override
    {
        for (int i = 0; i < size; ++i)
        {
            const uint32_t at = (address + static_cast<uint32_t>(i)) & 0xFFFFFF;
            if (at < 0xFF0000)
            {
                throw m68k::Error(at, "a write outside RAM");
            }
            ram[at - 0xFF0000] = static_cast<uint8_t>(value >> (8 * (size - 1 - i)));
        }
    }
    static uint32_t Slot(std::size_t n) { return Symbol("Player_X") + 0x80u * static_cast<uint32_t>(n); }
    void Put(std::size_t slot, const char* field, int size, uint32_t value) { Write(Slot(slot) + Symbol(field), size, value); }
    uint32_t Get(std::size_t slot, const char* field, int size) { return Read(Slot(slot) + Symbol(field), size); }

    // The sprite table as the room's load leaves it, from the engine's bodies (InitialiseSprites' own
    // tests are others'), and the scripts loaded by the game's LoadSpriteBehaviour
    void Load(const SpriteList& bodies, const RoomGraphics& room)
    {
        ram.assign(0x10000, 0);
        for (std::size_t n = 0; n < bodies.size(); ++n)
        {
            const SpriteBody& b = bodies[n];
            Put(n, "X", 1, static_cast<uint32_t>(b.cell_x));
            Put(n, "Y", 1, static_cast<uint32_t>(b.cell_y));
            Put(n, "SubX", 1, static_cast<uint32_t>(b.centre_x - b.cell_x * 16));
            Put(n, "SubY", 1, static_cast<uint32_t>(b.centre_y - b.cell_y * 16));
            Put(n, "CentreX", 2, b.centre_x);
            Put(n, "CentreY", 2, b.centre_y);
            Put(n, "RotationAndSize", 1, static_cast<uint32_t>(b.facing | b.size));
            Put(n, "Height", 1, b.height);
            Put(n, "Speed", 1, b.speed);
            Put(n, "StateFlags", 1, b.state_flags);
            Put(n, "InteractFlags", 1, b.interact);
            Put(n, "InitInteractFlags", 1, b.interact);
            Put(n, "CombatFlags", 1, b.combat_flags);
            Put(n, "FallRate", 1, b.fall_rate);
            Put(n, "GroundHeight", 2, b.ground);
            Put(n, "Z", 2, static_cast<uint32_t>(b.box.z));
            if (n > 0)
            {
                Put(n, "Dialogue", 2, room.entities.at(n - 1).type);
                Put(n, "BehaviourLUTIndex", 2, room.entities.at(n - 1).behaviour);
                Call(J_LOAD_BEHAVIOUR, Slot(n), nullptr);
            }
        }
        Write(Slot(bodies.size()), 2, 0xFFFF);
        count = bodies.size();
        // The table's start: script 0's
        Put(count + 1, "BehaviourLUTIndex", 2, 0);
        Call(J_LOAD_BEHAVIOUR, Slot(count + 1), nullptr);
        table = Get(count + 1, "BehaviourLUTPtr", 4);
    }

    Frame Update()
    {
        Frame frame;
        Call(J_UPDATE_ENTITIES, 0, &frame);
        frame.after = Look();
        return frame;
    }

private:
    State Look()
    {
        State state;
        state.playback = Read(Symbol("g_ControllerPlayback"), 2);
        for (std::size_t n = 1; n < count; ++n)
        {
            State::Entity e;
            e.ptr = Get(n, "BehaviourLUTPtr", 4) - table;
            e.cmd = static_cast<int>(Get(n, "BehavCmd", 1));
            e.param = static_cast<int>(Get(n, "BehavParam", 1));
            e.ai_state = static_cast<int>(Get(n, "AIState", 1));
            e.x = static_cast<int>(Get(n, "CentreX", 2));
            e.y = static_cast<int>(Get(n, "CentreY", 2));
            e.facing = static_cast<int>(Get(n, "RotationAndSize", 1) & 0xC0);
            e.hostile = (Get(n, "InitInteractFlags", 1) & 0x80) != 0;
            state.entities.push_back(e);
        }
        return state;
    }
    void Call(uint32_t entry, uint32_t a5, Frame* frame)
    {
        m68k::Cpu cpu(program, *this);
        cpu.a[5] = a5;
        cpu.a[7] = 0xFFFF00;
        cpu.Push(RETURN, 4);
        cpu.pc = entry;
        for (long n = 0; cpu.pc != RETURN; ++n)
        {
            if (n > 100000)
            {
                throw m68k::Error(cpu.pc, "runs on");
            }
            if (frame && cpu.pc == dialogue)
            {
                frame->cutscenes.emplace_back(static_cast<int>(cpu.d[0] & 0xFFFF), Look());
                cpu.pc = cpu.Pop(4);
                continue;
            }
            if (Read(cpu.pc, 2) == 0x4E40) // trap #0; dc.w sound
            {
                cpu.pc += 4;
                continue;
            }
            cpu.Step();
        }
    }

    const std::vector<uint8_t>& rom;
    m68k::Program program;
    uint32_t dialogue;
    std::vector<uint8_t> ram = std::vector<uint8_t>(0x10000, 0);
    std::size_t count = 0;
    uint32_t table = 0;
};

// The engine's: the archive's room, scripts and AI
class Engine
{
public:
    explicit Engine(std::shared_ptr<const AssetSource> assets_in)
        : assets(std::move(assets_in)), physics(assets->GetPhysicsRules()), player(physics, assets->GetInputPlaybackRules()),
          room(assets->GetRoom(ROOM))
    {
        data.behaviours = assets->GetBehaviours();
        if (!data.behaviours)
        {
            throw std::runtime_error(assets->GetBehavioursError());
        }
        data.types = std::shared_ptr<const EntityTypes>(assets, &assets->GetEntityTypes());
        data.rules = std::shared_ptr<const EntitySpawnRules>(assets, &assets->GetEntitySpawnRules());
        data.scripts = assets->GetScripts();
        data.sheets = [this](uint8_t id) {
            auto& sheet = sheets[id];
            if (!sheet)
            {
                sheet = std::make_shared<const SpriteSheet>(assets->GetSprite(id));
            }
            return sheet;
        };
        data.log = [this](const std::string& message) { logs.push_back(message); };
        lua = std::make_unique<script::ScriptSession>(data.scripts, data.log);
    }

    // The room entered anew, the player's centre at (x, y)
    void Load(uint16_t x, uint16_t y)
    {
        state = MakeNewGame(*assets);
        entities = std::make_unique<RoomEntities>(data);
        behaviours = std::make_unique<EntityBehaviours>(EntityBehaviours::Data{data.behaviours, data.rules, data.types, data.log});
        entities->Spawn(room, state.get());
        entities->ApplyFlagTables(room, &state->flags);
        entities->Place(room);
        bodies.assign(1, SpriteBody{});
        bodies[0].size = static_cast<uint8_t>(physics.player_size);
        bodies[0].height = static_cast<uint8_t>(physics.player_height);
        CalcSpriteHitbox(bodies[0], x / 16, y / 16, x % 16, y % 16, Cells(), player.GetRules());
        for (std::size_t k = 0; k < room.entities.size(); ++k)
        {
            bodies.push_back(entities->GetBody(k, room, player.GetRules()));
        }
        behaviours->Reset(room, entities->GetRecords(), bodies);
        behaviours->SetFlags(&state->flags);
        player.GetPlayback().Stop();
        EntityBehaviours::Session session;
        session.state = state.get();
        session.scripts = lua.get();
        session.room = ROOM;
        session.room_serial = ++serial;
        session.playback = &player.GetPlayback();
        session.player = &player;
        behaviours->SetSession(session);
        behaviours->SetCutsceneHost({[](uint16_t, std::size_t) { return std::string(); }, {}});
        hit = PendingHit{};
    }

    Frame Update()
    {
        Frame frame;
        auto stopped = behaviours->Run(bodies, Cells(), random, hit, player.GetRules());
        while (stopped)
        {
            const auto& held = behaviours->GetSuspended();
            if (!held || frame.cutscenes.size() > 8)
            {
                throw std::runtime_error("the engine stopped for something else");
            }
            // (CSA_0020: its dialogue $01E)
            frame.cutscenes.emplace_back(held->cutscene == CUTSCENE ? 0x1E : -1, Look());
            stopped = behaviours->Resume(EntityBehaviours::ResumeMode::NORMAL, bodies, Cells(), random, hit, player.GetRules());
        }
        frame.after = Look();
        return frame;
    }

    SpriteList bodies;
    std::shared_ptr<const AssetSource> assets;
    PhysicsRules physics;
    Player player;
    RoomGraphics room;
    std::vector<std::string> logs;

private:
    HeightmapCells Cells() const
    {
        return [this](int x, int y) -> uint16_t {
            const RoomMap& map = room.map;
            return x < 0 || y < 0 || x >= map.heightmap_width || y >= map.heightmap_height
                       ? uint16_t{0}
                       : map.heightmap[static_cast<std::size_t>(y * map.heightmap_width + x)];
        };
    }
    State Look() const
    {
        State out;
        out.playback = player.GetPlayback().Word();
        for (std::size_t k = 0; k + 1 < bodies.size(); ++k)
        {
            const EntityBehaviours::Entity& entity = behaviours->GetEntities().at(k);
            const SpriteBody& body = bodies[k + 1];
            out.entities.push_back({entity.state.ptr, entity.state.cmd, entity.state.param, body.ai_state, body.centre_x, body.centre_y,
                                    body.facing, entity.InitiallyHostile()});
        }
        return out;
    }

    RoomEntities::Data data;
    std::map<uint8_t, std::shared_ptr<const SpriteSheet>> sheets;
    std::unique_ptr<script::ScriptSession> lua;
    std::shared_ptr<GameState> state;
    std::unique_ptr<RoomEntities> entities;
    std::unique_ptr<EntityBehaviours> behaviours;
    GameRandom random;
    PendingHit hit;
    uint32_t serial = 0;
};

struct Reached
{
    int cases = 0, in_ai = 0, chase = 0, walked = 0;
};

// One case: both sides frame by frame
void Run(Engine& engine, Game& game, uint16_t x, uint16_t y, const std::string& name, Reached& reached)
{
    const std::string where = name + " player at " + std::to_string(x) + "," + std::to_string(y);
    engine.Load(x, y);
    game.Load(engine.bodies, engine.room);
    ++reached.cases;
    for (int n = 0; n < FRAMES; ++n)
    {
        Frame ours = engine.Update();
        Frame theirs = game.Update();
        if (n > 0 && theirs.after.entities.at(0).cmd == FOLLOW_PLAYER)
        {
            // (He has stepped after the player, by a heightmap the game's side hasn't)
            for (State::Entity* e : {&ours.after.entities.at(0), &theirs.after.entities.at(0)})
            {
                e->x = e->y = e->facing = 0;
            }
        }
        const std::string at = where + " frame " + std::to_string(n) + ": ";
        Check(ours.cutscenes.size() == theirs.cutscenes.size(), at + std::to_string(ours.cutscenes.size()) + " cutscenes, the game's " +
                                                                    std::to_string(theirs.cutscenes.size()));
        for (std::size_t i = 0; i < std::min(ours.cutscenes.size(), theirs.cutscenes.size()); ++i)
        {
            Check(ours.cutscenes[i].first == theirs.cutscenes[i].first, at + "another cutscene");
            Check(ours.cutscenes[i].second == theirs.cutscenes[i].second, at + "at the cutscene\n  engine " + ours.cutscenes[i].second.Text() +
                                                                              "\n  game   " + theirs.cutscenes[i].second.Text());
        }
        Check(ours.after == theirs.after, at + "after it\n  engine " + ours.after.Text() + "\n  game   " + theirs.after.Text());
        if (!theirs.cutscenes.empty() && n == 0)
        {
            // (The first tick is the AI's: hostile until the script's MakeNonHostile in it)
            ++reached.in_ai;
            reached.chase += theirs.after.entities.at(0).ai_state == 0x10;
        }
        if (theirs.after.entities.at(0).cmd == FOLLOW_PLAYER || !(ours.after == theirs.after))
        {
            reached.walked += n > 0;
            break;
        }
    }
}

// The entities hostile as they load, of a type with AI, whose script holds a cutscene or a text:
// before it, the commands that change whether they are ("-": none, so their AI's tick runs it)
std::vector<std::string> Candidates(const AssetSource& assets)
{
    const auto behaviours = assets.GetBehaviours();
    const BehaviourProgram& program = behaviours->program;
    const auto first_held = [&program](std::size_t script) -> std::optional<std::string> {
        std::string line;
        std::string before = "-";
        const uint32_t start = program.GetScriptStart(script);
        for (uint32_t at = start; at < start + program.GetScriptSize(script);)
        {
            const BehaviourProgram::Command* command = program.GetCommand(program.GetByte(at));
            if (!command)
            {
                break;
            }
            if (command->name == "MakeHostile" || command->name == "MakeNonHostile")
            {
                before = command->name;
            }
            if (command->name == "StartLoCutscene" || command->name == "StartHiCutscene" || command->name == "PrintText")
            {
                return command->name + " " + std::to_string(program.GetByte(at + 1)) + " after " + before;
            }
            at += command->size;
        }
        return std::nullopt;
    };
    std::vector<std::string> out;
    for (uint16_t index = 0; index < assets.GetRoomCount(); ++index)
    {
        const RoomGraphics room = assets.GetRoom(index);
        for (std::size_t k = 0; k < room.entities.size(); ++k)
        {
            const RoomEntity& entity = room.entities[k];
            if (!entity.hostile || !behaviours->FindEnemyAi(entity.type) || entity.behaviour >= program.GetScriptCount())
            {
                continue;
            }
            if (const auto held = first_held(entity.behaviour))
            {
                char text[64];
                std::snprintf(text, sizeof(text), "Room%03d e%zu B%03d ", index, k, entity.behaviour);
                out.push_back(text + *held);
            }
        }
    }
    // The scripts the AI's values name (e:load_behaviour's)
    for (const script::ScriptLibrary::AiBody& body : assets.GetScripts()->ai_bodies)
    {
        for (const auto& [name, value] : body.params)
        {
            if (name.find("behaviour") != std::string::npos && value >= 0 && static_cast<std::size_t>(value) < program.GetScriptCount())
            {
                if (const auto held = first_held(static_cast<std::size_t>(value)))
                {
                    out.push_back(body.name + " " + name + " " + std::to_string(value) + " " + *held);
                }
            }
        }
    }
    return out;
}
} // namespace

int main(int argc, char** argv)
{
    std::string golden_path;
    bool list = false;
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--golden" && i + 1 < argc)
        {
            golden_path = argv[++i];
        }
        else if (arg == "--list")
        {
            list = true;
        }
        else
        {
            args.push_back(arg);
        }
    }
    if (args.empty() || args.size() % 2 != 0)
    {
        std::printf("usage: ai_cutscene_oracle_test [--golden FILE | --list] ARCHIVE.zip ROM.bin [ARCHIVE.zip ROM.bin]...\n");
        return 2;
    }
    std::vector<std::string> golden;
    if (!golden_path.empty())
    {
        std::ifstream file(golden_path);
        Check(file.good(), "no golden file " + golden_path);
        for (std::string line; std::getline(file, line);)
        {
            if (!line.empty() && line[0] != '#')
            {
                golden.push_back(line);
            }
        }
    }
    for (std::size_t i = 0; i < args.size(); i += 2)
    {
        try
        {
            const std::shared_ptr<const AssetSource> assets = OpenAssetSource(args[i]);
            const std::vector<std::string> candidates = Candidates(*assets);
            if (list)
            {
                for (const std::string& line : candidates)
                {
                    std::printf("%s\n", line.c_str());
                }
                continue;
            }
            if (!golden_path.empty())
            {
                Check(candidates == golden, args[i] + ": the entities that could start a cutscene in their AI's tick aren't the golden list's "
                                                      "(--list prints them)");
            }
            const Landstalker::Rom rom(args[i + 1]);
            Landstalker::Cutscenes::RomInfo info;
            Landstalker::Cutscenes::ReadRom(rom, &info);
            std::ifstream file(args[i + 1], std::ios::binary);
            const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
            Game game(bytes, info.routines.at("LoadCutsceneDialogue"));
            Engine engine(assets);
            Reached reached;
            const std::string name = args[i + 1].substr(args[i + 1].find_last_of('/') + 1);
            const SpriteBody knight = [&engine] {
                engine.Load(0, 0);
                return engine.bodies.at(1);
            }();
            // Along X through his box ($60 ahead, $10 behind) and past the condition's cell ($1B)
            for (int x = knight.centre_x - 40; x < 0x1D * 16; ++x)
            {
                Run(engine, game, static_cast<uint16_t>(x), knight.centre_y, name, reached);
            }
            // Along Y past its sides ($30), at its near end, in it and out of it
            for (const int x : {knight.centre_x - 16, knight.centre_x - 15, knight.centre_x + 40, knight.centre_x + 97, knight.centre_x + 98})
            {
                for (int y = knight.centre_y - 52; y <= knight.centre_y + 52; ++y)
                {
                    Run(engine, game, static_cast<uint16_t>(x), static_cast<uint16_t>(y), name, reached);
                }
            }
            // The door from Room224: its cells, as they come in and after the walk's next step (2)
            for (const int y : {360, 376, 392})
            {
                for (const int x : {280, 282})
                {
                    const int chase = reached.chase, in_ai = reached.in_ai;
                    Run(engine, game, static_cast<uint16_t>(x), static_cast<uint16_t>(y), name, reached);
                    Check(reached.in_ai == in_ai + 1, name + ": no cutscene at the door");
                    Check(reached.chase == chase + (x == 282 ? 1 : 0), name + ": the chase at the door, x " + std::to_string(x));
                }
            }
            for (const std::string& line : engine.logs)
            {
                Check(false, name + ": the engine logged " + line);
            }
            Check(reached.in_ai > 100 && reached.chase > 100 && reached.in_ai - reached.chase > 50 && reached.walked > 50,
                  name + ": the cases reach too little");
            std::printf("%s: %d cases, %d with the cutscene in the AI's tick, %d of them chased after it, %d walked to the chase; %zu candidates\n",
                        name.c_str(), reached.cases, reached.in_ai, reached.chase, reached.walked, candidates.size());
        }
        catch (const std::exception& e)
        {
            Check(false, args[i + 1] + ": " + e.what());
        }
    }
    if (list)
    {
        return 0;
    }
    std::printf("ai_cutscene_oracle_test: %d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
