// tests/items/ItemUseRunner.cpp: the engine's item use (src/items/ItemUseRunner.h) on hand-written
// item files (the archive's text, read by liblandstalker's ItemUse), and its place in the menu's
// close (RoomSession: FADE_IN, LoadMagicSwordGfx's frames, ITEM_POST_USE, then the rest of the frame).
// What each pass does against the game's own code is the oracle's (ItemUseOracle.cpp); here the
// runner's own rules: the frames its waits and ConsumeItem take, the texts and their answers, the
// default (no handler), the placeholder (an item needing what isn't built, refused whole, nothing
// done), the B-skip, and the post-use pass's frames; the Key's passes over a world's doors; and the
// menu's world (items::MenuWorld), which forwards every call to the room's (the doors' included) but
// plays the sounds as the menu's, an ailment's included.
// Needs no ROM or archive.
#include "collision/Check.h"
#include "collision/PlaybackFixture.h"

#include "RoomSession.h"
#include "items/ItemUseRunner.h"
#include "items/MenuWorld.h"
#include "state/GameRules.h"
#include "script/ScriptLibrary.h"

#include <algorithm>
#include <cstdio>

namespace {

namespace IU = Landstalker::ItemUse;
using items::ItemPass;
using items::ItemUseMenu;
using items::UseResult;

const char* MODULE = R"(NothingHappened: 0x16
MenuText:
  - Item: 0x30
    ExploredPercent: {String: 0x19, Flags: 643, Start: 3, Scale: 100, Divisor: 642, Cap: 100}
  - {Item: 0x24, String: 0x1B}
Helpers:
  ekeeke_heal:
    File: itemuse1
    After: Item000
    Do:
      - health: {add: {max_health: {shift: 1}, at_least: 0x0A00}}
)";

std::shared_ptr<items::ItemUseProgram> MakeProgram(const std::map<std::string, std::string>& items)
{
    std::map<std::string, std::string> files{{IU::MODULE_FILE, MODULE}};
    for (const auto& [name, text] : items)
    {
        files[std::string(IU::FOLDER) + "/" + name] = text;
    }
    auto program = std::make_shared<items::ItemUseProgram>();
    program->data = std::make_shared<IU::ItemUseData>(IU::AllFromYaml(files, IU::RoomNames::Numbered(1000)));
    return program;
}

std::shared_ptr<GameState> MakeState()
{
    auto rules = std::make_shared<GameStateRules>();
    rules->flags = 0x200;
    rules->inventory_items = 0x40;
    rules->rooms_visited = 0x320;
    rules->gold_limit = 0xFFFF;
    rules->life_stock_item = 0x3E;
    auto state = std::make_shared<GameState>(rules, [](uint16_t) { return uint8_t{9}; });
    state->max_health = 0x1000;
    state->health = 0x0300;
    return state;
}

class FakeWorld : public items::ItemWorld
{
public:
    uint16_t room = 1;
    int64_t x = 0, y = 0, ground_type = 0;
    std::vector<int> sounds, swaps, inflicted;
    bool no_status = false; // Inflict's false: the world runs no status effects
    bool hostile = false, life_stock = false;
    uint16_t GetRoom() const override { return room; }
    int64_t GetPlayer(IU::PlayerField field) const override
    {
        return field == IU::PlayerField::X ? x : field == IU::PlayerField::Y ? y : field == IU::PlayerField::GROUND_TYPE ? ground_type : 0;
    }
    bool AnyHostileEnemies() const override { return hostile; }
    bool LifeStockNearby(uint8_t, int) const override { return life_stock; }
    void PlaySound(uint8_t sound) override { sounds.push_back(sound); }
    bool TileSwap(uint8_t trigger) override
    {
        swaps.push_back(trigger);
        return true;
    }
    std::optional<uint8_t> inflict_sound; // Inflict's sound (none: a ring's ward)
    bool Inflict(uint8_t bit, std::optional<uint8_t>& sound) override
    {
        inflicted.push_back(bit);
        sound = inflict_sound;
        return !no_status;
    }
    // The doors: CheckUnlockDoor's answer, and the calls in order ("sprite", "tileswap 8", "ground")
    bool unlockable = false;
    mutable int unlockable_asked = 0;
    std::vector<std::string> doors;
    bool LockedDoorUnlockable() const override
    {
        ++unlockable_asked;
        return unlockable;
    }
    void UnlockDoorSprite() override { doors.push_back("sprite"); }
    void UnlockDoorTileSwap(uint8_t id) override { doors.push_back("tileswap " + std::to_string(id)); }
    void RefreshPlayerGround() override { doors.push_back("ground"); }
};

