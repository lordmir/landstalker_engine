// tests/items/ItemUseRunner.cpp: the engine's item use (src/items/ItemUseRunner.h) on hand-written
// item files (the archive's text, read by liblandstalker's ItemUse), and its place in the menu's
// close (RoomSession: FADE_IN, LoadMagicSwordGfx's frames, ITEM_POST_USE, then the rest of the frame).
// What each pass does against the game's own code is the oracle's (ItemUseOracle.cpp); here the
// runner's own rules: the frames its waits and ConsumeItem take, the texts and their answers, the
// default (no handler), the placeholder (an item needing what isn't built, refused whole, nothing
// done), the B-skip, and the post-use pass's frames; the Key's passes over a world's doors; the
// Short Cake's Post over a world's cutscene dialogue (the tests' double: the roll, the flush frame,
// the box's frames on each frame's pad, then the effects); the Einstein Whistle's Post over a world's
// room loads (its calls in order, each on its frame); the Bell's chime (CheckBell); and the menu's world (items::MenuWorld), which
// forwards every call to the room's (the doors', the cutscene dialogue and the room loads included)
// but plays the sounds as the menu's, an ailment's included.
// Needs no ROM or archive.
#include "collision/Check.h"
#include "collision/PlaybackFixture.h"
#include "cutscenes/FixedCutsceneDialogue.h"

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
    mutable std::pair<int, int> looked_for; // LifeStockNearby's item and slots
    bool LifeStockNearby(uint8_t item, int slots) const override
    {
        looked_for = {item, slots};
        return life_stock;
    }
    std::optional<uint16_t> lantern; // the room's Lantern flag (none: not a room it lights)
    std::optional<uint16_t> LanternFlag() const override { return lantern; }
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
    // The cutscene dialogue (none: the world has none)
    cutscene::CutsceneDialogue* dialogue = nullptr;
    cutscene::CutsceneDialogue* CutsceneDialogue() override { return dialogue; }
    // The room loads (none: the world has none)
    items::ItemRoomLoads* loads = nullptr;
    items::ItemRoomLoads* RoomLoads() override { return loads; }
};

