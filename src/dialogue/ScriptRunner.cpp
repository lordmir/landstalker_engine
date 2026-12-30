#include "dialogue/ScriptRunner.h"

#include "state/GameRules.h"

#include <cstdio>
#include <set>
#include <stdexcept>

namespace dialogue
{
namespace
{
    namespace D = Landstalker::Dialogue;
    using Kind = D::Statement::Kind;

    // ProcessScriptWord's d1 as SwitchCharacter starts: the action's ActionTable offset (action 6 *
    // 2), which LoadNextCharacterFromRoomTbl leaves when GetDialogueForRoom fails
    constexpr uint8_t SWITCH_CHARACTER_D1 = 12;
    // A run that takes no frame for this many steps is taken to be stuck
    constexpr int MAX_STEPS_PER_FRAME = 200000;

    std::string Hex(uint32_t value, int digits = 2)
    {
        char buffer[16];
        std::snprintf(buffer, sizeof(buffer), "$%0*X", digits, value);
        return buffer;
    }

    void SetLow(uint32_t& reg, uint32_t value, uint32_t mask)
    {
        reg = (reg & ~mask) | (value & mask);
    }
}

const char* CapabilityName(Capability capability)
{
    switch (capability)
    {
    case Capability::NO_MONEY: return "no_money_effect";
    case Capability::FADE: return "fade";
    case Capability::CURE_PALETTE: return "cure_palette";
    case Capability::ISLAND_MAP: return "island_map";
    case Capability::SPELLBOOK: return "spellbook";
    case Capability::SAVE_GAME: return "save_game";
    case Capability::END_GAME: return "end_game";
    case Capability::ITEM_FOUND_STRING: return "item_found_string";
    case Capability::ITEM_ARTICLES: return "item_articles";
    case Capability::COUNT: break;
    }
    return "?";
}

Capabilities AllCapabilities()
{
    Capabilities all;
    all.set();
    return all;
}

const char* SetPieceName(SetPiece::Kind kind)
{
    switch (kind)
    {
    case SetPiece::Kind::NO_MONEY_DARKEN: return "NoMoneyDarken";
    case SetPiece::Kind::NO_MONEY_BRIGHTEN: return "NoMoneyBrighten";
    case SetPiece::Kind::FADE_OUT: return "ScriptFadeToBlack";
    case SetPiece::Kind::FADE_IN: return "ScriptFadeFromBlack";
    case SetPiece::Kind::CURE_PALETTE: return "CurePaletteEffect";
    case SetPiece::Kind::ISLAND_MAP: return "IslandMap";
    case SetPiece::Kind::SPELLBOOK: return "SpellBook";
    case SetPiece::Kind::SAVE_GAME: return "SaveGame";
    }
    return "?";
}

std::string ToString(const ScriptEvent& e)
{
    switch (e.kind)
    {
    case ScriptEvent::Kind::STRING:
        return "string " + Hex(e.value, 3) + " items " + Hex(e.items[0], 3) + "," + Hex(e.items[1], 3) + "," + Hex(e.items[2], 3) + "," +
               Hex(e.items[3], 3) + " number " + std::to_string(e.number) + " sfx " + Hex(e.sfx);
    case ScriptEvent::Kind::OPEN: return "open";
    case ScriptEvent::Kind::CLEAR: return "clear";
    case ScriptEvent::Kind::PROMPT: return std::string("prompt ") + (e.value ? "yes" : "no");
    case ScriptEvent::Kind::SOUND: return "sound " + Hex(e.value);
    case ScriptEvent::Kind::SET_PIECE: return std::string("set piece ") + SetPieceName(static_cast<SetPiece::Kind>(e.value)) + " " +
                                              std::to_string(e.arg);
    case ScriptEvent::Kind::CUTSCENE: return "cutscene " + Hex(e.value, 4);
    case ScriptEvent::Kind::END_GAME: return "end game";
    }
    return "?";
}

// ---------------------------------------------------------------------------
// The capability check

std::vector<std::string> ScriptRunner::Missing(const Data& data, const GainItemRules& gain_item, const Action& entry,
                                               const ScriptContext& context, const Capabilities& has)
{
    std::set<std::string> missing;
    const auto functions = data.FunctionsByName();
    const auto need = [&](Capability c)
    {
        if (!has.test(static_cast<std::size_t>(c)))
        {
            missing.insert(CapabilityName(c));
        }
    };
    std::set<uint16_t> runs_seen;
    std::set<std::string> functions_seen;
    std::vector<D::Action> pending{entry};
    while (!pending.empty())
    {
        const D::Action action = pending.back();
        pending.pop_back();
        if (action.kind == D::Action::Kind::SCRIPT)
        {
            if (!runs_seen.insert(action.script).second)
            {
                continue;
            }
            // The run's words, to the one that ends it
            for (std::size_t w = action.script;; ++w)
            {
                if (w >= data.script.size())
                {
                    missing.insert("ScriptID " + std::to_string(action.script) + " runs past the blob");
                    break;
                }
                const D::Word& word = data.script[w];
                if (word.kind == D::Word::Kind::SPECIAL)
                {
                    const std::size_t index = word.value - D::SPECIAL_BASE;
                    if (index >= data.rules.special_actions.size())
                    {
                        missing.insert("special action " + std::to_string(word.value));
                    }
                    else if (data.rules.special_actions[index].found_string)
                    {
                        need(Capability::ITEM_FOUND_STRING);
                        need(Capability::ITEM_ARTICLES);
                    }
                }
                if (word.end)
                {
                    break;
                }
            }
            continue;
        }
        if (action.function == D::CLEAR_TEXTBOX)
        {
            continue;
        }
        if (action.function == D::GAIN_ITEM)
        {
            if (!gain_item.Complete())
            {
                missing.insert("GainItem's strings");
            }
            else if (gain_item.ByArticle())
            {
                need(Capability::ITEM_FOUND_STRING);
                need(Capability::ITEM_ARTICLES);
            }
            continue;
        }
        for (const std::string& name : D::Reach(data, action))
        {
            if (!functions_seen.insert(name).second)
            {
                continue;
            }
            const auto f = functions.find(name);
            if (f == functions.cend())
            {
                missing.insert("no function " + name);
                continue;
            }
            const D::Function& function = *f->second;
            if (function.raw)
            {
                missing.insert("Raw code in " + name);
                continue;
            }
            for (const D::Statement& s : function.statements)
            {
                for (const D::Action& a : s.actions)
                {
                    pending.push_back(a);
                }
                for (const D::ProgressRecord& r : s.progress)
                {
                    pending.push_back(r.action);
                }
                switch (s.kind)
                {
                case Kind::SHOP:
                case Kind::NO_MONEY: need(Capability::NO_MONEY); break;
                case Kind::FADE: need(Capability::FADE); break;
                case Kind::CURE_PALETTE: need(Capability::CURE_PALETTE); break;
                case Kind::ISLAND_MAP: need(Capability::ISLAND_MAP); break;
                case Kind::SPELLBOOK: need(Capability::SPELLBOOK); break;
                case Kind::SAVE_GAME: need(Capability::SAVE_GAME); break;
                case Kind::END_GAME: need(Capability::END_GAME); break;
                case Kind::BY_ARTICLE: need(Capability::ITEM_ARTICLES); break;
                case Kind::PRICE_MESSAGE:
                    if (s.actions.size() > 1)
                    {
                        need(Capability::ITEM_ARTICLES);
                    }
                    break;
                case Kind::RECORD_ACTION:
                {
                    const D::Column* column = nullptr;
                    if (context.record)
                    {
                        const auto c = context.record->columns.find(s.operand.value);
                        column = c != context.record->columns.cend() ? &c->second : nullptr;
                    }
                    if (!column || !column->action)
                    {
                        missing.insert("no record action at " + std::to_string(s.operand.value) + " for CustomItemAction in " + name);
                    }
                    else
                    {
                        pending.push_back(*column->action);
                    }
                    break;
                }
                case Kind::PRICE:
                    if (!context.shop)
                    {
                        missing.insert("no shop record for " + name);
                    }
                    break;
                default:
                    break;
                }
                if ((s.kind == Kind::BY_ARTICLE || (s.kind == Kind::PRICE_MESSAGE && s.actions.size() > 1)) && data.item_articles.empty())
                {
                    missing.insert("no item articles for " + name);
                }
                if ((s.kind == Kind::SHOP || s.kind == Kind::PRICE_MESSAGE) && !context.shop)
                {
                    missing.insert("no shop record for " + name);
                }
            }
        }
    }
    return {missing.begin(), missing.end()};
}

// ---------------------------------------------------------------------------
// Running

ScriptRunner::ScriptRunner(const Data& data, GainItemRules gain_item, ScriptText& text, ScriptWorld& world)
    : data(data)
    , functions(data.FunctionsByName())
    , gain_item(std::move(gain_item))
    , text(text)
    , world(world)
{
}

bool ScriptRunner::Start(const Action& entry, const ScriptContext& start_context)
{
    tasks.clear();
    error.clear();
    const auto missing = Missing(data, gain_item, entry, start_context, world.GetCapabilities());
    if (!missing.empty())
    {
        error = "needs";
        for (const auto& m : missing)
        {
            error += " " + m;
        }
        return false;
    }
    context = start_context;
    PushAction(entry);
    return true;
}

bool ScriptRunner::StartCutscene(uint16_t id)
{
    if (id >= data.cutscenes.size())
    {
        error = "no cutscene dialogue " + std::to_string(id);
        return false;
    }
    ScriptContext cutscene;
    cutscene.kind = ScriptContext::Kind::CUTSCENE;
    return Start(data.cutscenes[id], cutscene);
}

bool ScriptRunner::StartCharacter(uint16_t character, const ScriptContext& start_context)
{
    if (character >= data.characters.size())
    {
        error = "no character script " + std::to_string(character);
        return false;
    }
    return Start(data.characters[character], start_context);
}

std::vector<ScriptEvent> ScriptRunner::TakeEvents()
{
    std::vector<ScriptEvent> taken;
    taken.swap(events);
    return taken;
}

ScriptRunner::Yield ScriptRunner::Tick(const TextPad& pad)
{
    for (int steps = 0; steps < MAX_STEPS_PER_FRAME; ++steps)
    {
        // The box first: every step waits until it is idle (its queued work is the game's
        // synchronous printing, so what follows happens as the game's code after it returns)
        if (text.Busy())
        {
            if (text.Step(pad))
            {
                return Yield::FRAME;
            }
            continue;
        }
        if (!error.empty() && tasks.empty())
        {
            return error == "end game" ? Yield::END_GAME : Yield::UNSUPPORTED;
        }
        if (tasks.empty())
        {
            return Yield::DONE;
        }
        Task task = std::move(tasks.back());
        tasks.pop_back();
        if (RunTask(task))
        {
            tasks.push_back(std::move(task));
            return Yield::FRAME;
        }
        if (!error.empty())
        {
            tasks.clear();
        }
    }
    Fail("no frame taken in " + std::to_string(MAX_STEPS_PER_FRAME) + " steps");
    tasks.clear();
    return Yield::UNSUPPORTED;
}

void ScriptRunner::Fail(const std::string& why)
{
    if (error.empty())
    {
        error = why;
    }
}

bool ScriptRunner::RunTask(Task& task)
{
    switch (task.kind)
    {
    case Task::Kind::WORD:
        RunWord(task.index);
        return false;
    case Task::Kind::STATEMENT:
        RunStatement(*task.function, task.index);
        return false;
    case Task::Kind::STEP:
        return task.step();
    }
    return false;
}

void ScriptRunner::PushStep(std::function<void()> step)
{
    Task task;
    task.step = [step = std::move(step)]
    {
        step();
        return false;
    };
    Push(std::move(task));
}

void ScriptRunner::PushFrameStep(std::function<bool()> step)
{
    Task task;
    task.step = std::move(step);
    Push(std::move(task));
}

// RunTextCmd: an odd word a run of the blob (ProcessScriptWord), an even one code (a function or
// a builtin)
void ScriptRunner::PushAction(const Action& action)
{
    if (action.kind == Action::Kind::SCRIPT)
    {
        Task task;
        task.kind = Task::Kind::WORD;
        task.index = action.script;
        Push(std::move(task));
        return;
    }
    if (action.function == D::CLEAR_TEXTBOX)
    {
        PushStep([this] { ClearTextbox(); });
        return;
    }
    if (action.function == D::GAIN_ITEM)
    {
        PushGainItem();
        return;
    }
    PushFunction(action.function);
}

void ScriptRunner::PushFunction(const std::string& name, uint32_t index)
{
    const auto f = functions.find(name);
    if (f == functions.cend())
    {
        Fail("no function " + name);
        return;
    }
    Task task;
    task.kind = Task::Kind::STATEMENT;
    task.function = f->second;
    task.index = index;
    Push(std::move(task));
}

// ProcessScriptWord: the word's string or action, then bit 14 (ClearTextbox), then bit 13 (the end)
void ScriptRunner::RunWord(uint32_t index)
{
    if (index >= data.script.size())
    {
        Fail("ScriptID " + std::to_string(index) + " past the blob");
        return;
    }
    const D::Word word = data.script[index];
    // In reverse: the rest of the run, the clear, then the word itself
    if (!word.end)
    {
        Task next;
        next.kind = Task::Kind::WORD;
        next.index = index + 1;
        Push(std::move(next));
    }
    if (word.clear)
    {
        PushStep([this] { ClearTextbox(); });
    }
    switch (word.kind)
    {
    case D::Word::Kind::STRING:
        PushStep([this, id = word.value] { DisplayText(id); });
        break;
    case D::Word::Kind::LOAD_ITEM:
        text.SetTextItem(word.slot, word.value);
        break;
    case D::Word::Kind::LOAD_SPECIAL:
        text.SetTextItem(word.slot, static_cast<uint16_t>(word.value + D::SPECIAL_BASE));
        break;
    case D::Word::Kind::NUMBER:
        text.SetNumber(word.value);
        break;
    case D::Word::Kind::SET_FLAG:
        world.State().flags.Set(word.value);
        break;
    case D::Word::Kind::SPECIAL:
    {
        const std::size_t special = word.value - D::SPECIAL_BASE;
        if (special >= data.rules.special_actions.size())
        {
            Fail("special action " + std::to_string(word.value));
            break;
        }
        const D::SpecialAction action = data.rules.special_actions[special];
        switch (action.kind)
        {
        case D::SpecialAction::Kind::RECEIVE_ITEM: ReceiveItem(action); break;
        case D::SpecialAction::Kind::RECEIVE_GOLD: ReceiveGold(action); break;
        case D::SpecialAction::Kind::PLAY_MUSIC: PushStep([this, track = action.sound] { Sound(static_cast<uint16_t>(track)); }); break;
        }
        break;
    }
    case D::Word::Kind::SPEAKER:
        SwitchCharacter(word.value);
        break;
    case D::Word::Kind::SPECIAL_SPEAKER:
        SwitchCharacter(static_cast<uint16_t>(word.value + D::SPECIAL_BASE));
        break;
    case D::Word::Kind::CUTSCENE:
        // QueueCutsceneAction: the last write wins; the run goes on
        world.Ram().pending_cutscene = word.value;
        events.push_back({ScriptEvent::Kind::CUTSCENE, word.value});
        break;
    }
}

// SwitchCharacter: the speaker (and the first item); a room character's voice is its slot's sprite's
// (LoadNextCharacterFromRoomTbl, then GetSpeakerSfx: cleared first, so none without a sprite), a
// special character's from its list; then OpenTextbox
void ScriptRunner::SwitchCharacter(uint16_t character)
{
    text.SetTextItem(0, character);
    uint8_t sfx = 0;
    if (character >= D::SPECIAL_BASE)
    {
        sfx = world.SpecialCharacterSfx(static_cast<uint16_t>(character - D::SPECIAL_BASE));
    }
    else
    {
        // The slot: the character's place in the room's runs. Not found, d1 is left as the count of
        // the slots gone through; no list at all, as ProcessScriptWord left it
        uint8_t slot = SWITCH_CHARACTER_D1;
        if (const auto characters = world.RoomCharacters())
        {
            slot = static_cast<uint8_t>(characters->size());
            for (std::size_t i = 0; i < characters->size(); ++i)
            {
                if ((*characters)[i] == character)
                {
                    slot = static_cast<uint8_t>(i);
                    break;
                }
            }
        }
        if (const auto sprite = world.SpeakerSprite(slot))
        {
            sfx = world.SpriteTalkSfx(*sprite);
        }
    }
    text.SetTalkSound(sfx);
    PushStep([this] { OpenTextbox(); });
}

// ReceiveItem: OpenTextbox, the jingle, GetItem (the first item), "Got ITEM", RestoreBGM
void ScriptRunner::ReceiveItem(const D::SpecialAction& action)
{
    // Pushed in reverse
    PushRestoreBgm();
    if (action.found_string)
    {
        // FR, DE: moveq #found_string,d0; GetItemFoundString, by the item GetItem was given
        PushStep([this, index = static_cast<uint16_t>(*action.found_string)]
        {
            if (const auto id = FoundString(index))
            {
                DisplayText(*id);
            }
        });
    }
    else
    {
        PushStep([this, id = action.string] { DisplayText(static_cast<uint16_t>(id)); });
    }
    PushStep([this, sound = action.sound]
    {
        Sound(static_cast<uint16_t>(sound));
        GetItem(text.GetTextItem(0));
    });
    PushStep([this] { OpenTextbox(); });
}

// ReceiveGold: OpenTextbox, the jingle, AddGold (the number's low word), "Got X golds", RestoreBGM
void ScriptRunner::ReceiveGold(const D::SpecialAction& action)
{
    PushRestoreBgm();
    PushStep([this, id = action.string] { DisplayText(static_cast<uint16_t>(id)); });
    PushStep([this, sound = action.sound]
    {
        Sound(static_cast<uint16_t>(sound));
        GameRules::AddGold(world.State(), static_cast<uint16_t>(text.GetNumber()));
    });
    PushStep([this] { OpenTextbox(); });
}

// RestoreBGM: WaitUntilZ80Ready (a frame, then until the driver's ready), then g_BGM again
void ScriptRunner::PushRestoreBgm()
{
    auto waited = std::make_shared<bool>(false);
    PushFrameStep([this, waited]
    {
        if (!*waited || !world.MusicReady())
        {
            *waited = true;
            return true;
        }
        Sound(world.Bgm());
        return false;
    });
}

void ScriptRunner::PushSleep(int frames)
{
    PushStep([this, frames] { text.Wait(frames); });
}

void ScriptRunner::PushSetPiece(SetPiece piece)
{
    auto frame = std::make_shared<int>(-1);
    PushFrameStep([this, piece, frame]
    {
        if (*frame < 0)
        {
            events.push_back({ScriptEvent::Kind::SET_PIECE, static_cast<uint32_t>(piece.kind), piece.arg});
        }
        ++*frame;
        return world.StepSetPiece(piece, *frame);
    });
}

// NoMoneyEffect: once (the latch); its SND_Stop and darkening are the set piece's
void ScriptRunner::PushNoMoneyEffect()
{
    PushStep([this]
    {
        if (world.Ram().no_money)
        {
            return;
        }
        PushStep([this] { world.Ram().no_money = true; });
        PushSetPiece({SetPiece::Kind::NO_MONEY_DARKEN});
    });
}

// RestoreFromNoMoneyEffect: if the latch is set, the set piece (the brightening, the jingle,
// RestartBGM), the latch cleared
void ScriptRunner::PushRestoreFromNoMoney()
{
    PushStep([this]
    {
        if (!world.Ram().no_money)
        {
            return;
        }
        PushStep([this] { world.Ram().no_money = false; });
        PushSetPiece({SetPiece::Kind::NO_MONEY_BRIGHTEN});
    });
}

// GetYesNoAnswer: the latch cleared, the prompt, the latch set on Yes, OpenTextbox; the answer
// (carry) in answer
void ScriptRunner::PushAsk()
{
    PushStep([this]
    {
        const bool yes = text.TakeAnswer().value_or(false);
        answer = yes;
        if (yes)
        {
            world.Ram().yes_no = 0xFF;
        }
        events.push_back({ScriptEvent::Kind::PROMPT, yes ? 1u : 0u});
        OpenTextbox();
        // The prompt's flags (move (sp)+,ccr): Z clear whichever way it answered
        z = false;
    });
    PushStep([this]
    {
        world.Ram().yes_no = 0;
        text.YesNo();
    });
}

// GainItem (a lifted item outside a shop): the shop item into the first item; no room: "can't
// carry any more"; the intro flag set: its two lines and a sleep, consumed; else the jingle, GetItem,
// "found" and "got", RestoreBGM, consumed. Then ClearTextbox.
void ScriptRunner::PushGainItem()
{
    PushStep([this]
    {
        const uint8_t item = world.Ram().shop_item;
        const uint32_t saved_d0 = d0, saved_d1 = d1;
        text.SetTextItem(0, item);
        // Pushed in reverse
        PushStep([this, saved_d0, saved_d1]
        {
            ClearTextbox();
            d0 = saved_d0;
            d1 = saved_d1;
        });
        if (world.State().inventory.Remaining(item & 0x3F) == 0)
        {
            PushStep([this] { DisplayGainString(gain_item.full, gain_item.full_article); });
            return;
        }
        PushStep([this] { world.Ram().shop_item = 0xFF; });
        if (world.State().flags.IsSet(gain_item.intro_flag))
        {
            PushSleep(gain_item.intro_sleep + 1);
            PushStep([this]
            {
                DisplayGainString(gain_item.intro ? std::optional<uint16_t>((*gain_item.intro)[1]) : std::nullopt,
                                  gain_item.intro_article ? std::optional<uint16_t>((*gain_item.intro_article)[1]) : std::nullopt);
            });
            PushStep([this]
            {
                DisplayGainString(gain_item.intro ? std::optional<uint16_t>((*gain_item.intro)[0]) : std::nullopt,
                                  gain_item.intro_article ? std::optional<uint16_t>((*gain_item.intro_article)[0]) : std::nullopt);
            });
            return;
        }
        PushRestoreBgm();
        PushStep([this] { DisplayGainString(gain_item.got, gain_item.got_article); });
        PushStep([this] { DisplayGainString(gain_item.found, gain_item.found_article); });
        PushStep([this, item]
        {
            Sound(gain_item.jingle);
            GetItem(item);
        });
    });
}

// GetItem: the Life Stock's gains (and the room's sold flag); any other item one more, clamped
void ScriptRunner::GetItem(uint16_t item)
{
    GameState& state = world.State();
    if ((item & 0xFF) == state.rules->life_stock_item)
    {
        GameRules::GiveItem(state, state.rules->life_stock_item, world.LifeStockSoldFlag());
        return;
    }
    GameRules::GiveItem(state, item & 0x3F, std::nullopt);
}

void ScriptRunner::DisplayText(uint16_t id)
{
    ScriptEvent e{ScriptEvent::Kind::STRING, id};
    for (unsigned int slot = 0; slot < 4; ++slot)
    {
        e.items[slot] = text.GetTextItem(slot);
    }
    e.number = text.GetNumber();
    e.sfx = text.GetTalkSound();
    events.push_back(e);
    text.DisplayText(id);
}

void ScriptRunner::OpenTextbox()
{
    events.push_back({ScriptEvent::Kind::OPEN});
    text.OpenTextbox();
}

void ScriptRunner::ClearTextbox()
{
    events.push_back({ScriptEvent::Kind::CLEAR});
    text.ClearTextbox();
}

void ScriptRunner::Sound(uint16_t command)
{
    events.push_back({ScriptEvent::Kind::SOUND, command});
    world.Sound(command);
}

// GetFlagProgress (each quest's byte: the first of its flags set gives it, none 0), raised to the
// floor (HandleProgressDependentDialogue's cmpm.b; bcc)
void ScriptRunner::UpdateProgress()
{
    ScriptRam& ram = world.Ram();
    for (const D::Quest& quest : data.progress)
    {
        if (quest.quest < 0 || quest.quest >= static_cast<int64_t>(ram.progress.size()))
        {
            continue;
        }
        uint8_t value = 0;
        for (const D::ProgressFlag& flag : quest.flags)
        {
            if (world.State().flags.IsSet(static_cast<uint16_t>(flag.flag)))
            {
                value = static_cast<uint8_t>(flag.progress);
                break;
            }
        }
        ram.progress[quest.quest] = value;
    }
    for (std::size_t i = 0; i < ram.progress.size(); ++i)
    {
        if (ram.progress[i] < ram.progress_floor[i])
        {
            ram.progress[i] = ram.progress_floor[i];
        }
    }
}

// GetItemShopSellPrice: the shop item into the second item (and d0), its price by the shop's markup
// (the Life Stock's its own) into d1 and the number
void ScriptRunner::Price()
{
    if (!context.shop)
    {
        Fail("no shop record for the price");
        return;
    }
    const uint8_t item = world.Ram().shop_item;
    SetLow(d0, item, 0xFFFF);
    text.SetTextItem(1, item);
    const int16_t price = static_cast<int16_t>(world.ItemPrice(item));
    const auto markup = static_cast<uint8_t>(item == world.State().rules->life_stock_item ? context.shop->lifestock_markup
                                                                                           : context.shop->item_markup);
    // muls.w; asr.l #4
    d1 = static_cast<uint32_t>((static_cast<int32_t>(price) * markup) >> 4);
    text.SetNumber(d1);
}

uint8_t ScriptRunner::RecordByte(int64_t offset) const
{
    if (!context.record)
    {
        return 0;
    }
    const D::SpecialItem& record = *context.record;
    // The head: the item, the length, the room
    switch (offset)
    {
    case 0: return static_cast<uint8_t>(record.item);
    case 2: return static_cast<uint8_t>(record.room.value_or(-1) >> 8);
    case 3: return static_cast<uint8_t>(record.room.value_or(-1));
    default: break;
    }
    const auto column = record.columns.find(offset & ~1);
    if (column == record.columns.cend())
    {
        return 0;
    }
    const uint16_t word = column->second.data;
    return static_cast<uint8_t>(offset & 1 ? word : word >> 8);
}

std::optional<D::Action> ScriptRunner::RecordAction(int64_t offset) const
{
    if (!context.record)
    {
        return std::nullopt;
    }
    const auto column = context.record->columns.find(offset);
    if (column == context.record->columns.cend())
    {
        return std::nullopt;
    }
    return column->second.action;
}

GainItemRules MakeGainItemRules(const ActionRules::GainItem& g)
{
    GainItemRules rules;
    rules.full = g.full;
    rules.intro = g.intro;
    rules.found = g.found;
    rules.got = g.got;
    rules.full_article = g.full_article;
    rules.intro_article = g.intro_article;
    rules.found_article = g.found_article;
    rules.got_article = g.got_article;
    rules.intro_flag = g.intro_flag;
    rules.intro_sleep = g.intro_sleep;
    rules.jingle = g.jingle;
    return rules;
}

uint8_t ScriptRunner::ItemArticle(uint16_t item) const
{
    return item < data.item_articles.size() ? data.item_articles[item] : 0;
}

std::optional<uint16_t> ScriptRunner::FoundString(uint16_t index)
{
    // GetItemStringCommon: GetItemArticle of g_CurrentTextItem, the word at that byte offset
    const uint8_t form = ItemArticle(text.GetTextItem(0));
    if (form % 2 || form / 2u >= data.item_found_offsets.size())
    {
        Fail("GetItemFoundString: article form " + std::to_string(form) + " past ItemFoundStringOffsets");
        return std::nullopt;
    }
    return static_cast<uint16_t>(index + data.item_found_offsets[form / 2u]);
}

void ScriptRunner::DisplayGainString(const std::optional<uint16_t>& id, const std::optional<uint16_t>& article)
{
    if (id)
    {
        DisplayText(*id);
    }
    else if (const auto found = FoundString(article.value_or(0)))
    {
        DisplayText(*found);
    }
}

// The value an operand loads into d0 (the tests', RemoveGold's, RemoveStatus'), d0 then holding it
uint32_t ScriptRunner::Value(const D::Operand& operand)
{
    switch (operand.kind)
    {
    case D::Operand::Kind::NUMBER:
        d0 = static_cast<uint32_t>(static_cast<int32_t>(operand.value));
        break;
    case D::Operand::Kind::LOCAL:
        break;
    case D::Operand::Kind::TEXT_ITEM:
        SetLow(d0, text.GetTextItem(static_cast<unsigned int>(operand.value)), 0xFFFF);
        break;
    case D::Operand::Kind::RECORD:
        SetLow(d0, RecordByte(operand.value), 0xFF);
        break;
    case D::Operand::Kind::PRICE:
        SetLow(d0, d1, 0xFFFF);
        break;
    case D::Operand::Kind::NUMBER_VARIABLE:
        d0 = text.GetNumber();
        break;
    case D::Operand::Kind::ALL_GOLD:
        SetLow(d0, world.State().gold, 0xFFFF);
        break;
    }
    return d0;
}

// An If's test: the Z flag its routine leaves (TestFlagBit: clear; CheckIfItemIsOwned: none
// carried; GetRemainingItemAllowedCount: no room; TestPlayerStatus: none of the bits), and whether
// it branches
bool ScriptRunner::Test(const D::Test& test)
{
    GameState& state = world.State();
    if (test.kind == D::Test::Kind::FLAG_WORD)
    {
        // cmpi.w #min,(g_Flags+w); blt
        const auto word = static_cast<int16_t>(state.flags.Word(static_cast<std::size_t>(test.word)));
        z = word == test.min;
        return word < test.min;
    }
    const uint32_t value = Value(test.operand);
    switch (test.kind)
    {
    case D::Test::Kind::FLAG:
        z = !state.flags.IsSet(static_cast<uint16_t>(value));
        break;
    case D::Test::Kind::ITEM:
        z = !state.inventory.Owns(static_cast<uint16_t>(value & 0x3F));
        break;
    case D::Test::Kind::ROOM_FOR:
    {
        const int remaining = state.inventory.Remaining(static_cast<uint16_t>(value & 0x3F));
        SetLow(d1, static_cast<uint32_t>(remaining), 0xFFFF);
        z = remaining == 0;
        break;
    }
    case D::Test::Kind::STATUS:
        z = (state.status & static_cast<uint8_t>(value)) == 0;
        break;
    case D::Test::Kind::FLAG_WORD:
        break;
    }
    // bne (holds) branches on the routine's yes, beq on its no
    return test.holds ? !z : z;
}

void ScriptRunner::RunStatement(const Function& function, uint32_t index)
{
    if (index >= function.statements.size())
    {
        // Past the last statement: into the next function
        if (function.falls_into.empty())
        {
            Fail(function.name + " ends without a Return");
            return;
        }
        PushFunction(function.falls_into);
        return;
    }
    const Statement& s = function.statements[index];
    // The rest of the function, unless the statement ends it
    const auto push_next = [this, &function = function, index]
    {
        Task next;
        next.kind = Task::Kind::STATEMENT;
        next.function = &function;
        next.index = index + 1;
        Push(std::move(next));
    };
    const auto goto_label = [this](const std::string& label) { PushFunction(label); };
    GameState& state = world.State();
    ScriptRam& ram = world.Ram();
    switch (s.kind)
    {
    case Kind::ACTION:
    case Kind::RECORD_ACTION:
    {
        // trap #1 / trap #2: RunTextCmd, d0 and the flags (rte) as they were
        std::optional<Action> action;
        if (s.kind == Kind::ACTION)
        {
            action = s.actions.empty() ? std::nullopt : std::optional<Action>(s.actions[0]);
        }
        else
        {
            action = RecordAction(s.operand.value);
        }
        if (!action)
        {
            Fail("no action for " + function.name + " statement " + std::to_string(index));
            return;
        }
        push_next();
        PushStep([this, saved_d0 = d0, saved_z = z]
        {
            d0 = saved_d0;
            z = saved_z;
        });
        PushAction(*action);
        return;
    }
    case Kind::QUESTION:
    {
        // HandleYesNoPrompt: the question, GetYesNoAnswer, then OnYes or OnNo; d0 kept
        push_next();
        PushStep([this, &s = s, saved_d0 = d0]
        {
            PushStep([this, saved_d0]
            {
                d0 = saved_d0;
                z = false; // addq.l #6,$8(sp)
            });
            PushAction(s.actions.at(answer ? 1 : 2));
        });
        PushAsk();
        PushAction(s.actions.at(0));
        return;
    }
    case Kind::SET_FLAG_ONCE:
    case Kind::CHECK_FLAG:
    {
        // SetFlagBitOnTalking (the flag set the first time) / CheckFlagAndDisplayMessage: OnClear or
        // OnSet as the flag was
        const auto flag = static_cast<uint16_t>(s.operand.value);
        const bool was_set = state.flags.IsSet(flag);
        if (s.kind == Kind::SET_FLAG_ONCE && !was_set)
        {
            state.flags.Set(flag);
        }
        push_next();
        PushStep([this] { z = false; });
        PushAction(s.actions.at(was_set ? 1 : 0));
        return;
    }
    case Kind::PROGRESS:
    {
        // HandleProgressDependentDialogue: the progress bytes worked out, then the last record whose
        // threshold the quest's byte reaches (signed), run; none runs nothing. Either way the
        // function ends (addq.l #4,sp), d0 as it was.
        UpdateProgress();
        PushStep([this, saved_d0 = d0] { d0 = saved_d0; });
        for (auto r = s.progress.rbegin(); r != s.progress.rend(); ++r)
        {
            const uint8_t value = r->quest < ram.progress.size() ? ram.progress[r->quest] : 0;
            if (static_cast<int8_t>(value) >= static_cast<int8_t>(r->progress))
            {
                PushAction(r->action);
                break;
            }
        }
        return;
    }
    case Kind::PLAY_SOUND:
        push_next();
        Sound(static_cast<uint16_t>(s.operand.value));
        return;
    case Kind::SLEEP:
        // ScriptSleep: Sleep(n), n + 1 frames
        push_next();
        PushSleep(static_cast<int>(s.operand.value) + 1);
        return;
    case Kind::PRICE_MESSAGE:
    {
        // DisplayItemPriceMessage: GetItemShopSellPrice, then the message (FR, DE: by the item's
        // article); the function ends, d0 and d1 as they were
        const uint32_t saved_d0 = d0, saved_d1 = d1;
        PushStep([this, saved_d0, saved_d1]
        {
            d0 = saved_d0;
            d1 = saved_d1;
        });
        PushStep([this, &s = s]
        {
            std::size_t form = 0;
            if (s.actions.size() > 1)
            {
                form = ItemArticle(text.GetTextItem(1)) / 2;
            }
            if (form >= s.actions.size())
            {
                Fail("article form " + std::to_string(form) + " past the price message's");
                return;
            }
            PushAction(s.actions[form]);
        });
        Price();
        return;
    }
    case Kind::SHOP:
    {
        // HandleShopInteraction: GetItemShopSellPrice; the offer; GetYesNoAnswer. No: the refusal.
        // Yes: RemoveGold(the price): short, NoMoneyEffect and "not enough"; else GetItem, the item
        // consumed and "bought". Then RestoreFromNoMoneyEffect. The function ends, d0-d2 as they
        // were.
        const uint32_t saved_d0 = d0, saved_d1 = d1;
        PushStep([this, saved_d0, saved_d1]
        {
            d0 = saved_d0;
            d1 = saved_d1;
        });
        PushRestoreFromNoMoney();
        PushStep([this, &s = s, item = ram.shop_item]
        {
            if (!answer)
            {
                PushAction(s.actions.at(3));
                return;
            }
            if (!GameRules::RemoveGold(world.State(), static_cast<uint16_t>(d1)))
            {
                PushAction(s.actions.at(2));
                PushNoMoneyEffect();
                return;
            }
            GetItem(item);
            world.Ram().shop_item = 0xFF;
            PushAction(s.actions.at(1));
        });
        PushAsk();
        PushAction(s.actions.at(0));
        Price();
        return;
    }
    case Kind::CHURCH:
    {
        // HandleChurchInteraction: slot 0's sprite (GetSpeakerSpriteId; none leaves d1 as it was)
        // the skeleton priest's or not
        const auto sprite = world.SpeakerSprite(0);
        const uint8_t id = sprite ? *sprite : static_cast<uint8_t>(d1);
        const bool skeleton = id == static_cast<uint8_t>(data.rules.skeleton_priest_sprite);
        push_next();
        PushStep([this, saved_d0 = d0]
        {
            d0 = saved_d0;
            z = false;
        });
        PushAction(s.actions.at(skeleton ? 1 : 0));
        return;
    }
    case Kind::BRANCH:
        goto_label(s.label);
        return;
    case Kind::RETURN:
        return;
    case Kind::IF:
        if (Test(s.test))
        {
            goto_label(s.label);
        }
        else
        {
            push_next();
        }
        return;
    case Kind::ASK:
        // GetYesNoAnswer, then (bcs) the Yes branch or (bcc) the No one, if it has one
        PushStep([this, &s = s, push_next, goto_label]
        {
            if (!s.label.empty() && answer == s.flag)
            {
                goto_label(s.label);
            }
            else
            {
                push_next();
            }
        });
        PushAsk();
        return;
    case Kind::ANSWER:
        push_next();
        if (s.operand.kind == D::Operand::Kind::LOCAL)
        {
            ram.yes_no = static_cast<uint8_t>(d0);
            z = ram.yes_no == 0;
        }
        else if (s.flag)
        {
            ram.yes_no = 0xFF; // st: the flags as they were
        }
        else
        {
            ram.yes_no = 0;
            z = true;
        }
        return;
    case Kind::SET_FLAG:
    {
        push_next();
        const auto flag = static_cast<uint16_t>(Value(s.operand));
        // bset: Z the bit as it was
        z = !state.flags.IsSet(flag);
        state.flags.Set(flag);
        return;
    }
    case Kind::QUEUE_CUTSCENE:
        push_next();
        ram.pending_cutscene = static_cast<uint16_t>(s.operand.value);
        z = ram.pending_cutscene == 0;
        events.push_back({ScriptEvent::Kind::CUTSCENE, ram.pending_cutscene});
        return;
    case Kind::LET:
        push_next();
        if (s.flag)
        {
            // st d0 (the flags as they were) / clr.b d0
            SetLow(d0, s.operand.value ? 0xFF : 0, 0xFF);
            if (!s.operand.value)
            {
                z = true;
            }
        }
        else
        {
            d0 = static_cast<uint32_t>(static_cast<int32_t>(s.operand.value));
            z = s.operand.value == 0;
        }
        return;
    case Kind::CALL:
        // bsr L; beq X: L's Z flag
        PushStep([this, &s = s, push_next, goto_label]
        {
            if (z)
            {
                goto_label(s.label2);
            }
            else
            {
                push_next();
            }
        });
        goto_label(s.label);
        return;
    case Kind::REMOVE_GOLD:
    {
        // RemoveGold: carry (nothing taken) if the amount's above the gold; else taken, Z by its
        // low byte (tst.b d0)
        const auto amount = static_cast<uint16_t>(Value(s.operand));
        const bool paid = GameRules::RemoveGold(state, amount);
        z = paid && (amount & 0xFF) == 0;
        if (!s.label.empty() && paid == s.flag)
        {
            goto_label(s.label);
        }
        else
        {
            push_next();
        }
        return;
    }
    case Kind::TAKE_ITEM:
        // CheckAndConsumeItem (d0, the item the test before loaded): one fewer if any; its last
        // move.l (sp)+,d1 leaves Z by d1
        push_next();
        state.inventory.Consume(static_cast<uint16_t>(d0 & 0x3F));
        z = d1 == 0;
        return;
    case Kind::SET_NUMBER:
        push_next();
        text.SetNumber(static_cast<uint32_t>(s.operand.value));
        z = s.operand.value == 0;
        return;
    case Kind::RANDOM_ACTION:
    {
        // GenerateRandomNumber(the count), the action at that index; the registers as they were
        push_next();
        const uint16_t pick = world.Random(static_cast<uint16_t>(s.actions.size()));
        if (pick >= s.actions.size())
        {
            Fail("random index " + std::to_string(pick) + " past " + function.name + "'s table");
            return;
        }
        PushStep([this, saved_d0 = d0] { d0 = saved_d0; });
        PushAction(s.actions[pick]);
        return;
    }
    case Kind::RESTORE_BGM:
        push_next();
        PushRestoreBgm();
        return;
    case Kind::RESTART_BGM:
        push_next();
        Sound(world.Bgm());
        return;
    case Kind::CLEAR_TEXTBOX:
        push_next();
        ClearTextbox();
        return;
    case Kind::PRICE:
        push_next();
        Price();
        return;
    case Kind::SHOP_ITEM_TEXT:
    {
        push_next();
        const uint8_t item = ram.shop_item;
        SetLow(d0, item, 0xFFFF);
        text.SetTextItem(static_cast<unsigned int>(s.operand.value), item);
        z = item == 0;
        return;
    }
    case Kind::BY_ARTICLE:
    {
        // GetItemArticle (of d0's item), then the action at that form
        push_next();
        const std::size_t form = ItemArticle(static_cast<uint16_t>(d0)) / 2;
        if (form >= s.actions.size())
        {
            Fail("article form " + std::to_string(form) + " past " + function.name + "'s table");
            return;
        }
        PushStep([this, saved_d0 = d0] { d0 = saved_d0; });
        PushAction(s.actions[form]);
        return;
    }
    case Kind::NO_MONEY:
        push_next();
        if (s.flag)
        {
            PushNoMoneyEffect();
        }
        else
        {
            PushRestoreFromNoMoney();
        }
        return;
    case Kind::REMOVE_STATUS:
    {
        // RemoveStatus: bits 3 to 0 cleared (ClearPlayerStatus) as the mask has them; bit 7 the
        // health filled (AddHealth($FFFF))
        push_next();
        const auto mask = static_cast<uint8_t>(Value(s.operand));
        for (int bit = 3; bit >= 0; --bit)
        {
            if (mask & (1 << bit))
            {
                state.status = static_cast<uint8_t>(state.status & ~(1 << bit));
            }
        }
        if (mask & 0x80)
        {
            GameRules::AddHealth(state, 0xFFFF);
        }
        return;
    }
    case Kind::CONSUME_SHOP_ITEM:
        push_next();
        ram.shop_item = 0xFF;
        z = false;
        return;
    case Kind::FADE:
        push_next();
        PushSetPiece({s.flag ? SetPiece::Kind::FADE_IN : SetPiece::Kind::FADE_OUT});
        return;
    case Kind::CURE_PALETTE:
        push_next();
        PushSetPiece({SetPiece::Kind::CURE_PALETTE});
        return;
    case Kind::ISLAND_MAP:
        push_next();
        PushSetPiece({SetPiece::Kind::ISLAND_MAP, s.operand.value});
        return;
    case Kind::SPELLBOOK:
        push_next();
        PushSetPiece({SetPiece::Kind::SPELLBOOK});
        return;
    case Kind::SAVE_GAME:
        push_next();
        PushSetPiece({SetPiece::Kind::SAVE_GAME});
        return;
    case Kind::END_GAME:
        events.push_back({ScriptEvent::Kind::END_GAME});
        Fail("end game");
        return;
    case Kind::SAVE:
        push_next();
        saved.push_back({s.registers, d0, d1});
        return;
    case Kind::RESTORE:
        push_next();
        if (saved.empty())
        {
            Fail("Restore without a Save in " + function.name);
            return;
        }
        if (saved.back().registers & 1)
        {
            d0 = saved.back().d0;
        }
        if (saved.back().registers & 2)
        {
            d1 = saved.back().d1;
        }
        saved.pop_back();
        return;
    }
}
} // namespace dialogue