// Runs a menu use to its end, the texts answered at once: the frames it took, and the texts
int RunMenu(ItemUseMenu& use, GameState& state, items::ItemWorld& world, std::vector<std::string>* texts = nullptr)
{
    GameRandom random;
    int frames = 0;
    for (int guard = 0; guard < 10000; ++guard)
    {
        const auto status = use.Tick(state, world, random);
        if (status == ItemUseMenu::Status::DONE)
        {
            return frames;
        }
        if (status == ItemUseMenu::Status::TEXT)
        {
            if (texts)
            {
                texts->push_back(use.GetTextString() ? std::to_string(*use.GetTextString()) : use.GetTextLiteral());
            }
            use.TextDone();
            continue;
        }
        ++frames;
    }
    CHECK_MSG(false, "the use ends");
    return frames;
}

void CheckMenuUses()
{
    const auto program = MakeProgram({
        {"Item000.yaml", "Index: 0\nPre:\n  Do:\n    - call: {helper: ekeeke_heal}\n    - consume\n    - sound: 0x5A\n    - succeed\n"},
        {"Item018.yaml", "Index: 18\nPre:\n  Do:\n    - require: {player: {status: {any_bits: 0x01}}}\n    - consume\n"
                         "    - set: {status: {poison: false}}\n    - sound: 0x5A\n    - succeed\n"},
        {"Item036.yaml", "Index: 36\nPre:\n  Do:\n    - consume\n    - succeed\n"},
        {"Item041.yaml", "Index: 41\nPre:\n  Do:\n    - require: {flags: {clear: [0x1CF]}}\n    - set_flag: 0x1CF\n"
                         "    - drain_health_for_gold: {step: 0x100, gold: 10, floor: 0xFF, sound: 0x69, wait: 11}\n    - succeed\n"},
        {"Item027.yaml", "Index: 27\nPre:\n  Do:\n    - require: [{room: Room758}, {player: {y: {max: 0x11}}}]\n    - succeed: post\n"
                         "Post:\n  Do:\n    - set_flag: 0x0B8\n"},
        {"Item032.yaml", "Index: 32\nPre:\n  Do:\n    - consume\n    - succeed: post\nPost:\n  Do:\n    - fade: {out: dark}\n"},
    });
    // EkeEke: the heal (half the maximum, at least $A00), one fewer, the sound; ConsumeItem's frames
    {
        auto state = MakeState();
        state->inventory.SetQuantity(0, 3);
        FakeWorld world;
        ItemUseMenu use(program, 0);
        CHECK(!use.GetExtraText());
        const int frames = RunMenu(use, *state, world);
        // ConsumeItem: CheckAndConsumeItem's frame and ClearInventoryWindow's (the m68k oracle's count)
        CHECK_EQ(frames, 2);
        CHECK(use.GetResult() == UseResult::SUCCESS && !use.PostArmed());
        CHECK_EQ(state->health, 0x0300 + 0x0A00);
        CHECK_EQ(state->inventory.Quantity(0), 2);
        CHECK(world.sounds == std::vector<int>{0x5A});
        CHECK_EQ(state->transient.item_being_used, 0);
        // At a bigger maximum, half of it, capped at the maximum
        state->max_health = 0x3000;
        state->health = 0x2000;
        ItemUseMenu again(program, 0);
        RunMenu(again, *state, world);
        CHECK_EQ(state->health, 0x3000);
    }
    // Detox Grass not poisoned: Nothing happened ($16), answered, then failure; nothing consumed
    {
        auto state = MakeState();
        state->inventory.SetQuantity(18, 1);
        FakeWorld world;
        ItemUseMenu use(program, 18);
        std::vector<std::string> texts;
        CHECK_EQ(RunMenu(use, *state, world, &texts), 0);
        CHECK(use.GetResult() == UseResult::FAILURE && texts == std::vector<std::string>{"22"});
        CHECK_EQ(state->inventory.Quantity(18), 1);
        CHECK_EQ(state->transient.item_being_used, 18);
        // Poisoned: cured (and the other ailments kept)
        state->status = 0x0B;
        ItemUseMenu cure(program, 18);
        texts.clear();
        RunMenu(cure, *state, world, &texts);
        CHECK(cure.GetResult() == UseResult::SUCCESS && texts.empty());
        CHECK_EQ(state->status, 0x0A);
        CHECK_EQ(state->inventory.Quantity(18), 0);
    }
    // No handler (the Casino Ticket): Nothing happened, g_ItemBeingUsed set
    {
        auto state = MakeState();
        FakeWorld world;
        ItemUseMenu use(program, 22);
        std::vector<std::string> texts;
        RunMenu(use, *state, world, &texts);
        CHECK(use.GetResult() == UseResult::NO_HANDLER && texts == std::vector<std::string>{"22"});
        CHECK_EQ(state->transient.item_being_used, 22);
    }
    // The Spell Book: its extra text; B held as it's answered skips UseItem (not consumed)
    {
        auto state = MakeState();
        state->inventory.SetQuantity(36, 1);
        FakeWorld world;
        ItemUseMenu use(program, 36);
        CHECK(use.GetExtraText() == uint16_t{0x1B});
        use.Skip(true);
        CHECK_EQ(RunMenu(use, *state, world), 0);
        CHECK(use.GetResult() == UseResult::SKIPPED);
        CHECK_EQ(state->inventory.Quantity(36), 1);
        CHECK_EQ(state->transient.item_being_used, 0);
        ItemUseMenu used(program, 36);
        used.Skip(false);
        RunMenu(used, *state, world);
        CHECK(used.GetResult() == UseResult::SUCCESS);
        CHECK_EQ(state->inventory.Quantity(36), 0);
    }
    // The Oracle Stone's percentage: (visited + 3) * 100 / 642, at most 100
    {
        auto state = MakeState();
        ItemUseMenu use(program, 0x30);
        CHECK(use.GetExtraText() == uint16_t{0x19});
        CHECK_EQ(use.GetExploredPercent(*state), 0);
        // The step to 1%: 3 rooms (600 / 642) and 4 (700 / 642)
        for (uint16_t room = 0; room < 3; ++room)
        {
            state->rooms_visited.Set(room);
        }
        CHECK_EQ(use.GetExploredPercent(*state), 0);
        state->rooms_visited.Set(3);
        CHECK_EQ(use.GetExploredPercent(*state), 1);
        for (uint16_t room = 0; room < 100; ++room)
        {
            state->rooms_visited.Set(room);
        }
        CHECK_EQ(use.GetExploredPercent(*state), 103 * 100 / 642);
        for (uint16_t room = 0; room < 0x320; ++room)
        {
            state->rooms_visited.Set(room);
        }
        CHECK_EQ(use.GetExploredPercent(*state), 100);
    }
    // The Pawn Ticket at 4.5 hearts: four steps of a heart for 10 gold, 11 frames each, $80 left
    {
        auto state = MakeState();
        state->health = 0x0480;
        state->gold = 5;
        FakeWorld world;
        ItemUseMenu use(program, 41);
        CHECK_EQ(RunMenu(use, *state, world), 44);
        CHECK_EQ(state->health, 0x80);
        CHECK_EQ(state->gold, 45);
        CHECK(world.sounds == std::vector<int>({0x69, 0x69, 0x69, 0x69}));
        CHECK(state->flags.IsSet(0x1CF));
        // Exactly 4 hearts: the last step leaves $FF (the floor), not 0
        state->flags.Clear(0x1CF);
        state->health = 0x0400;
        ItemUseMenu again(program, 41);
        RunMenu(again, *state, world);
        CHECK_EQ(state->health, 0xFF);
    }
    // Garlic: armed only where it works
    {
        auto state = MakeState();
        FakeWorld world;
        world.room = 758;
        world.y = 0x12;
        ItemUseMenu far(program, 27);
        RunMenu(far, *state, world);
        CHECK(far.GetResult() == UseResult::FAILURE && !far.PostArmed());
        world.y = 0x11;
        ItemUseMenu near(program, 27);
        RunMenu(near, *state, world);
        CHECK(near.GetResult() == UseResult::POST && near.PostArmed());
        CHECK_EQ(state->transient.item_being_used, 0x80 | 27);
    }
    // An item needing what isn't built (here a post-use's fade, the Einstein Whistle's): refused
    // whole, its Pre's consume never run, the placeholder shown, nothing armed
    {
        auto state = MakeState();
        state->inventory.SetQuantity(32, 1);
        CHECK(items::FindMissing(*program->Find(32), program->data->module, program->capabilities) == items::Capability::CUTSCENE_ROOM_LOAD);
        CHECK(!items::FindMissing(*program->Find(32)->pre, program->data->module, program->capabilities));
        FakeWorld world;
        ItemUseMenu use(program, 32);
        std::vector<std::string> texts;
        RunMenu(use, *state, world, &texts);
        CHECK(use.GetResult() == UseResult::UNSUPPORTED && !use.PostArmed());
        CHECK(texts.size() == 1 && texts[0] == "Item 32 can't be used yet: needs cutscene room loads");
        CHECK_EQ(state->inventory.Quantity(32), 1);
        CHECK_EQ(state->transient.item_being_used, 32);
        // Logged once a session (the program's), however often it's chosen
        auto logged = std::make_shared<items::ItemUseProgram>(*program);
        logged->logged = {}; // (a fresh session's)
        std::vector<std::string> log;
        logged->log = [&log](const std::string& line) { log.push_back(line); };
        for (int n = 0; n < 3; ++n)
        {
            ItemUseMenu chosen(logged, 32);
            RunMenu(chosen, *state, world);
            CHECK(chosen.GetResult() == UseResult::UNSUPPORTED);
        }
        CHECK(log.size() == 1 && log[0] == "Item 32 can't be used yet: needs cutscene room loads");
        // With the capability, it runs
        auto full = std::make_shared<items::ItemUseProgram>(*program);
        full->capabilities.set();
        ItemUseMenu runs(full, 32);
        RunMenu(runs, *state, world);
        CHECK(runs.GetResult() == UseResult::POST);
        CHECK_EQ(state->inventory.Quantity(32), 0);
    }
}