// The tests' dialogue double (K frames, then over with no frame), with the pads its Ticks were given
class PadDialogue : public cutscene_test::FixedCutsceneDialogue
{
public:
    using FixedCutsceneDialogue::FixedCutsceneDialogue;
    std::vector<Joypad> pads;
    bool Tick(const Joypad& pad) override
    {
        pads.push_back(pad);
        return FixedCutsceneDialogue::Tick(pad);
    }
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
        {"Item026.yaml", "Index: 26\nPre:\n  Do:\n    - consume\n    - require: {lantern: unlit}\n    - light_room\n    - succeed\n"},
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
    // The Lantern (ItemUseLantern, its consume the next case's): CheckIfRoomIsLit's three outcomes. The
    // room's flag clear: set, and success; set already, or a room it doesn't light: Nothing happened
    {
        CHECK(!items::FindMissing(*program->Find(26), program->data->module, program->capabilities));
        auto state = MakeState();
        state->inventory.SetQuantity(26, 1);
        FakeWorld world;
        const auto use_lantern = [&](std::optional<uint16_t> flag, UseResult result, std::vector<std::string> shown)
        {
            world.lantern = flag;
            const FlagSet before = state->flags;
            ItemUseMenu use(MakeProgram({{"Item026.yaml", "Index: 26\nPre:\n  Do:\n    - require: {lantern: unlit}\n    - light_room\n    - succeed\n"}}), 26);
            std::vector<std::string> texts;
            CHECK_EQ(RunMenu(use, *state, world, &texts), 0);
            CHECK(use.GetResult() == result && texts == shown && !use.PostArmed());
            int changed = 0;
            for (uint16_t f = 0; f < 0x200; ++f)
            {
                changed += state->flags.IsSet(f) != before.IsSet(f);
            }
            CHECK_EQ(changed, result == UseResult::SUCCESS ? 1 : 0);
            CHECK_EQ(state->inventory.Quantity(26), 1);
            CHECK(world.sounds.empty() && world.swaps.empty());
        };
        use_lantern(uint16_t{496}, UseResult::SUCCESS, {});
        CHECK(state->flags.IsSet(496));
        use_lantern(uint16_t{496}, UseResult::FAILURE, {"22"});
        use_lantern(std::nullopt, UseResult::FAILURE, {"22"});
        // Another room's flag is its own
        use_lantern(uint16_t{507}, UseResult::SUCCESS, {});
        CHECK(state->flags.IsSet(507) && state->flags.IsSet(496));
    }
    // An item needing what the host doesn't have (here the Lantern's palette, withheld): refused whole,
    // the consume before it never run, the placeholder shown, nothing armed
    {
        auto state = MakeState();
        state->inventory.SetQuantity(26, 1);
        auto withheld = std::make_shared<items::ItemUseProgram>(*program);
        withheld->capabilities.reset(static_cast<std::size_t>(items::Capability::LANTERN_PALETTE));
        CHECK(items::FindMissing(*withheld->Find(26), withheld->data->module, withheld->capabilities) == items::Capability::LANTERN_PALETTE);
        FakeWorld world;
        world.lantern = uint16_t{496};
        ItemUseMenu use(withheld, 26);
        std::vector<std::string> texts;
        RunMenu(use, *state, world, &texts);
        CHECK(use.GetResult() == UseResult::UNSUPPORTED && !use.PostArmed());
        CHECK(texts.size() == 1 && texts[0] == "Item 26 can't be used yet: needs the lantern's palette");
        CHECK_EQ(state->inventory.Quantity(26), 1);
        CHECK(!state->flags.IsSet(496));
        CHECK_EQ(state->transient.item_being_used, 26);
        // Logged once a session (the program's), however often it's chosen
        auto logged = std::make_shared<items::ItemUseProgram>(*withheld);
        logged->logged = {}; // (a fresh session's)
        std::vector<std::string> log;
        logged->log = [&log](const std::string& line) { log.push_back(line); };
        for (int n = 0; n < 3; ++n)
        {
            ItemUseMenu chosen(logged, 26);
            RunMenu(chosen, *state, world);
            CHECK(chosen.GetResult() == UseResult::UNSUPPORTED);
        }
        CHECK(log.size() == 1 && log[0] == "Item 26 can't be used yet: needs the lantern's palette");
        // With the capability, it runs, its consume too
        ItemUseMenu runs(program, 26);
        RunMenu(runs, *state, world);
        CHECK(runs.GetResult() == UseResult::SUCCESS && state->flags.IsSet(496));
        CHECK_EQ(state->inventory.Quantity(26), 0);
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
            session.OnTick(Joypad{}); // the menu's step ends (the reload, then its frames in black)
            for (int i = 0; i < session.GetReloadFrames() + RoomSession::FADE_FRAMES; ++i)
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
    for (int i = 0; i < session.GetReloadFrames() + 40 && (session.IsBusy() || !state->flags.IsSet(0x100)); ++i)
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
            while (post.Run(*state, world, random, Joypad{}) != ItemPass::Status::DONE && frames < 100)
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
        while (post.Run(*state, world, random, Joypad{}) != ItemPass::Status::DONE)
        {
        }
        CHECK(world.doors == std::vector<std::string>{"tileswap 56"});
    }
}

