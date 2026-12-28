#include "ItemUseRunner.h"

#include "state/GameRules.h"

#include <algorithm>

namespace items {

namespace {

using Kind = IU::Step::Kind;
using TestKind = IU::Test::Kind;
using Target = IU::Assignment::Target;

constexpr uint8_t ARMED = 0x80; // g_ItemBeingUsed's bit 7 (ReturnSuccessAndEnablePostUse)

std::optional<Capability> TestNeeds(const IU::Test& test)
{
    switch (test.kind)
    {
    case TestKind::LOCKED_DOOR: return Capability::DOOR_UNLOCK;
    case TestKind::LANTERN_UNLIT: return Capability::LANTERN_PALETTE;
    default: return std::nullopt;
    }
}

std::optional<Capability> StepNeeds(const IU::Step& step)
{
    switch (step.kind)
    {
    case Kind::INFLICT:
        // AddStatusEffect's counters; the curse (bit 3, or a mask that reaches it) the church's cure too
        return Capability::STATUS_EFFECTS;
    case Kind::LIGHT_ROOM: return Capability::LANTERN_PALETTE;
    case Kind::QUEUE_GAIA_ATTACK: return Capability::GAIA_QUAKE;
    case Kind::UNLOCK_DOOR: return Capability::DOOR_UNLOCK;
    case Kind::DIALOGUE: return Capability::CUTSCENE_DIALOGUE;
    case Kind::FADE_OUT:
    case Kind::LOAD_ROOM:
    case Kind::RESTART_BGM: return Capability::CUTSCENE_ROOM_LOAD;
    case Kind::SET:
        for (const IU::Assignment& a : step.set)
        {
            switch (a.target)
            {
            case Target::GOLDEN_STATUE_TIMER: return Capability::SWORD_CHARGE_TIMER;
            case Target::PLAYER_GROUND_HEIGHT: return Capability::DOOR_UNLOCK;
            case Target::ROOM:
            case Target::PLAYER_CELL:
            case Target::PLAYER_POSITION:
            case Target::PLAYER_NO_DRAW: return Capability::CUTSCENE_ROOM_LOAD;
            case Target::STATUS:
            case Target::PLAYER_HEALTH: break;
            }
        }
        return std::nullopt;
    case Kind::LET:
    case Kind::HEALTH_ADD:
    case Kind::SET_ITEM:
        // {player: position} is the whistle's, for its room loads
        return step.operand.kind == IU::Value::Kind::PLAYER_POSITION ? std::optional(Capability::CUTSCENE_ROOM_LOAD) : std::nullopt;
    default: return std::nullopt;
    }
}

std::optional<Capability> Missing(const std::vector<IU::Test>& tests, const Capabilities& have)
{
    for (const IU::Test& test : tests)
    {
        if (const auto need = TestNeeds(test); need && !have.test(static_cast<std::size_t>(*need)))
        {
            return need;
        }
        if (const auto need = Missing(test.children, have))
        {
            return need;
        }
    }
    return std::nullopt;
}

std::optional<Capability> Missing(const std::vector<IU::Step>& steps, const IU::Module& module, const Capabilities& have, int depth)
{
    for (const IU::Step& step : steps)
    {
        if (const auto need = StepNeeds(step); need && !have.test(static_cast<std::size_t>(*need)))
        {
            return need;
        }
        // The curse: AddStatusEffect's bit 3 (inflict curse, or a local masked to reach it)
        if (step.kind == Kind::INFLICT && (step.name.empty() ? step.value == 3 : (step.value & 8) != 0 || step.value >= 3) &&
            !have.test(static_cast<std::size_t>(Capability::CHURCH_CURE)))
        {
            return Capability::CHURCH_CURE;
        }
        if (const auto need = Missing(step.test, have))
        {
            return need;
        }
        for (const auto* list : {&step.then, &step.otherwise})
        {
            if (const auto need = Missing(*list, module, have, depth))
            {
                return need;
            }
        }
        if (step.kind == Kind::CALL && depth < 8)
        {
            if (const auto it = module.helpers.find(step.name); it != module.helpers.end())
            {
                if (const auto need = Missing(it->second.steps, module, have, depth + 1))
                {
                    return need;
                }
            }
        }
    }
    return std::nullopt;
}

ItemPass::Status FromLua(ItemLuaPass::Status status)
{
    switch (status)
    {
    case ItemLuaPass::Status::FRAME: return ItemPass::Status::FRAME;
    case ItemLuaPass::Status::TEXT: return ItemPass::Status::TEXT;
    case ItemLuaPass::Status::DONE: break;
    }
    return ItemPass::Status::DONE;
}

const char* StepName(Kind kind)
{
    switch (kind)
    {
    case Kind::SUCCEED: return "succeed";
    case Kind::SUCCEED_POST: return "succeed: post";
    case Kind::FAIL: return "fail";
    case Kind::REQUIRE: return "require";
    case Kind::IF: return "if";
    case Kind::LET: return "let";
    case Kind::CALL: return "call";
    case Kind::WAIT: return "wait";
    case Kind::SOUND: return "sound";
    case Kind::SET_FLAG: return "set_flag";
    case Kind::CLEAR_FLAG: return "clear_flag";
    case Kind::CONSUME: return "consume";
    case Kind::MESSAGE: return "message";
    case Kind::SET_ITEM: return "set_item";
    case Kind::INFLICT: return "inflict";
    case Kind::LIGHT_ROOM: return "light_room";
    case Kind::QUEUE_GAIA_ATTACK: return "queue_gaia_attack";
    case Kind::SET: return "set";
    case Kind::HEALTH_ADD: return "health";
    case Kind::UNLOCK_DOOR: return "unlock_door";
    case Kind::DRAIN: return "drain_health_for_gold";
    case Kind::TILE_SWAP: return "tile_swap";
    case Kind::FADE_OUT: return "fade";
    case Kind::LOAD_ROOM: return "load_room";
    case Kind::RESTART_BGM: return "restart_bgm";
    case Kind::DIALOGUE: return "dialogue";
    }
    return "?";
}

} // namespace

const char* CapabilityName(Capability capability)
{
    switch (capability)
    {
    case Capability::STATUS_EFFECTS: return "status effects";
    case Capability::CHURCH_CURE: return "the church's cure";
    case Capability::GAIA_QUAKE: return "the Gaia quake";
    case Capability::SWORD_CHARGE_TIMER: return "the sword charge timer";
    case Capability::DOOR_UNLOCK: return "door unlocking";
    case Capability::LANTERN_PALETTE: return "the lantern's palette";
    case Capability::CUTSCENE_DIALOGUE: return "cutscene dialogue";
    case Capability::CUTSCENE_ROOM_LOAD: return "cutscene room loads";
    case Capability::LUA_PASSES: return "a Lua host";
    case Capability::COUNT: break;
    }
    return "?";
}

Capabilities EngineCapabilities()
{
    Capabilities have;
    have.set(static_cast<std::size_t>(Capability::LUA_PASSES));
    have.set(static_cast<std::size_t>(Capability::STATUS_EFFECTS));
    // The Golden Statue's timer: the sword charge counts it down and the swing reads it
    // (PlayerActions: IncrementSwordCharge, ProcessActionButton's cost)
    have.set(static_cast<std::size_t>(Capability::SWORD_CHARGE_TIMER));
    // (CB5b) The curse can be cured: the church's HandleStatusCure runs (the Death Statue's roll)
    have.set(static_cast<std::size_t>(Capability::CHURCH_CURE));
    // (CB11) The Statue of Gaia's quake: queued, HandleAttack runs it (_GaiaStatueQuake)
    have.set(static_cast<std::size_t>(Capability::GAIA_QUAKE));
    // The Key's doors: the locked_door test, both unlock_door forms and the ground's refresh (the
    // world's: ItemWorld)
    have.set(static_cast<std::size_t>(Capability::DOOR_UNLOCK));
    return have;
}

std::optional<Capability> FindMissing(const IU::Pass& pass, const IU::Module& module, const Capabilities& have)
{
    if (pass.lua)
    {
        return have.test(static_cast<std::size_t>(Capability::LUA_PASSES)) ? std::nullopt : std::optional(Capability::LUA_PASSES);
    }
    return Missing(pass.steps, module, have, 0);
}

std::optional<Capability> FindMissing(const IU::Entry& entry, const IU::Module& module, const Capabilities& have)
{
    for (const auto* pass : {entry.pre ? &*entry.pre : nullptr, entry.post ? &*entry.post : nullptr})
    {
        if (pass)
        {
            if (const auto need = FindMissing(*pass, module, have))
            {
                return need;
            }
        }
    }
    return std::nullopt;
}

const char* UseResultName(UseResult result)
{
    switch (result)
    {
    case UseResult::SUCCESS: return "success";
    case UseResult::POST: return "post";
    case UseResult::FAILURE: return "failure";
    case UseResult::NO_HANDLER: return "no_handler";
    case UseResult::SKIPPED: return "skipped";
    case UseResult::UNSUPPORTED: return "unsupported";
    case UseResult::FAULT: return "fault";
    }
    return "?";
}

std::string DescribeUse(uint8_t item, const char* pass, UseResult result, bool consumed)
{
    return "Item " + std::to_string(item) + " " + pass + ": " + UseResultName(result) + (consumed ? ", consumed" : "");
}

ItemPass::ItemPass(const IU::Pass& pass, IU::Context context, const IU::Module& module, uint8_t item, ItemLuaFactory lua)
    : pass(pass), context(context), module(module), item(item), lua_factory(std::move(lua))
{
}

void ItemPass::Fail()
{
    // ReturnFailure: PrintNothingHappenedString, then the pass ends (tst.b d0: carry clear)
    text = static_cast<uint16_t>(module.nothing_happened);
    literal.clear();
    failing = true;
    status = Status::TEXT;
}

void ItemPass::TextDone()
{
    if (status != Status::TEXT)
    {
        return;
    }
    text.reset();
    literal.clear();
    if (failing)
    {
        Finish(UseResult::FAILURE);
        return;
    }
    status = Status::FRAME;
}

ItemPass::Status ItemPass::Run(GameState& state, ItemWorld& world, GameRandom& random)
{
    if (status == Status::TEXT || status == Status::DONE)
    {
        return status;
    }
    if (!started)
    {
        started = true;
        if (pass.lua)
        {
            lua = lua_factory ? lua_factory(pass, context, item) : nullptr;
            if (!lua)
            {
                Finish(UseResult::FAULT);
                return status;
            }
        }
        else
        {
            stack.push_back({&pass.steps, 0});
        }
    }
    if (lua)
    {
        status = FromLua(lua->Resume(state, world, random));
        text = lua->GetTextString();
        literal = lua->GetTextLiteral();
        if (status == Status::DONE)
        {
            result = lua->GetResult();
            if (result == UseResult::POST)
            {
                state.transient.item_being_used = static_cast<uint8_t>(state.transient.item_being_used | ARMED);
            }
        }
        return status;
    }
    // A wait of n frames goes on n frames after it began (Sleep(n - 1): n VBlanks)
    if (wait > 0 && --wait > 0)
    {
        return Status::FRAME;
    }
    status = Status::FRAME;
    for (;;)
    {
        if (draining)
        {
            // _ptDrain (itemuse2.asm): while a step's health is left, take it (leaving floor if that
            // makes 0), the gold (AddGold), the sound and the wait
            const IU::Drain& drain = *drain_of;
            if (state.health < drain.step)
            {
                draining = false;
                continue;
            }
            const auto left = static_cast<uint16_t>(state.health - drain.step);
            state.health = left == 0 ? static_cast<uint16_t>(drain.floor) : left;
            GameRules::AddGold(state, static_cast<uint16_t>(drain.gold));
            world.PlaySound(static_cast<uint8_t>(drain.sound));
            wait = static_cast<int>(drain.wait);
            return Status::FRAME;
        }
        if (stack.empty())
        {
            // A Post (or a helper) runs to its end (rts); a Pre always ends in an exit (Check)
            Finish(UseResult::SUCCESS);
            return status;
        }
        Frame& frame = stack.back();
        if (frame.index >= frame.steps->size())
        {
            stack.pop_back();
            continue;
        }
        const IU::Step& step = (*frame.steps)[frame.index++];
        if (!Step(step, state, world, random))
        {
            return status;
        }
    }
}

bool ItemPass::Holds(const std::vector<IU::Test>& tests, GameState& state, ItemWorld& world)
{
    return std::all_of(tests.begin(), tests.end(), [&](const IU::Test& t) { return Holds(t, state, world); });
}

bool ItemPass::Holds(const IU::Test& test, GameState& state, ItemWorld& world)
{
    switch (test.kind)
    {
    case TestKind::ALL: return Holds(test.children, state, world);
    case TestKind::ANY:
        return std::any_of(test.children.begin(), test.children.end(), [&](const IU::Test& t) { return Holds(t, state, world); });
    case TestKind::NOT: return !Holds(test.children, state, world);
    case TestKind::FLAGS:
        return std::all_of(test.set.begin(), test.set.end(), [&](int64_t f) { return state.flags.IsSet(static_cast<uint16_t>(f)); }) &&
               std::none_of(test.clear.begin(), test.clear.end(), [&](int64_t f) { return state.flags.IsSet(static_cast<uint16_t>(f)); });
    case TestKind::PLAYER:
        for (const auto& [field, comparison] : test.player)
        {
            const int64_t value = field == IU::PlayerField::STATUS ? state.status : world.GetPlayer(field);
            if (!comparison.Holds(value))
            {
                return false;
            }
        }
        return true;
    case TestKind::ROOM: return world.GetRoom() == test.room;
    case TestKind::LOCAL:
    {
        const auto it = locals.find(test.local);
        return test.comparison.Holds(it == locals.end() ? 0 : it->second);
    }
    case TestKind::ANY_HOSTILE_ENEMIES: return world.AnyHostileEnemies();
    case TestKind::LIFE_STOCK_NEARBY:
    {
        // CheckForLifestock: the chime as it finds one
        const auto it = module.tests.find("life_stock_nearby");
        if (it == module.tests.end())
        {
            return false;
        }
        const auto value = [&](const char* key, int64_t otherwise)
        {
            const auto v = it->second.values.find(key);
            return v == it->second.values.end() ? otherwise : v->second;
        };
        if (!world.LifeStockNearby(static_cast<uint8_t>(value("Item", 0x3E)), static_cast<int>(value("Slots", 15))))
        {
            return false;
        }
        world.PlaySound(static_cast<uint8_t>(value("Sound", 0x69)));
        return true;
    }
    case TestKind::LOCKED_DOOR:
        // j_CheckUnlockDoor's carry (ItemUseKey, itemuse2.asm:279)
        return world.LockedDoorUnlockable();
    case TestKind::LANTERN_UNLIT:
        // Never started without its capability (FindMissing)
        Log("Item " + std::to_string(item) + ": lantern isn't built");
        return false;
    }
    return false;
}

int64_t ItemPass::Evaluate(const IU::Value& value, GameState& state, ItemWorld&, GameRandom& random) const
{
    switch (value.kind)
    {
    case IU::Value::Kind::NUMBER: return value.number;
    case IU::Value::Kind::RANDOM: return random.Next(static_cast<int>(value.number));
    case IU::Value::Kind::LOCAL:
    {
        const auto it = locals.find(value.name);
        return it == locals.end() ? 0 : it->second;
    }
    case IU::Value::Kind::TABLE:
    {
        const auto table = pass.data.find(value.name);
        const auto index = locals.find(value.index);
        const int64_t at = (index == locals.end() ? 0 : index->second) + value.plus;
        if (table == pass.data.end() || at < 0 || at >= static_cast<int64_t>(table->second.size()))
        {
            Log("Item " + std::to_string(item) + ": table " + value.name + " has no entry " + std::to_string(at));
            return 0;
        }
        return table->second[static_cast<std::size_t>(at)];
    }
    case IU::Value::Kind::MAX_HEALTH:
    {
        // EkeEkeHealthRecover: GetMaxHealth, lsr.w, at least the minimum (cmpi.w; bcc)
        const int64_t half = static_cast<uint16_t>(state.max_health >> value.number);
        return half < value.at_least ? value.at_least : half;
    }
    case IU::Value::Kind::PLAYER_POSITION: break;
    }
    return 0;
}

bool ItemPass::Step(const IU::Step& step, GameState& state, ItemWorld& world, GameRandom& random)
{
    switch (step.kind)
    {
    case Kind::SUCCEED:
        Finish(UseResult::SUCCESS);
        return false;
    case Kind::SUCCEED_POST:
        state.transient.item_being_used = static_cast<uint8_t>(state.transient.item_being_used | ARMED);
        Finish(UseResult::POST);
        return false;
    case Kind::FAIL:
        Fail();
        return false;
    case Kind::REQUIRE:
        if (!Holds(step.test, state, world))
        {
            Fail();
            return false;
        }
        return true;
    case Kind::IF:
        stack.push_back({Holds(step.test, state, world) ? &step.then : &step.otherwise, 0});
        return true;
    case Kind::LET:
        locals[step.name] = Evaluate(step.operand, state, world, random);
        return true;
    case Kind::CALL:
        if (const auto it = module.helpers.find(step.name); it != module.helpers.end())
        {
            stack.push_back({&it->second.steps, 0});
        }
        return true;
    case Kind::WAIT:
        wait = static_cast<int>(step.value);
        return wait <= 0;
    case Kind::SOUND:
        world.PlaySound(static_cast<uint8_t>(step.value));
        return true;
    case Kind::SET_FLAG:
        state.flags.Set(static_cast<uint16_t>(step.value));
        return true;
    case Kind::CLEAR_FLAG:
        state.flags.Clear(static_cast<uint16_t>(step.value));
        return true;
    case Kind::CONSUME:
        // ConsumeItem: CheckAndConsumeItem(g_ItemBeingUsed), then ClearInventoryWindow's redraw and
        // its wait
        state.inventory.Consume(static_cast<uint16_t>(state.transient.item_being_used & 0x7F));
        consumed = true;
        wait = CONSUME_FRAMES;
        return false;
    case Kind::MESSAGE:
        text = static_cast<uint16_t>(step.value);
        literal.clear();
        status = Status::TEXT;
        return false;
    case Kind::SET_ITEM:
        // SetItemQuantity
        state.inventory.SetQuantity(static_cast<uint16_t>(Evaluate(step.operand, state, world, random) & 0x3F), static_cast<int>(step.value));
        return true;
    case Kind::SET:
        for (const IU::Assignment& a : step.set)
        {
            switch (a.target)
            {
            case Target::STATUS:
                // ClearPlayerStatus (bclr)
                state.status = static_cast<uint8_t>(state.status & ~(1u << a.bit));
                break;
            case Target::PLAYER_HEALTH:
                state.health = static_cast<uint16_t>(Evaluate(a.value, state, world, random));
                break;
            case Target::GOLDEN_STATUE_TIMER:
                state.transient.combat.golden_statue_timer = static_cast<uint16_t>(Evaluate(a.value, state, world, random));
                break;
            case Target::PLAYER_GROUND_HEIGHT:
                // move.w (Player_HeightmapOffset),(Player_GroundHeight) (PostUseKey's, after the
                // tile swap: itempostuse.asm:112-115)
                world.RefreshPlayerGround();
                break;
            default:
                Log("Item " + std::to_string(item) + ": set " + std::to_string(static_cast<int>(a.target)) + " isn't built");
                break;
            }
        }
        return true;
    case Kind::HEALTH_ADD:
        GameRules::AddHealth(state, static_cast<uint16_t>(Evaluate(step.operand, state, world, random)));
        return true;
    case Kind::DRAIN:
        drain_of = &step.drain;
        draining = true;
        return true;
    case Kind::TILE_SWAP:
        if (!world.TileSwap(static_cast<uint8_t>(step.value)))
        {
            // LoadTileSwap beeps for ever (the game hangs): the engine goes on
            Log("Item " + std::to_string(item) + ": the room has no tile swap " + std::to_string(step.value) + " (the game hangs there)");
        }
        return true;
    case Kind::INFLICT:
    {
        // AddStatusEffect of d0: the ailment's bit, or a local masked (the Death Statue's roll)
        int64_t bit = step.value;
        if (!step.name.empty())
        {
            const auto it = locals.find(step.name);
            bit = (it == locals.end() ? 0 : it->second) & step.value;
        }
        std::optional<uint8_t> sound;
        if (!world.Inflict(static_cast<uint8_t>(bit), sound))
        {
            Log("Item " + std::to_string(item) + ": inflict " + std::to_string(bit) + ": the world runs no status effects");
        }
        else if (sound)
        {
            world.PlaySound(*sound);
        }
        return true;
    }
    case Kind::QUEUE_GAIA_ATTACK:
        // (CB11) bset #0,(g_GaiaAttackQueued).l: the next HandleAttack's quake
        state.transient.combat.gaia_attack_queued = static_cast<uint8_t>(state.transient.combat.gaia_attack_queued | 1);
        return true;
    case Kind::UNLOCK_DOOR:
        if (step.value == 0)
        {
            // j_UnlockDoor (PostUseKey's _pukScripted)
            world.UnlockDoorSprite();
        }
        else
        {
            // UnlockDoorTileSwap with d2 = the ground type less the step's base (subi.b #$1A,d2),
            // as the scan's byte id (lsl.b #3, addq.b #8)
            world.UnlockDoorTileSwap(GameRules::LockedDoorSwapId(static_cast<uint8_t>(world.GetPlayer(IU::PlayerField::GROUND_TYPE)),
                                                                 static_cast<uint8_t>(step.value)));
        }
        return true;
    case Kind::LIGHT_ROOM:
    case Kind::FADE_OUT:
    case Kind::LOAD_ROOM:
    case Kind::RESTART_BGM:
    case Kind::DIALOGUE:
        // Never started without their capability (FindMissing)
        Log("Item " + std::to_string(item) + ": " + StepName(step.kind) + " isn't built");
        return true;
    }
    return true;
}

std::string ItemPass::Describe() const
{
    if (lua)
    {
        return "Lua";
    }
    if (stack.empty())
    {
        return status == Status::DONE ? std::string("done: ") + UseResultName(result) : "starting";
    }
    const Frame& frame = stack.back();
    const std::size_t at = frame.index == 0 ? 0 : frame.index - 1;
    return "step " + std::to_string(at + 1) + "/" + std::to_string(frame.steps->size()) + " " +
           (at < frame.steps->size() ? StepName((*frame.steps)[at].kind) : "");
}

const IU::Entry* ItemUseProgram::Find(uint8_t item) const
{
    if (!data)
    {
        return nullptr;
    }
    const auto it = data->entries.find(item);
    return it == data->entries.end() ? nullptr : &it->second;
}

const IU::MenuText* ItemUseProgram::FindMenuText(uint8_t item) const
{
    if (!data)
    {
        return nullptr;
    }
    for (const IU::MenuText& text : data->module.menu_text)
    {
        if (text.item == item)
        {
            return &text;
        }
    }
    return nullptr;
}

ItemUseMenu::ItemUseMenu(std::shared_ptr<const ItemUseProgram> program, uint8_t item)
    : program(std::move(program)), item(item), entry(this->program ? this->program->Find(item) : nullptr)
{
}

std::optional<uint16_t> ItemUseMenu::GetExtraText() const
{
    const IU::MenuText* text = program ? program->FindMenuText(item) : nullptr;
    if (!text)
    {
        return std::nullopt;
    }
    return static_cast<uint16_t>(text->explored ? text->explored->string : text->string);
}

int64_t ItemUseMenu::GetExploredPercent(const GameState& state) const
{
    const IU::MenuText* text = program ? program->FindMenuText(item) : nullptr;
    if (!text || !text->explored)
    {
        return 0;
    }
    // _printExploredPercent: the set bits among the first flags room-visited flags
    int64_t count = 0;
    for (int64_t flag = 0; flag < text->explored->flags; ++flag)
    {
        count += flag < static_cast<int64_t>(state.rooms_visited.Count()) && state.rooms_visited.IsSet(static_cast<uint16_t>(flag)) ? 1 : 0;
    }
    return text->explored->Percent(count);
}

void ItemUseMenu::Skip(bool held)
{
    skipped = held;
}

ItemUseMenu::Status ItemUseMenu::Tick(GameState& state, ItemWorld& world, GameRandom& random)
{
    if (status != Status::FRAME)
    {
        return status;
    }
    if (!started)
    {
        started = true;
        if (skipped)
        {
            // _useItem: d1 non-zero closes the menu with no UseItem and no RunItemPostUse
            result = UseResult::SKIPPED;
            status = Status::DONE;
            if (program) program->Log(DescribeUse(item, "Pre", result, false));
            return status;
        }
        // UseItem: g_ItemBeingUsed, then the table's entry
        state.transient.item_being_used = item;
        const IU::Module* module = program && program->data ? &program->data->module : nullptr;
        if (!entry || !entry->pre || !module)
        {
            // No entry: PrintNothingHappenedString
            result = UseResult::NO_HANDLER;
            text = static_cast<uint16_t>(module ? module->nothing_happened : 0x16);
            status = Status::TEXT;
            if (program) program->Log(DescribeUse(item, "Pre", result, false));
            return status;
        }
        if (program->disabled.count(item))
        {
            result = UseResult::UNSUPPORTED;
            literal = "Item " + std::to_string(item) + (program->name ? " (" + program->name(item) + ")" : std::string{}) +
                      " can't be used: its Lua pass failed";
            status = Status::TEXT;
            return status;
        }
        if (const auto need = FindMissing(*entry, *module, program->capabilities))
        {
            // Never started: nothing consumed nor armed
            result = UseResult::UNSUPPORTED;
            literal = "Item " + std::to_string(item) + (program->name ? " (" + program->name(item) + ")" : std::string{}) +
                      " can't be used yet: needs " + CapabilityName(*need);
            status = Status::TEXT;
            if (!program->logged[item])
            {
                program->logged[item] = true;
                program->Log(literal);
            }
            return status;
        }
        pass = std::make_unique<ItemPass>(*entry->pre, IU::Context::PRE, *module, item, lua ? lua : program->lua);
        pass->SetLog(program->log);
    }
    if (!pass)
    {
        status = Status::DONE;
        return status;
    }
    switch (pass->Run(state, world, random))
    {
    case ItemPass::Status::FRAME:
        return status;
    case ItemPass::Status::TEXT:
        text = pass->GetTextString();
        literal = pass->GetTextLiteral();
        status = Status::TEXT;
        return status;
    case ItemPass::Status::DONE:
        break;
    }
    result = pass->GetResult();
    status = Status::DONE;
    if (result == UseResult::FAULT)
    {
        program->disabled[item] = true;
    }
    program->Log(DescribeUse(item, "Pre", result, pass->Consumed()));
    return status;
}

void ItemUseMenu::TextDone()
{
    if (status != Status::TEXT)
    {
        return;
    }
    text.reset();
    literal.clear();
    if (!pass)
    {
        status = Status::DONE;
        return;
    }
    pass->TextDone();
    status = Status::FRAME;
}

bool ItemUseMenu::PostArmed() const
{
    return result == UseResult::POST && entry && entry->post;
}

std::string ItemUseMenu::Describe() const
{
    return "Item" + std::string(item < 100 ? (item < 10 ? "00" : "0") : "") + std::to_string(item) + " Pre " +
           (pass ? pass->Describe() : std::string(UseResultName(result)));
}

} // namespace items