RoomGraphics MakeRoom()
{
    RoomGraphics room;
    room.info.index = room.info.original = 433;
    room.map.heightmap_width = room.map.heightmap_height = 9;
    room.map.heightmap.assign(81, 8);
    room.map.width = room.map.height = 9;
    room.map.foreground.assign(81, 0);
    room.map.background.assign(81, 0);
    for (uint8_t trigger : {0, 1})
    {
        RoomTileSwap swap;
        swap.trigger = trigger;
        room.tile_swaps.push_back(swap);
    }
    return room;
}

PhysicsRules MakePhysics()
{
    PhysicsRules physics;
    physics.player_size = 8;
    physics.player_height = 31;
    physics.fall_steps = {1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 6, 7, 8};
    physics.flat_top_sprite = 28;
    return physics;
}

// The menu's close with the Idol Stone's post-use pass armed: the fade in, LoadMagicSwordGfx (a
// frame, two with a sword), then the pass on frozen frames (its sound and first swap, 31 frames, the
// second swap and the flag), and the rest of the frame in the frame it ends in
void CheckPostUse()
{
    const auto program = MakeProgram({
        {"Item049.yaml", "Index: 49\nPre:\n  Do:\n    - succeed: post\nPost:\n  Do:\n    - sound: 0x59\n    - tile_swap: 0\n"
                         "    - wait: 31\n    - tile_swap: 1\n    - set_flag: 0x006\n"},
    });
    for (const bool sword : {false, true})
    {
        for (const bool armed : {false, true})
        {
            auto state = MakeState();
            if (sword)
            {
                state->equipped[GameState::SWORD] = uint16_t{0x10};
            }
            RoomSession session([](uint16_t) { return MakeRoom(); }, MakePhysics(), MakeInputPlayback(), RoomMusic{}, {}, state);
            session.SetItemUse(program);
            session.Enter(MakeRoom(), EntityPosition{4, 4});
            session.OnTick(Joypad{});
            session.OnTick(Joypad{.start = true});
            while (!session.InMenu())
            {
                session.OnTick(Joypad{});
            }
            state->transient.item_being_used = static_cast<uint8_t>(armed ? 0x80 | 49 : 49);
            session.CloseMenu(armed);
            session.OnTick(Joypad{}); // the menu's step ends (the reload)
            for (int i = 0; i < RoomSession::FADE_FRAMES; ++i)
            {
                session.OnTick(Joypad{});
                CHECK(session.GetEvents().sounds.empty());
            }
            for (int i = 0; i < (sword ? 2 : 1); ++i)
            {
                CHECK(session.IsBusy() && !session.InItemPostUse());
                session.OnTick(Joypad{});
                CHECK_EQ(session.GetDarkness(), 0);
            }
            if (!armed)
            {
                CHECK(!session.IsBusy());
                continue;
            }
            CHECK(session.InItemPostUse());
            session.OnTick(Joypad{});
            CHECK(session.GetEvents().sounds == std::vector<uint8_t>{0x59});
            CHECK(session.GetEvents().tile_swaps == std::vector<uint8_t>{0});
            CHECK(session.IsBusy() && !state->flags.IsSet(6));
            CHECK(session.DescribeItemUse() == "Item049 Post step 3/5 wait");
            for (int i = 1; i < 31; ++i)
            {
                session.OnTick(Joypad{});
                CHECK(session.InItemPostUse() && session.GetEvents().tile_swaps.empty());
            }
            const uint16_t frames = session.GetFrameCounter();
            session.OnTick(Joypad{.b = true});
            CHECK(session.GetEvents().tile_swaps == std::vector<uint8_t>{1});
            CHECK(state->flags.IsSet(6));
            // Over, and the rest of the frame ran in it (its buttons none)
            CHECK(!session.IsBusy() && !session.InItemPostUse());
            CHECK_EQ(static_cast<uint16_t>(session.GetFrameCounter() - frames), 1);
            CHECK(!session.GetPlayer().GetState().jumped);
        }
    }
}