// The Short Cake (PostUseShortcake, itempostuse.asm:127-159) as the archive writes it
// (items/use/Item054.yaml): it needs the cutscene dialogue (CUTSCENE_DIALOGUE, which the program's
// maker sets with the archive's dialogue scripts, not EngineCapabilities). Its Post: the roll
// (GenerateRandomNumber(2)) first, then the dialogue step's flush frame (j_FlushDMACopyQueue), then
// the world's cutscene dialogue ($152 for 0, else $153, with the item for the hook) on the pad given
// each frame, K frames, the pass going on in the frame of the box's last (so 1 + K frames in all),
// and only then the effects. A dialogue whose Result has an error faults the pass, nothing after it
// done; a world with no cutscene dialogue faults it too.
void CheckShortCake()
{
    const char* cake = R"(Index: 54
Pre:
  Do:
    - consume
    - succeed: post
Post:
  Do:
    - let: {roll: {random: 2}}
    - if: {local: roll, mask: 0xFF, eq: 0}
      then:
        - dialogue: 0x152
        - set: {player: {health: 0xFF}}
        - set_item: {item: 0x00, count: 0}
      else:
        - dialogue: 0x153
        - set_item: {item: 0x00, count: 9}
        - health: {add: 0xFFFF}
)";
    const auto program = MakeProgram({{"Item054.yaml", cake}});
    const IU::Entry& entry = *program->Find(54);
    const IU::Module& module = program->data->module;
    // Refused without the cutscene dialogue (the menu's placeholder, nothing consumed), run with it
    CHECK(!program->capabilities.test(static_cast<std::size_t>(items::Capability::CUTSCENE_DIALOGUE)));
    CHECK(items::FindMissing(entry, module, items::EngineCapabilities()) == items::Capability::CUTSCENE_DIALOGUE);
    items::Capabilities with = items::EngineCapabilities();
    with.set(static_cast<std::size_t>(items::Capability::CUTSCENE_DIALOGUE));
    CHECK(!items::FindMissing(entry, module, with));
    {
        auto state = MakeState();
        state->inventory.SetQuantity(54, 1);
        FakeWorld world;
        std::vector<std::string> texts;
        ItemUseMenu refused(program, 54);
        RunMenu(refused, *state, world, &texts);
        CHECK(refused.GetResult() == UseResult::UNSUPPORTED && !refused.PostArmed());
        CHECK(texts.size() == 1 && texts[0] == "Item 54 can't be used yet: needs cutscene dialogue");
        CHECK_EQ(state->inventory.Quantity(54), 1);
        auto full = std::make_shared<items::ItemUseProgram>(*program);
        full->capabilities = with;
        ItemUseMenu runs(full, 54);
        CHECK_EQ(RunMenu(runs, *state, world), ItemPass::CONSUME_FRAMES);
        CHECK(runs.GetResult() == UseResult::POST && runs.PostArmed());
        CHECK_EQ(state->inventory.Quantity(54), 0);
        CHECK_EQ(state->transient.item_being_used, 0x80 | 54);
        // A dialogue of its Post ($153, one of the roll's two branches) that can't run: refused as the
        // missing capability is, before its Pre, said once
        auto unsaid = std::make_shared<items::ItemUseProgram>(*full);
        unsaid->logged = {};
        std::vector<std::string> log;
        unsaid->log = [&log](const std::string& line) { log.push_back(line); };
        PadDialogue box;
        box.missing = [](std::optional<uint16_t> id) { return id == 0x153 ? std::string("no cutscene dialogue 339") : std::string(); };
        world.dialogue = &box;
        state->inventory.SetQuantity(54, 1);
        state->transient.item_being_used = 0;
        for (int n = 0; n < 2; ++n)
        {
            texts.clear();
            ItemUseMenu unsayable(unsaid, 54);
            RunMenu(unsayable, *state, world, &texts);
            CHECK(unsayable.GetResult() == UseResult::UNSUPPORTED && !unsayable.PostArmed());
            CHECK(texts == std::vector<std::string>{"Item 54 can't be used: its dialogue can't run (no cutscene dialogue 339)"});
            CHECK_EQ(state->inventory.Quantity(54), 1);
        }
        CHECK(log == std::vector<std::string>{"Item 54 can't be used: its dialogue can't run (no cutscene dialogue 339)"});
        // All can: it runs
        box.missing = nullptr;
        ItemUseMenu sayable(unsaid, 54);
        RunMenu(sayable, *state, world);
        CHECK(sayable.GetResult() == UseResult::POST && box.seen.empty());
    }
    // A seed for each roll
    std::optional<uint16_t> seeds[2];
    for (uint16_t seed = 1; !(seeds[0] && seeds[1]); ++seed)
    {
        GameRandom probe(seed);
        const int64_t roll = probe.Next(2);
        if (!seeds[roll])
        {
            seeds[roll] = seed;
        }
    }
    for (const int roll : {0, 1})
    {
        for (const int k : {0, 1, 3})
        {
            const std::string what = "the Short Cake, roll " + std::to_string(roll) + ", a box of " + std::to_string(k) + " frames";
            auto state = MakeState();
            state->inventory.SetQuantity(0, 4);
            PadDialogue box(k);
            FakeWorld world;
            world.dialogue = &box;
            ItemPass post(*entry.post, IU::Context::POST, module, 54);
            GameRandom random(*seeds[roll]);
            GameRandom probe(*seeds[roll]);
            probe.Next(2);
            std::vector<Joypad> ticked; // The pads of the frames after the flush's
            int frames = 0;
            for (;; ++frames)
            {
                CHECK_MSG(frames < 20, what + ": the pass ends");
                if (frames >= 20)
                {
                    break;
                }
                // A different pad each frame (the hardware's: the runner reads it only through the box)
                Joypad pad;
                pad.a = frames % 2 == 0;
                pad.b = frames % 3 == 1;
                pad.left = frames == 2;
                const ItemPass::Status status = post.Run(*state, world, random, pad);
                if (frames > 0)
                {
                    ticked.push_back(pad);
                }
                if (frames == 0)
                {
                    // The roll before the flush frame; the box not begun in it
                    CHECK_MSG(random.GetSeed() == probe.GetSeed(), what + ": GenerateRandomNumber before the flush");
                    CHECK_MSG(box.seen.empty(), what + ": the flush frame before the box");
                }
                if (status == ItemPass::Status::DONE)
                {
                    break;
                }
                CHECK_MSG(status == ItemPass::Status::FRAME, what + ": a frame");
                // Nothing of the effects before the dialogue is over
                CHECK_MSG(state->health == 0x0300 && state->inventory.Quantity(0) == 4, what + ": no effect during the dialogue");
            }
            CHECK_MSG(frames == 1 + k, what + ": 1 + K frames (" + std::to_string(frames) + ")");
            CHECK_MSG(post.GetResult() == UseResult::SUCCESS, what + ": the pass ends");
            CHECK_MSG(box.seen.size() == 1 && box.seen[0].id == (roll == 0 ? 0x152 : 0x153) && box.seen[0].item == 54 &&
                          !box.seen[0].text && !box.seen[0].hold,
                      what + ": the entry asked for, with the item");
            CHECK_MSG(box.pads.size() == ticked.size() && std::equal(box.pads.begin(), box.pads.end(), ticked.begin(),
                                                                       [](const Joypad& x, const Joypad& y) {
                                                                           return x.a == y.a && x.b == y.b && x.left == y.left;
                                                                       }),
                      what + ": the box read each frame's pad");
            if (roll == 0)
            {
                CHECK_MSG(state->health == 0xFF && state->inventory.Quantity(0) == 0, what + ": a sliver of health, no EkeEke");
            }
            else
            {
                CHECK_MSG(state->health == 0x1000 && state->inventory.Quantity(0) == 9, what + ": full health, 9 EkeEke");
            }
        }
    }
    // A dialogue that faults: the pass faults, logged, nothing after it done
    {
        auto state = MakeState();
        state->inventory.SetQuantity(0, 4);
        PadDialogue box(2);
        box.error = "dialogue $152 stopped: boom";
        FakeWorld world;
        world.dialogue = &box;
        ItemPass post(*entry.post, IU::Context::POST, module, 54);
        std::vector<std::string> log;
        post.SetLog([&log](const std::string& line) { log.push_back(line); });
        GameRandom random(*seeds[0]);
        int frames = 0;
        while (post.Run(*state, world, random, Joypad{}) != ItemPass::Status::DONE && frames < 20)
        {
            ++frames;
        }
        CHECK_EQ(frames, 3);
        CHECK(post.GetResult() == UseResult::FAULT);
        CHECK(state->health == 0x0300 && state->inventory.Quantity(0) == 4);
        CHECK(log.size() == 1 && log[0] == "Item 54: dialogue $152 stopped: boom");
    }
    // A world without a cutscene dialogue: the pass faults after the flush, logged
    {
        auto state = MakeState();
        FakeWorld world;
        ItemPass post(*entry.post, IU::Context::POST, module, 54);
        std::vector<std::string> log;
        post.SetLog([&log](const std::string& line) { log.push_back(line); });
        GameRandom random(*seeds[1]);
        CHECK(post.Run(*state, world, random, Joypad{}) == ItemPass::Status::FRAME);
        CHECK(post.Run(*state, world, random, Joypad{}) == ItemPass::Status::DONE);
        CHECK(post.GetResult() == UseResult::FAULT);
        CHECK(log.size() == 1 && log[0] == "Item 54: dialogue $153: the world has no cutscene dialogue");
        CHECK_EQ(state->health, 0x0300);
    }
}