// (Lua API 5) An item's passes in Lua, the item.* table, game.add_health, and the observe-only
// hooks, on a session's host; a faulting pass undone and disabled
void CheckLua()
{
    auto library = std::make_shared<script::ScriptLibrary>();
    library->api = 5;
    library->limits.instructions = 100000;
    library->limits.load = 100000;
    library->limits.dispatch = std::nullopt;
    library->limits.items[54] = 500; // Its own budget (limits.items), the others' limits.instructions
    library->modules = {{"main", "lua/main.lua", ""}};
    library->modules[0].text = "local codes = item\n"
                               "events.on('item_use', function(id, result) if id == 52 and result == codes.POST then set_flag(0x101) end end)\n"
                               "events.on('item_post_use', function(id) if id == 52 then set_flag(0x102) end end)\n"
                               "events.on('frame', function() if flag(0x100) then set_flag(0x103) end end)\n";
    const auto program = MakeProgram({
        {"Item052.yaml", "Index: 52\nPre:\n  Lua: |\n    if game.health >= game.max_health then return item.fail() end\n"
                         "    game.add_health(0x200)\n    item.consume()\n    item.message(90)\n    item.say('Elixir!')\n"
                         "    sound(0x5A)\n    item.succeed{post = true}\nPost:\n  Lua: |\n    set_flag(0x100)\n"},
        {"Item053.yaml", "Index: 53\nPre:\n  Lua: |\n    game.add_health(0x100)\n    error('boom')\n"},
        {"Item054.yaml", "Index: 54\nPre:\n  Lua: |\n    game.add_health(0x100)\n    for i = 1, 1000 do end\n    item.succeed()\n"},
        {"Item055.yaml", "Index: 55\nPre:\n  Lua: |\n    for i = 1, 1000 do end\n    item.succeed()\n"},
    });
    auto state = MakeState();
    state->inventory.SetQuantity(52, 2);
    state->inventory.SetQuantity(53, 1);
    state->inventory.SetQuantity(54, 1);
    state->inventory.SetQuantity(55, 1);
    RoomEntities::Data data;
    data.scripts = library;
    std::vector<std::string> log;
    data.log = [&log](const std::string& line) { log.push_back(line); };
    program->log = data.log;
    RoomSession session([](uint16_t) { return MakeRoom(); }, MakePhysics(), MakeInputPlayback(), RoomMusic{}, data, state);
    session.SetItemUse(program);
    session.Enter(MakeRoom(), EntityPosition{4, 4});
    session.OnTick(Joypad{});
    const auto run = [&](uint8_t item, std::vector<std::string>* texts, int* frames)
    {
        ItemUseMenu use(program, item);
        use.SetLua(session.MakeItemLua());
        GameRandom& random = session.GetRandom();
        for (int guard = 0; guard < 1000; ++guard)
        {
            const auto status = use.Tick(*state, session.GetItemWorld(), random);
            if (status == ItemUseMenu::Status::DONE)
            {
                break;
            }
            if (status == ItemUseMenu::Status::TEXT)
            {
                texts->push_back(use.GetTextString() ? std::to_string(*use.GetTextString()) : use.GetTextLiteral());
                use.TextDone();
                continue;
            }
            ++*frames;
        }
        session.DispatchItemUse(item, use.GetResult());
        return use.GetResult();
    };
    std::vector<std::string> texts;
    int frames = 0;
    CHECK(run(52, &texts, &frames) == UseResult::POST);
    CHECK_EQ(state->health, 0x0500);
    CHECK_EQ(state->inventory.Quantity(52), 1);
    CHECK(texts == std::vector<std::string>({"90", "Elixir!"}));
    CHECK_EQ(frames, 2);
    CHECK_EQ(state->transient.item_being_used, 0x80 | 52);
    CHECK(state->flags.IsSet(0x101));
    // Its post-use pass in the menu's close, then item_post_use
    session.OnTick(Joypad{.start = true});
    while (!session.InMenu())
    {
        session.OnTick(Joypad{});
    }
    session.CloseMenu(true);
    for (int i = 0; i < 40 && (session.IsBusy() || !state->flags.IsSet(0x100)); ++i)
    {
        session.OnTick(Joypad{});
    }
    CHECK(state->flags.IsSet(0x100) && state->flags.IsSet(0x102) && !session.IsBusy());
    // The rest of the frame (its frame hook) in the tick the pass ended in
    CHECK(state->flags.IsSet(0x103));
    // At full health it fails: Nothing happened, nothing consumed
    state->health = state->max_health;
    texts.clear();
    CHECK(run(52, &texts, &frames) == UseResult::FAILURE);
    CHECK(texts == std::vector<std::string>{"22"});
    CHECK_EQ(state->inventory.Quantity(52), 1);
    // A pass that raises: its writes undone, logged, then disabled for the session
    state->health = 0x0300;
    texts.clear();
    CHECK(run(53, &texts, &frames) == UseResult::FAULT);
    CHECK_EQ(state->health, 0x0300);
    CHECK(texts.empty());
    CHECK(std::any_of(log.begin(), log.end(), [](const std::string& line) { return line.find("boom") != std::string::npos; }));
    CHECK(run(53, &texts, &frames) == UseResult::UNSUPPORTED);
    CHECK(texts.size() == 1 && texts[0] == "Item 53 can't be used: its Lua pass failed");
    // An item's own budget (limits.items.54): past it, the pass is stopped and undone, named; the
    // same loop under limits.instructions runs
    texts.clear();
    CHECK(run(54, &texts, &frames) == UseResult::FAULT);
    CHECK_EQ(state->health, 0x0300);
    CHECK(std::any_of(log.begin(), log.end(), [](const std::string& line) { return line.find("limits.items.54") != std::string::npos; }));
    CHECK(run(55, &texts, &frames) == UseResult::SUCCESS);
}

} // namespace

// inflict (CB5): AddStatusEffect through the world, the engine's status effects built; the curse
// (bit 3, or a local's mask that reaches it: the Death Statue's roll & 3) runs now the church's
// cure is built (CB5b), and is refused by an engine without it
void CheckInflict()
{
    const auto program = MakeProgram({
        {"Item060.yaml", "Index: 60\nPre:\n  Do:\n    - inflict: paralysis\n    - succeed\n"},
        {"Item061.yaml", "Index: 61\nPre:\n  Do:\n    - let: {roll: 7}\n    - inflict: {local: roll, mask: 2}\n    - succeed\n"},
        {"Item062.yaml", "Index: 62\nPre:\n  Do:\n    - inflict: curse\n    - succeed\n"},
        {"Item044.yaml", "Index: 44\nPre:\n  Do:\n    - let: {roll: {random: 20}}\n    - if: {local: roll, max: 7}\n      then:\n"
                         "        - inflict: {local: roll, mask: 3}\n    - consume\n    - succeed\n"},
    });
    CHECK(!items::FindMissing(*program->Find(60), program->data->module, program->capabilities));
    CHECK(!items::FindMissing(*program->Find(61), program->data->module, program->capabilities));
    CHECK(!items::FindMissing(*program->Find(62), program->data->module, program->capabilities));
    CHECK(!items::FindMissing(*program->Find(44), program->data->module, program->capabilities));
    CHECK(program->capabilities.test(static_cast<std::size_t>(items::Capability::CHURCH_CURE)));
    items::Capabilities without = program->capabilities;
    without.reset(static_cast<std::size_t>(items::Capability::CHURCH_CURE));
    CHECK(items::FindMissing(*program->Find(62), program->data->module, without) == items::Capability::CHURCH_CURE);
    CHECK(items::FindMissing(*program->Find(44), program->data->module, without) == items::Capability::CHURCH_CURE);
    {
        auto state = MakeState();
        state->inventory.SetQuantity(60, 1);
        FakeWorld world;
        ItemUseMenu use(program, 60);
        RunMenu(use, *state, world);
        CHECK(use.GetResult() == UseResult::SUCCESS);
        CHECK(world.inflicted == std::vector<int>{2});
    }
    {
        // A local masked: 7 & 2, paralysis
        auto state = MakeState();
        FakeWorld world;
        ItemUseMenu use(program, 61);
        RunMenu(use, *state, world);
        CHECK(world.inflicted == std::vector<int>{2});
    }
    {
        // A world that runs no status effects (Inflict's false): the use goes on, logged
        auto state = MakeState();
        FakeWorld world;
        world.no_status = true;
        ItemUseMenu use(program, 60);
        RunMenu(use, *state, world);
        CHECK(use.GetResult() == UseResult::SUCCESS);
        CHECK(world.inflicted == std::vector<int>{2});
    }
    {
        auto state = MakeState();
        state->inventory.SetQuantity(44, 1);
        FakeWorld world;
        ItemUseMenu use(program, 44);
        std::vector<std::string> texts;
        RunMenu(use, *state, world, &texts);
        // (CB5b: the church's cure runs, so the Death Statue does: its roll, then consumed)
        CHECK(use.GetResult() == UseResult::SUCCESS);
        CHECK_EQ(state->inventory.Quantity(44), 0);
        CHECK(texts.empty() || texts[0].find("can't be used yet") == std::string::npos);
    }
}