// The Einstein Whistle's world: each call of its Post in order, on its frame, with flag $130 as it was
// then ("360 room 560 -")
class WhistleWorld : public FakeWorld, public items::ItemRoomLoads
{
public:
    explicit WhistleWorld(GameState& state) : state(state) { loads = this; }
    GameState& state;
    int frame = 0;
    int fade_frames = 21, load_frames = 41; // -1: the room can't load
    uint32_t position = 0xF0213C07;         // (A word past int's sign: the long comes back as it was)
    std::vector<std::string> calls;
    void Call(const std::string& what) { calls.push_back(std::to_string(frame) + " " + what + (state.flags.IsSet(0x130) ? " +" : " -")); }
    void PlaySound(uint8_t sound) override { Call("sound " + std::to_string(sound)); }
    uint32_t PlayerPosition() const override { return position; }
    void SetRoom(uint16_t to) override { Call("room " + std::to_string(to)); }
    void SetPlayerCell(uint8_t to_x, uint8_t to_y) override
    {
        Call("cell " + std::to_string(to_x) + "," + std::to_string(to_y));
        position = static_cast<uint32_t>(to_x << 8 | to_y) << 16 | (position & 0xFFFF);
    }
    void SetPlayerPosition(uint32_t to) override
    {
        Call("position " + std::to_string(to));
        position = to;
    }
    void SetPlayerNoDraw(bool on) override { Call(on ? "hidden" : "shown"); }
    int FadeOut() override
    {
        Call("fade");
        return fade_frames;
    }
    int LoadRoom() override
    {
        Call("load");
        return load_frames;
    }
    void CheckBell() override { Call("bell"); }
    void RestartBgm() override { Call("bgm"); }
};