// The Key (ItemUseKey, itemuse2.asm:266-284; PostUseKey, itempostuse.asm:100-121), as the archive
// writes it (items/use/Item050.yaml): built (no placeholder); the Pre by the ground type (below
// $1A: Nothing happened, kept; $1A-$1C: spent, no door asked; $26/$27: spent if CheckUnlockDoor
// says so; the rest: Nothing happened); the Post's sound, then the sprite door ($26/$27, no ground
// refresh: _pukScripted) or the tile-swap door with the id from the ground type less the step's base
// (subi.b, lsl.b #3, addq.b #8, a byte) and then the ground refresh
void CheckKey()
{
    const char* key = R"(Index: 50
Pre:
  Do:
    - require: {player: {ground_type: {min: 0x1A}}}
    - if: {player: {ground_type: {min: 0x1D}}}
      then:
        - require: [{player: {ground_type: {one_of: [0x26, 0x27]}}}, {locked_door: unlockable}]
    - consume
    - succeed: post
Post:
  Do:
    - sound: 0x58
    - if: {player: {ground_type: {one_of: [0x26, 0x27]}}}
      then:
        - unlock_door: sprite
      else:
        - unlock_door: {tileswap: player.ground_type-26}
        - set: {player: {ground_height: from_heightmap}}
)";
    const auto program = MakeProgram({{"Item050.yaml", key}});
    const IU::Entry& entry = *program->Find(50);
    CHECK(program->capabilities.test(static_cast<std::size_t>(items::Capability::DOOR_UNLOCK)));
    CHECK(!items::FindMissing(entry, program->data->module, items::EngineCapabilities()));
    for (int ground = 0; ground < 0x40; ++ground)
    {
        for (const bool unlockable : {false, true})
        {
            auto state = MakeState();
            state->inventory.SetQuantity(50, 2);
            FakeWorld world;
            world.ground_type = ground;
            world.unlockable = unlockable;
            ItemUseMenu use(program, 50);
            std::vector<std::string> texts;
            RunMenu(use, *state, world, &texts);
            const bool swap_door = ground >= 0x1A && ground <= 0x1C;
            const bool sprite_door = ground == 0x26 || ground == 0x27;
            const bool opens = swap_door || (sprite_door && unlockable);
            const std::string what = "the Key on ground $" + std::to_string(ground) + (unlockable ? ", unlockable" : "");
            CHECK_MSG(use.GetResult() == (opens ? UseResult::POST : UseResult::FAILURE), what + ": the result");
            CHECK_MSG(use.PostArmed() == opens, what + ": the post-use armed");
            CHECK_MSG(state->inventory.Quantity(50) == (opens ? 1 : 2), what + ": the Key spent or kept");
            CHECK_MSG(texts == (opens ? std::vector<std::string>{} : std::vector<std::string>{"22"}), what + ": Nothing happened or no text");
            // CheckUnlockDoor asked only on the sprite doors' floors; the Pre opens nothing
            CHECK_MSG(sprite_door || world.unlockable_asked == 0, what + ": CheckUnlockDoor not asked");
            CHECK_MSG(!sprite_door || world.unlockable_asked == 1, what + ": CheckUnlockDoor asked once");
            CHECK_MSG(world.doors.empty() && world.sounds.empty(), what + ": the Pre opens nothing, plays nothing");
            // The Post (run for any ground type, as the oracle's RunItemPostUse is)
            ItemPass post(*entry.post, IU::Context::POST, program->data->module, 50);
            GameRandom random;
            int frames = 0;
            while (post.Run(*state, world, random) != ItemPass::Status::DONE && frames < 100)
            {
                ++frames;
            }
            CHECK_MSG(frames == 0, what + ": the Post waits for nothing");
            CHECK_MSG(world.sounds == std::vector<int>{0x58}, what + ": SND_DoorLock first");
            const std::vector<std::string> expected =
                sprite_door ? std::vector<std::string>{"sprite"}
                            : std::vector<std::string>{"tileswap " + std::to_string(GameRules::LockedDoorSwapId(static_cast<uint8_t>(ground), 0x1A)),
                                                       "ground"};
            CHECK_MSG(world.doors == expected, what + ": the Post's door calls");
        }
    }
    // The ids of the three tile-swap floors and of two others (a byte: bit 7, or bits & $78 never has)
    CHECK_EQ(GameRules::LockedDoorSwapId(0x1A, 0x1A), 0x08);
    CHECK_EQ(GameRules::LockedDoorSwapId(0x1B, 0x1A), 0x10);
    CHECK_EQ(GameRules::LockedDoorSwapId(0x1C, 0x1A), 0x18);
    CHECK_EQ(GameRules::LockedDoorSwapId(0x19, 0x1A), 0x00);
    CHECK_EQ(GameRules::LockedDoorSwapId(0x2A, 0x1A), 0x88);
    // The base is the step's (the data's subi operand), not the engine's
    {
        const auto other = MakeProgram({{"Item050.yaml", "Index: 50\nPre:\n  Do:\n    - succeed: post\nPost:\n  Do:\n    - unlock_door: {tileswap: player.ground_type-20}\n"}});
        auto state = MakeState();
        FakeWorld world;
        world.ground_type = 0x1A;
        ItemPass post(*other->Find(50)->post, IU::Context::POST, other->data->module, 50);
        GameRandom random;
        while (post.Run(*state, world, random) != ItemPass::Status::DONE)
        {
        }
        CHECK(world.doors == std::vector<std::string>{"tileswap 56"});
    }
}