// The Einstein Whistle (PostUseEinsteinWhistle, itempostuse.asm:40-70) as the archive writes it
// (items/use/Item032.yaml): run with the cutscene dialogue (the room loads are the engine's). Its
// Post: the tune and Sleep(359), 360 frames; then the writes and WarpToRoom in its parts (the fade's
// frames, the load's with the fade in, CheckBell in the frame they're over in); the tune, the flush
// frame and the box's K frames; the writes back from the long kept, WarpToRoom again, g_BGM and the
// flag, in the frame the pass ends in.
void CheckWhistle()
{
    const std::string whistle = R"(Index: 32
Pre:
  Do:
    - require: [{room: Room564}, {player: {x: [0x2F, 0x32], y: [0x1E, 0x21]}}, {flags: {clear: [0x130]}}]
    - succeed: post
Post:
  Do:
    - sound: 0x0D
    - wait: 360
    - let: {spot: {player: position}}
    - set: {room: Room560}
    - set: {player: {cell: [0x17, 0x32], no_draw: true}}
    - set_flag: 0x130
    - fade: {out: dark}
    - load_room: {display: fade_in, bell: true}
    - sound: 0x0D
    - dialogue: 0x0B7
    - set: {room: Room564}
    - set: {player: {position: {local: spot}, no_draw: false}}
    - clear_flag: 0x130
    - fade: {out: dark}
    - load_room: {display: fade_in, bell: true}
    - restart_bgm
    - set_flag: 0x130
)";
    const auto program = MakeProgram({{"Item032.yaml", whistle}});
    const IU::Entry& entry = *program->Find(32);
    const IU::Module& module = program->data->module;
    CHECK(items::EngineCapabilities().test(static_cast<std::size_t>(items::Capability::CUTSCENE_ROOM_LOAD)));
    CHECK(items::FindMissing(entry, module, items::EngineCapabilities()) == items::Capability::CUTSCENE_DIALOGUE);
    program->capabilities.set(static_cast<std::size_t>(items::Capability::CUTSCENE_DIALOGUE));
    CHECK(!items::FindMissing(entry, module, program->capabilities));
    // The Pre: armed on its spot only; not spent
    for (const bool there : {false, true})
    {
        auto state = MakeState();
        state->inventory.SetQuantity(32, 1);
        FakeWorld world;
        world.room = 564;
        world.x = there ? 0x2F : 0x2E;
        world.y = 0x21;
        ItemUseMenu use(program, 32);
        RunMenu(use, *state, world);
        CHECK(use.GetResult() == (there ? UseResult::POST : UseResult::FAILURE) && use.PostArmed() == there);
        CHECK_EQ(state->inventory.Quantity(32), 1);
    }
    // The pass to its end: the frames before the one it ends in (-1: it didn't)
    const auto run = [](ItemPass& post, GameState& state, WhistleWorld& world)
    {
        GameRandom random;
        for (world.frame = 0; world.frame < 2000; ++world.frame)
        {
            if (post.Run(state, world, random, Joypad{}) == ItemPass::Status::DONE)
            {
                return world.frame;
            }
        }
        return -1;
    };
    for (const int k : {0, 3})
    {
        auto state = MakeState();
        WhistleWorld world(*state);
        PadDialogue box(k);
        world.dialogue = &box;
        ItemPass post(*entry.post, IU::Context::POST, module, 32);
        CHECK_EQ(run(post, *state, world), 485 + k);
        CHECK(post.GetResult() == UseResult::SUCCESS);
        const auto at = [k](int frame, const char* what) { return std::to_string(frame + k) + " " + what; };
        CHECK(world.calls == (std::vector<std::string>{"0 sound 13 -", "360 room 560 -", "360 cell 23,50 -", "360 hidden -", "360 fade +",
                                                        "381 load +", "422 bell +", "422 sound 13 +", at(423, "room 564 +"),
                                                        at(423, "position 4028709895 +"), at(423, "shown +"), at(423, "fade -"),
                                                        at(444, "load -"), at(485, "bell -"), at(485, "bgm -")}));
        CHECK_EQ(world.position, 0xF0213C07u);
        CHECK(state->flags.IsSet(0x130));
        CHECK(box.seen.size() == 1 && box.seen[0].id == 0xB7 && box.seen[0].item == 32);
        CHECK_EQ(box.pads.size(), static_cast<std::size_t>(k + 1));
    }
    const auto post_of = [](const std::string& steps) { return MakeProgram({{"Item032.yaml", "Index: 32\nPre:\n  Do:\n    - succeed: post\nPost:\n  Do:\n" + steps}}); };
    // bell: false rings nothing; a load (and a fade) of no frames goes on in its own, the bell after it
    for (const bool bell : {false, true})
    {
        const auto other = post_of(std::string("    - fade: {out: dark}\n    - load_room: {display: fade_in, bell: ") + (bell ? "true" : "false") +
                                   "}\n    - sound: 0x0D\n");
        for (const int frames : {0, 5})
        {
            auto state = MakeState();
            WhistleWorld world(*state);
            world.fade_frames = world.load_frames = frames;
            ItemPass post(*other->Find(32)->post, IU::Context::POST, other->data->module, 32);
            CHECK_EQ(run(post, *state, world), 2 * frames);
            std::vector<std::string> expected{"0 fade -", std::to_string(frames) + " load -"};
            if (bell)
            {
                expected.push_back(std::to_string(2 * frames) + " bell -");
            }
            expected.push_back(std::to_string(2 * frames) + " sound 13 -");
            CHECK(world.calls == expected);
        }
    }
    // A room that can't load: the pass faults there, logged, nothing after it done
    {
        auto state = MakeState();
        WhistleWorld world(*state);
        world.load_frames = -1;
        ItemPass post(*entry.post, IU::Context::POST, module, 32);
        std::vector<std::string> log;
        post.SetLog([&log](const std::string& line) { log.push_back(line); });
        CHECK_EQ(run(post, *state, world), 381);
        CHECK(post.GetResult() == UseResult::FAULT && world.calls.back() == "381 load +");
        CHECK(log == std::vector<std::string>{"Item 32: load_room: the room couldn't load"});
    }
    // A world with no room loads: the first step that needs them faults the pass, nothing after it done
    for (const auto& [step, name] : std::vector<std::pair<std::string, std::string>>{
             {"let: {spot: {player: position}}", "let: {player: position}"},
             {"set: {room: Room560}", "set"},
             {"set: {player: {cell: [1, 2], health: 0x10}}", "set"},
             {"set: {player: {no_draw: true, health: 0x10}}", "set"},
             {"fade: {out: dark}", "fade"},
             {"load_room: {display: fade_in, bell: true}", "load_room"},
             {"restart_bgm", "restart_bgm"}})
    {
        const auto other = post_of("    - " + step + "\n    - set_flag: 0x30\n");
        auto state = MakeState();
        WhistleWorld world(*state);
        world.loads = nullptr;
        ItemPass post(*other->Find(32)->post, IU::Context::POST, other->data->module, 32);
        std::vector<std::string> log;
        post.SetLog([&log](const std::string& line) { log.push_back(line); });
        CHECK_MSG(run(post, *state, world) == 0 && post.GetResult() == UseResult::FAULT, step + ": faults");
        CHECK_MSG(log == std::vector<std::string>{"Item 32: " + name + ": the world has no room loads"}, step + ": logged");
        CHECK_MSG(!state->flags.IsSet(0x30) && state->health == 0x0300, step + ": nothing after it");
    }
}