// The menu's world (InventoryMenu::TickUse's): every ItemWorld call forwarded to the room's world,
// the sounds the menu's. The Death Statue's roll (an inflict of a local masked) from the menu
// reaches the room's status effects, and its sound is the menu's, none the room's; a ring's ward
// (no sound) plays none.
void CheckMenuWorld()
{
    FakeWorld room;
    room.room = 77;
    room.x = 12;
    room.y = 34;
    std::vector<int> menu_sounds;
    items::MenuWorld world(room, menu_sounds);
    CHECK_EQ(world.GetRoom(), 77);
    CHECK_EQ(world.GetPlayer(IU::PlayerField::X), 12);
    CHECK_EQ(world.GetPlayer(IU::PlayerField::Y), 34);
    CHECK(!world.AnyHostileEnemies() && !world.LifeStockNearby(62, 15));
    room.hostile = room.life_stock = true;
    CHECK(world.AnyHostileEnemies() && world.LifeStockNearby(62, 15));
    CHECK(world.TileSwap(3) && room.swaps == std::vector<int>{3});
    // The doors
    CHECK(!world.LockedDoorUnlockable() && room.unlockable_asked == 1);
    room.unlockable = true;
    CHECK(world.LockedDoorUnlockable() && room.unlockable_asked == 2);
    world.UnlockDoorSprite();
    world.UnlockDoorTileSwap(16);
    world.RefreshPlayerGround();
    CHECK(room.doors == std::vector<std::string>({"sprite", "tileswap 16", "ground"}));
    world.PlaySound(0x58);
    CHECK(menu_sounds == std::vector<int>{0x58} && room.sounds.empty());
    menu_sounds.clear();

    const auto program = MakeProgram({
        {"Item044.yaml", "Index: 44\nPre:\n  Do:\n    - let: {roll: 6}\n    - if: {local: roll, max: 7}\n      then:\n"
                         "        - inflict: {local: roll, mask: 3}\n    - consume\n    - succeed\n"},
    });
    {
        auto state = MakeState();
        state->inventory.SetQuantity(44, 1);
        room.inflict_sound = 0x7A;
        ItemUseMenu use(program, 44);
        RunMenu(use, *state, world);
        CHECK(use.GetResult() == UseResult::SUCCESS);
        CHECK(room.inflicted == std::vector<int>{2}); // 6 & 3: paralysis
        CHECK(menu_sounds == std::vector<int>{0x7A});
        CHECK(room.sounds.empty());
        CHECK_EQ(state->inventory.Quantity(44), 0);
    }
    {
        // Warded off by the ring worn: the inflict runs, no sound
        auto state = MakeState();
        state->inventory.SetQuantity(44, 1);
        room.inflicted.clear();
        room.inflict_sound.reset();
        menu_sounds.clear();
        ItemUseMenu use(program, 44);
        RunMenu(use, *state, world);
        CHECK(room.inflicted == std::vector<int>{2});
        CHECK(menu_sounds.empty() && room.sounds.empty());
    }
}

int main()
{
    CheckMenuUses();
    CheckKey();
    CheckInflict();
    CheckMenuWorld();
    CheckPostUse();
    CheckLua();
    std::printf("%d checks passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