// CheckBell (items::CheckBell): the chime when the Bell was ever carried, if none are left too, and a
// Life Stock is there; its item, slots and sound the archive's (module.yaml's life_stock_nearby)
void CheckBells()
{
    const auto program = MakeProgram({});
    IU::Module module = program->data->module;
    module.tests["life_stock_nearby"].values = {{"Item", 61}, {"Slots", 9}, {"Sound", 0x6A}};
    const auto chimes = [&module](int bells, bool life_stock, uint8_t bell_item)
    {
        auto state = MakeState();
        if (bells >= 0)
        {
            state->inventory.SetQuantity(0x35, bells);
        }
        FakeWorld world;
        world.life_stock = life_stock;
        items::CheckBell(module, state->inventory, bell_item, world);
        CHECK(world.looked_for == (std::pair{0, 0}) || world.looked_for == (std::pair{61, 9}));
        return world.sounds;
    };
    CHECK(chimes(1, true, 0x35) == std::vector<int>{0x6A});
    CHECK(chimes(0, true, 0x35) == std::vector<int>{0x6A});
    CHECK(chimes(-1, true, 0x35).empty());
    CHECK(chimes(1, false, 0x35).empty());
    CHECK(chimes(1, true, 0x36).empty());
    CHECK(chimes(1, true, 0xFF).empty()); // (Past the inventory: no item)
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
    CHECK(!world.LanternFlag());
    room.lantern = uint16_t{496};
    CHECK(world.LanternFlag() == uint16_t{496});
    CHECK(world.TileSwap(3) && room.swaps == std::vector<int>{3});
    // The doors
    CHECK(!world.LockedDoorUnlockable() && room.unlockable_asked == 1);
    room.unlockable = true;
    CHECK(world.LockedDoorUnlockable() && room.unlockable_asked == 2);
    world.UnlockDoorSprite();
    world.UnlockDoorTileSwap(16);
    world.RefreshPlayerGround();
    CHECK(room.doors == std::vector<std::string>({"sprite", "tileswap 16", "ground"}));
    // The cutscene dialogue (the Short Cake's), the room's
    CHECK(!world.CutsceneDialogue());
    PadDialogue box;
    room.dialogue = &box;
    CHECK(world.CutsceneDialogue() == &box);
    // The room loads, the room's
    CHECK(!world.RoomLoads());
    auto loading_state = MakeState();
    WhistleWorld loading(*loading_state);
    room.loads = &loading;
    CHECK(world.RoomLoads() == &loading);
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
    CheckShortCake();
    CheckWhistle();
    CheckBells();
    CheckInflict();
    CheckMenuWorld();
    CheckPostUse();
    CheckLua();
    std::printf("%d checks passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
