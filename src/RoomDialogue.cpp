// RoomSession's dialogue scripts (the scripts design, DS7-DS10): the archive's talk, sign, shop and
// GainItem scripts run by dialogue::ScriptRunner inside the action button's ACTION step (an
// ActionSequence::Run each), in the script textbox (SetScriptText), on the session's game state,
// sounds, random numbers and palette (DialogueScripts: the runner's ScriptWorld), and the set pieces
// the engine has (the shop's no-money darkening and brightening, the fades to and from black, the
// church's cure and the Destel church's book).
#include "RoomSession.h"

#include "PaletteOps.h"

#include "cutscenes/ScriptedCutsceneDialogue.h"
#include "dialogue/ScriptRunner.h"

#include <algorithm>
#include <cstdio>

namespace D = Landstalker::Dialogue;

namespace
{
    std::string Join(const std::vector<std::string>& parts)
    {
        std::string text;
        for (const std::string& part : parts)
        {
            text += (text.empty() ? "" : ", ") + part;
        }
        return text;
    }

    // The palette line of the player's colours (g_Pal2Base)
    constexpr int PLAYER_LINE = 2;

    // The game's SineTable. (The archive's graphics/effects/SineTable.yaml is to take its place here
    // (SB2b), as in the room view's effects; the computed one is equal to every release's.)
    SineTable GameSine()
    {
        SineTable table;
        for (std::size_t angle = 0; angle < SineTable::STEPS; ++angle)
        {
            table.values[angle] = static_cast<int16_t>(VisualEffect::Sine(static_cast<int>(angle)));
        }
        return table;
    }
} // namespace

bool RoomSession::PaletteFlash::OnPlayer() const
{
    return std::any_of(runs.begin(), runs.end(), [](const PaletteRun& run) { return (run.lines >> PLAYER_LINE & 1) != 0; });
}

std::optional<PaletteLine> RoomSession::GetPlayerPaletteFx(const PaletteLine& base) const
{
    const bool flashing = palette_flash && palette_flash->OnPlayer();
    if (!flashing && !sword_colours)
    {
        return std::nullopt;
    }
    PaletteLine line = base;
    if (sword_colours)
    {
        constexpr std::size_t SWORD_SLOT = 13; // g_Pal2Base+$1A
        line.words[SWORD_SLOT] = (*sword_colours)[0];
        line.words[SWORD_SLOT + 1] = (*sword_colours)[1];
    }
    return flashing ? RunLine(line, palette_flash->runs, palette_flash->steps, PLAYER_LINE) : line;
}

class RoomSession::DialogueScripts final : public ActionScripts, public dialogue::ScriptWorld
{
public:
    explicit DialogueScripts(RoomSession* session) : session(session) {}

    RoomSession* session;
    std::shared_ptr<const D::DialogueData> data;
    dialogue::GainItemRules gain_item;
    std::function<uint8_t(uint16_t)> special_sfx;
    dialogue::ScriptText* text = nullptr;
    std::function<void(bool)> running;
    // Who drives the printer (Acquire, Release): the session steps it in its frozen frames while
    // anything holds it (running(true) on the first hold, running(false) as the last goes); the box
    // ticks itself otherwise. Each run releases only what it acquired.
    int acquired = 0;
    bool run_acquired = false;      // The talk's (sign's, shop's) run, runner
    bool print_acquired = false;    // EB_PrintText's run
    bool cutscene_acquired = false; // A cutscene's, from its start to its end (RoomSession::HoldTextbox)
    // The run under way, who speaks in it, and the sounds of its frame
    std::unique_ptr<dialogue::ScriptRunner> runner;
    Speaker speaker;
    bool speaker_set = false;
    std::vector<uint16_t> sounds;
    // NoMoneyDarken's g_FxPaletteStash: the room's colours before the darkening
    PaletteLine stash;
    // CurePaletteEffect's and SpellBook's g_FxSavedPalette (line 0's): the room's colours before the
    // flash
    PaletteLine flash_saved;
    // Those set pieces by the archive's rules (SetRules); none: not one the engine can show, its
    // capability left out
    std::vector<PaletteRun> cure_runs;
    std::shared_ptr<const dialogue::SpellBookEffect> spell_book;

    // ---- ActionScripts

    Run Character(const Speaker& who, std::string& why) override
    {
        // PlayerTalk: a read of the pad before it isn't the talk's (TalkCutscene takes its last one)
        if (text)
        {
            text->ForgetPad();
        }
        if (!Ready(why))
        {
            return {};
        }
        if (who.character >= data->characters.size())
        {
            why = "no character script " + std::to_string(who.character);
            return {};
        }
        dialogue::ScriptContext context;
        context.kind = who.kind == TextRequest::Kind::SIGN ? dialogue::ScriptContext::Kind::SIGN : dialogue::ScriptContext::Kind::TALK;
        Run run = Begin(data->characters[who.character], context, &who, {}, why);
        if (run)
        {
            // (API 12) The talk's (or sign's) hooks, observe-only, as it starts
            const bool sign = who.kind == TextRequest::Kind::SIGN;
            session->DispatchHook("dialogue", {sign ? 1 : 0, who.character});
            if (sign)
            {
                session->DispatchHook("sign", {who.character, who.slot});
            }
            else
            {
                session->DispatchHook("talk", {who.character, who.slot, who.entity});
            }
        }
        return run;
    }

    Run Shop(const Speaker& who, uint16_t original_room, int event, std::optional<int> column, std::string& why) override
    {
        if (!Ready(why))
        {
            return {};
        }
        // FindShopOrError: the room's record
        const auto shop = std::find_if(data->shops.begin(), data->shops.end(), [original_room](const D::Shop& s) { return s.room == original_room; });
        if (shop == data->shops.end())
        {
            why = "no shop record for room " + std::to_string(original_room) + " in dialogue/shops.yaml";
            return {};
        }
        dialogue::ScriptContext context;
        context.kind = dialogue::ScriptContext::Kind::SHOP;
        context.shop = &*shop;
        const D::Action* entry = nullptr;
        if (column)
        {
            // RunShopSpecialItemScript: the first record of the item for the room, or any room
            const uint8_t item = session->actions.Ram().shop_item;
            const auto record = std::find_if(data->special_items.begin(), data->special_items.end(), [&](const D::SpecialItem& r) {
                return r.item == item && (!r.room || *r.room == original_room);
            });
            if (record == data->special_items.end())
            {
                why = "no special item record for item " + std::to_string(item);
                return {};
            }
            const auto it = record->columns.find(*column);
            if (it == record->columns.end() || !it->second.action)
            {
                why = "no special item record's column " + std::to_string(*column) + " for item " + std::to_string(item);
                return {};
            }
            context.record = &*record;
            entry = &*it->second.action;
        }
        else
        {
            const D::Action* actions[] = {&shop->on_enter, &shop->on_leave, &shop->on_pick_up, &shop->on_put_down, &shop->on_steal};
            if (event < 0 || event >= 5)
            {
                why = "no shop event " + std::to_string(event);
                return {};
            }
            entry = actions[event];
        }
        // The item events price the item first (RunShopSpecialItemScript's GetItemShopSellPrice):
        // g_TextItemSlot1 the item, g_PrintNumericDwordValue its price
        std::function<void()> before;
        if (event >= 2)
        {
            before = [this, markup_item = shop->item_markup, markup_life = shop->lifestock_markup]() {
                const uint8_t item = session->actions.Ram().shop_item;
                const auto price = static_cast<int16_t>(ItemPrice(item));
                const auto markup = static_cast<uint8_t>(item == State().rules->life_stock_item ? markup_life : markup_item);
                text->SetTextItem(1, item);
                text->SetNumber(static_cast<uint32_t>((static_cast<int32_t>(price) * markup) >> 4));
            };
        }
        Run run = Begin(*entry, context, &who, std::move(before), why);
        if (run)
        {
            // (API 12) The shop's hooks, observe-only: the event (0 OnEnter... 4 OnSteal), the item
            // (g_ShopItemId: -1 for OnEnter and OnLeave), the room
            const int64_t item = event >= 2 ? session->actions.Ram().shop_item : -1;
            session->DispatchHook("dialogue", {2, original_room});
            session->DispatchHook("shop", {event, item, original_room});
        }
        return run;
    }

    Run GainItem(std::string& why) override
    {
        if (!Ready(why))
        {
            return {};
        }
        dialogue::ScriptContext context;
        context.kind = dialogue::ScriptContext::Kind::SHOP;
        Run run = Begin(D::Action::Jump(D::GAIN_ITEM), context, nullptr, {}, why);
        if (run)
        {
            session->DispatchHook("dialogue", {3, session->actions.Ram().shop_item}); // (API 12)
        }
        return run;
    }

    Run Cutscene(uint16_t id, bool sign, std::function<void()> abandoned, std::string& why) override
    {
        return session->TalkCutscene(id, sign, std::move(abandoned), why);
    }

    std::optional<uint16_t> FoundString(uint16_t index, uint16_t item) override
    {
        if (!data || item >= data->item_articles.size())
        {
            return std::nullopt;
        }
        const uint8_t form = data->item_articles[item];
        if (form % 2 || form / 2u >= data->item_found_offsets.size())
        {
            return std::nullopt;
        }
        return static_cast<uint16_t>(index + data->item_found_offsets[form / 2u]);
    }

    // ---- ScriptWorld

    GameState& State() override { return *session->state; }
    dialogue::ScriptRam& Ram() override { return session->actions.Ram(); }
    void Sound(uint16_t command) override
    {
        sounds.push_back(command);
        if (session->music_clock)
        {
            session->music_clock->Command(static_cast<uint8_t>(command));
        }
    }
    uint8_t Bgm() const override { return session->bgm.value_or(0); }
    bool MusicReady() override { return !session->music_clock || session->music_clock->ChannelDone(0); }
    std::optional<std::vector<uint16_t>> RoomCharacters() override
    {
        const auto& characters = session->entities.GetData().room_characters;
        if (!characters || !session->state)
        {
            return std::nullopt;
        }
        return characters(session->state->original_room);
    }
    std::optional<uint8_t> SpeakerSprite(uint8_t slot) override
    {
        // GetSpeakerSpriteId: the first talkable sprite with the slot, hidden or not; a dbf over its
        // slots with no end test (speakerlookup.asm:6-31), so past the list's end too. (xf stage 3)
        // Its type's low byte the live SpriteType (Dialogue & $3FF, :28): a swap_appearance's, a
        // retype's
        const SpriteList& bodies = session->player.GetSprites();
        const auto& placed = session->room->entities;
        for (std::size_t i = 1; i < bodies.size() && i - 1 < placed.size(); ++i)
        {
            if ((bodies[i].interact & PlayerActions::IF_TALKABLE) && placed[i - 1].dialogue == slot)
            {
                return bodies[i].sprite_type;
            }
        }
        return std::nullopt;
    }
    uint8_t SpriteTalkSfx(uint8_t sprite) override
    {
        const auto& types = session->entities.GetData().types;
        if (!types)
        {
            return 0;
        }
        const auto type = types->find(sprite);
        return type != types->end() ? type->second.talk_sfx : 0;
    }
    uint8_t SpecialCharacterSfx(uint16_t index) override { return special_sfx ? special_sfx(static_cast<uint16_t>(1000 + index)) : 0; }
    uint16_t Random(uint16_t range) override { return static_cast<uint16_t>(session->random.Next(range)); }
    uint16_t ItemPrice(uint8_t item) override
    {
        // GetItemBuyPrice: ItemProperties by the id & the release's mask
        const auto& d = session->entities.GetData();
        if (!d.types || !d.rules || !d.actions)
        {
            return 0;
        }
        const auto type = d.types->find(static_cast<uint16_t>(d.rules->first_item_type + (item & d.actions->shop.item_mask)));
        return type != d.types->end() && type->second.item_properties ? type->second.item_properties->price : 0;
    }
    std::optional<uint16_t> LifeStockSoldFlag() override { return session->room ? session->room->info.lifestock_flag : std::nullopt; }
    dialogue::Capabilities GetCapabilities() const override
    {
        dialogue::Capabilities has;
        has.set(static_cast<std::size_t>(dialogue::Capability::NO_MONEY));
        has.set(static_cast<std::size_t>(dialogue::Capability::FADE));
        // (CB5b) The church's cure (HandleStatusCure's flash), and the Destel church's book
        has.set(static_cast<std::size_t>(dialogue::Capability::CURE_PALETTE), !cure_runs.empty());
        has.set(static_cast<std::size_t>(dialogue::Capability::SPELLBOOK), spell_book != nullptr);
        if (data && !data->item_articles.empty())
        {
            has.set(static_cast<std::size_t>(dialogue::Capability::ITEM_ARTICLES));
            if (!data->item_found_offsets.empty())
            {
                has.set(static_cast<std::size_t>(dialogue::Capability::ITEM_FOUND_STRING));
            }
        }
        return has;
    }
    bool StepSetPiece(const dialogue::SetPiece& piece, int frame) override
    {
        using Kind = dialogue::SetPiece::Kind;
        switch (piece.kind)
        {
        case Kind::NO_MONEY_DARKEN:
        case Kind::NO_MONEY_BRIGHTEN:
            return StepNoMoney(piece.kind == Kind::NO_MONEY_DARKEN, frame);
        case Kind::FADE_OUT:
            // FadeToBlack: InitFadeToBlackParams, 7 steps a level darker each (DarkenActivePalette),
            // Sleep(1) after each
            if (frame >= FADE_STEPS * 2)
            {
                return false;
            }
            session->SetDarkness(std::min(frame / 2 + 1, FADE_STEPS), true); // All 64 colours, the HUD's too
            return true;
        case Kind::FADE_IN:
            // FadeFromBlack: InitFadeFromBlackParams (6 levels dark), 7 steps a level lighter
            if (frame >= FADE_STEPS * 2)
            {
                return false;
            }
            session->SetDarkness(std::max(FADE_STEPS - 1 - frame / 2, 0), true);
            return true;
        case Kind::CURE_PALETTE:
            return StepCurePalette(frame);
        case Kind::SPELLBOOK:
            return StepSpellBook(frame);
        default:
            // (The capability check keeps the others out)
            return false;
        }
    }

    // EB_PrintText's run: the string queued (ReloadTextbox, PrintStringInstantly), then the box's
    // frames until it's idle
    Run PrintText(uint16_t id)
    {
        auto started = std::make_shared<bool>(false);
        return [this, id, started](const Joypad& live, ActionSequence::Frame& frame) {
            if (!*started)
            {
                *started = true;
                Drop();
                DropPrint();
                Acquire();
                print_acquired = true;
                text->PrintTextInstantly(id);
                TextRequest request;
                request.kind = TextRequest::Kind::PRINT_TEXT;
                request.string_id = id;
                frame.texts.push_back(std::move(request));
            }
            if (text->Busy() && text->Step(Pad(live)))
            {
                return true;
            }
            DropPrint();
            return false;
        };
    }

    // ---- The runs

    bool Ready(std::string& why) const
    {
        if (!data)
        {
            why = "no dialogue scripts (the archive's dialogue/)";
        }
        else if (!text)
        {
            why = "no textbox for the scripts";
        }
        else if (!session->state || !session->state->rules)
        {
            why = "no game state";
        }
        else if (!session->room)
        {
            why = "no room";
        }
        return why.empty();
    }

    // The entry's run (RunTextCmd), its speaker as GetSpeakerCharacter left them; before runs as it
    // starts (the shop's pricing). None if the capability check refuses it.
    Run Begin(const D::Action& entry, const dialogue::ScriptContext& context, const Speaker* who, std::function<void()> before,
              std::string& why)
    {
        const std::vector<std::string> missing = dialogue::ScriptRunner::Missing(*data, gain_item, entry, context, GetCapabilities());
        if (!missing.empty())
        {
            why = "it needs " + Join(missing);
            return {};
        }
        struct Start
        {
            bool started = false;
        };
        auto start = std::make_shared<Start>();
        const std::optional<Speaker> speaking = who ? std::optional<Speaker>(*who) : std::nullopt;
        return [this, start, entry, context, speaking, before](const Joypad& live, ActionSequence::Frame& frame) {
            if (!start->started)
            {
                start->started = true;
                Drop();
                DropPrint();
                runner = std::make_unique<dialogue::ScriptRunner>(*data, gain_item, *text, *this);
                speaker_set = speaking.has_value();
                speaker = speaking.value_or(Speaker{});
                if (speaking)
                {
                    // GetSpeakerCharacter: g_SpeakerCharId and g_CurrentTextItem, the voice
                    text->SetTextItem(0, speaking->character);
                    text->SetTalkSound(speaking->sfx);
                }
                Acquire();
                run_acquired = true;
                if (before)
                {
                    before();
                }
                if (!runner->Start(entry, context))
                {
                    Log("A dialogue script didn't start: " + runner->Error());
                    Drop();
                    return false;
                }
            }
            const dialogue::ScriptRunner::Yield yield = runner->Tick(Pad(live));
            Record(frame);
            if (yield == dialogue::ScriptRunner::Yield::FRAME)
            {
                return true;
            }
            if (yield == dialogue::ScriptRunner::Yield::UNSUPPORTED)
            {
                Log("A dialogue script stopped: " + runner->Error());
            }
            else if (yield == dialogue::ScriptRunner::Yield::END_GAME)
            {
                Log("A dialogue script ends the game (EndGame), which the engine doesn't: it stops there");
            }
            Drop();
            return false;
        };
    }

    // What the frame of the run did, for the record: its strings (as TextRequests) and sounds
    void Record(ActionSequence::Frame& frame)
    {
        for (const dialogue::ScriptEvent& e : runner->TakeEvents())
        {
            if (e.kind != dialogue::ScriptEvent::Kind::STRING)
            {
                continue;
            }
            TextRequest request;
            request.kind = speaker_set ? speaker.kind : TextRequest::Kind::GAIN_ITEM;
            request.string_id = static_cast<uint16_t>(e.value);
            request.talk_sfx = e.sfx;
            request.slot = speaker.slot;
            request.entity = speaker.entity;
            if (speaker_set)
            {
                request.speaker = speaker.character;
            }
            // The shops' item is the second text item (GetItemShopSellPrice's), GainItem's the first
            request.item = request.kind == TextRequest::Kind::SHOP ? e.items[1] : request.kind == TextRequest::Kind::GAIN_ITEM ? e.items[0] : 0;
            if (request.kind != TextRequest::Kind::SHOP && request.kind != TextRequest::Kind::GAIN_ITEM)
            {
                request.item.reset();
            }
            if (e.number != 0 || request.kind == TextRequest::Kind::SHOP)
            {
                request.number = e.number;
            }
            frame.texts.push_back(std::move(request));
        }
        for (const uint16_t sound : sounds)
        {
            frame.sounds.push_back(static_cast<uint8_t>(sound));
        }
        sounds.clear();
    }

    // The printer held (the first hold: the session steps it) and let go (the last: the box ticks
    // itself again)
    void Acquire()
    {
        if (acquired++ == 0 && running)
        {
            running(true);
        }
    }
    void Release()
    {
        if (acquired > 0 && --acquired == 0 && running)
        {
            running(false);
        }
    }

    // The joypad as the text reads it
    static dialogue::TextPad Pad(const Joypad& live)
    {
        return dialogue::TextPad{live.a, live.b, live.c, live.left, live.right, live.up, live.down, live.start};
    }

    // The talk run's end (or its loss): its hold on the printer let go
    void Drop()
    {
        runner.reset();
        if (run_acquired)
        {
            run_acquired = false;
            Release();
        }
        sounds.clear();
    }
    // EB_PrintText's run's end (or its loss)
    void DropPrint()
    {
        if (print_acquired)
        {
            print_acquired = false;
            Release();
        }
    }
    // Every run lost (a room left from outside the game): one cut off mid-way leaves no box behind,
    // as a fresh room would show it (the printer's Abort: nothing queued goes on printing, self-ticked,
    // in the next room)
    void DropAll()
    {
        const bool cut = run_acquired || print_acquired;
        Drop();
        DropPrint();
        if (cut && text)
        {
            text->Abort();
        }
    }

    void Log(const std::string& message) const
    {
        if (const auto& log = session->entities.GetData().log)
        {
            log(message);
        }
    }

    // What the set pieces run by, from the scripts' data: each the engine can't show is logged, and
    // leaves the entries that reach it their placeholder
    void SetRules()
    {
        cure_runs.clear();
        spell_book.reset();
        if (!data)
        {
            return;
        }
        std::string why;
        if (auto runs = dialogue::MakeCureRuns(data->rules.cure_palette, why))
        {
            cure_runs = std::move(*runs);
        }
        else
        {
            Log(std::string(D::RULES_FILE) + ": " + why + ": the church's cure isn't run");
        }
        if (auto effect = dialogue::SpellBookEffect::Make(data->rules.spell_book, GameSine(), why))
        {
            spell_book = std::make_shared<const dialogue::SpellBookEffect>(std::move(*effect));
        }
        else
        {
            Log(std::string(D::RULES_FILE) + ": " + why + ": the Spell Book isn't run");
        }
    }

    // A flash's colours after steps of its runs (_palIterate: lines' colours 1-14 of the base, shown at
    // once: CopyBasePaletteToActivePalette), on the lines the engine shows: the room's (0:
    // PaletteAnimator's base) and the player's (2: GetPlayerPaletteFx)
    void ShowFlash(const std::vector<PaletteRun>& runs, int steps)
    {
        session->palette_flash = PaletteFlash{runs, steps};
        session->events.player_palette_changed |= session->palette_flash->OnPlayer();
        session->events.palette_changed |= session->palettes.SetBase(RunLine(flash_saved, runs, steps, 0));
    }
    // _restoreVDPState: the saved colours back
    void EndFlash()
    {
        session->events.player_palette_changed |= session->palette_flash && session->palette_flash->OnPlayer();
        session->palette_flash.reset();
        session->events.palette_changed |= session->palettes.SetBase(flash_saved);
    }

    // CurePaletteEffect: _saveVDPState's FlushDMACopyQueue (a frame), its runs' steps, each with its
    // Sleep after, then _restoreVDPState's (a frame)
    bool StepCurePalette(int frame)
    {
        int restore_frame = 1;
        for (const PaletteRun& run : cure_runs)
        {
            restore_frame += run.Frames();
        }
        if (frame == 0)
        {
            flash_saved = session->palettes.GetBase();
        }
        else if (frame < restore_frame)
        {
            const int steps = StepsOnFrame(cure_runs, frame - 1);
            if (steps != StepsOnFrame(cure_runs, frame - 2))
            {
                ShowFlash(cure_runs, steps);
            }
        }
        else if (frame == restore_frame)
        {
            EndFlash();
        }
        return frame <= restore_frame;
    }

    // SpellBook, its frames as SpellBookEffect has them: the pad isn't read and no random number drawn.
    // (The game takes some frames more before the first, to build the wave: none on any release until
    // they are measured; they would go here (SB6, ScreenLag's SPELLBOOK_BUILD).)
    bool StepSpellBook(int frame)
    {
        const dialogue::SpellBookEffect& effect = *spell_book;
        if (frame == 0)
        {
            flash_saved = session->palettes.GetBase();
        }
        else if (frame < effect.RestoreFrame())
        {
            if (effect.Steps(frame) != effect.Steps(frame - 1))
            {
                ShowFlash(effect.Runs(), effect.Steps(frame));
            }
        }
        else if (frame == effect.RestoreFrame())
        {
            EndFlash();
        }
        session->screen_wave.reset();
        if (effect.Rippling(frame))
        {
            session->screen_wave = dialogue::ScreenWave{spell_book, frame};
        }
        return frame < effect.Frames();
    }

    // NoMoneyDarken (with NoMoneyEffect's sound first) and NoMoneyBrighten (with
    // RestoreFromNoMoneyEffect's sound and RestartBGM after): _saveVDPState's FlushDMACopyQueue (a
    // frame), four steps of (1,1,1) on line 0's colours 1-14 (the base, shown at once), each with
    // Sleep(2) after, then _restoreVDPState's (a frame). The darkening leaves the darkened colours as
    // the base (the original stashed); the brightening brings the stash back as the bound, and the
    // base to it.
    static constexpr int NO_MONEY_STEPS = 4;
    static constexpr int NO_MONEY_SLEEP = 3; // Sleep(2)
    static constexpr int FADE_STEPS = 7;
    bool StepNoMoney(bool darken, int frame)
    {
        const D::NoMoney& sounds_of = data->rules.no_money;
        const int restore_frame = 1 + NO_MONEY_STEPS * NO_MONEY_SLEEP;
        if (frame == 0)
        {
            if (darken)
            {
                Sound(static_cast<uint16_t>(sounds_of.stop_sound));
            }
            return true;
        }
        if (frame < restore_frame)
        {
            if ((frame - 1) % NO_MONEY_SLEEP == 0)
            {
                const PaletteLine colours = session->palettes.GetBase();
                if (darken && frame == 1)
                {
                    stash = colours;
                }
                session->events.palette_changed =
                    session->palettes.SetBase(NoMoneyStep(colours, darken, stash)) || session->events.palette_changed;
            }
            return true;
        }
        if (frame == restore_frame)
        {
            if (!darken)
            {
                session->events.palette_changed = session->palettes.SetBase(stash) || session->events.palette_changed;
            }
            return true;
        }
        if (!darken)
        {
            Sound(static_cast<uint16_t>(sounds_of.restore_sound));
            Sound(Bgm());
        }
        return false;
    }
};

void RoomSession::DialogueDelete::operator()(DialogueScripts* p) const { delete p; }

// The cutscene dialogue the session runs at the cutscene runner's seam (the real cutscene dialogue
// design §3.3): cutscene::ScriptedCutsceneDialogue over the talks' script world (DialogueScripts:
// the game state, the script RAM and its Yes/No latch, the sounds, the random numbers) and the
// script textbox, made as both are there (again when either changes), its host the session: the
// printer's holds, the Lua dialogue hook (kind 4), the strings of each frame (the tick's events, or
// a talk-queued cutscene's talk frame), the log. Without the dialogue scripts or the textbox, a
// cutscene with a dialogue is refused (Missing), and a dialogue asked for anyway (a Lua body's)
// faults its cutscene.
class RoomSession::CutsceneBox final : public cutscene::CutsceneDialogue, private cutscene::ScriptedCutsceneDialogue::Host
{
public:
    explicit CutsceneBox(RoomSession* session) : session(session) {}

    RoomSession* session;
    // A talk-queued cutscene's frame (RouteCutsceneTexts): its strings go there, else to the tick's
    ActionSequence::Frame* frame = nullptr;

    // The data or the textbox changed: a run under way dropped, the dialogue made afresh on its next
    // use, the capability check's answers forgotten
    void Reset()
    {
        Drop();
        scripted.reset();
        missing.clear();
    }

    // A run under way dropped (its hold let go): true if there was one
    bool Drop()
    {
        if (!scripted || !scripted->Running())
        {
            return false;
        }
        scripted->Drop();
        return true;
    }

    std::optional<uint16_t> Current() const
    {
        return scripted && scripted->Running() ? current : std::nullopt;
    }

    std::string Missing(std::optional<uint16_t> id) const override
    {
        const DialogueScripts* d = session->dialogue_scripts.get();
        if (!d || !d->data)
        {
            return "no dialogue scripts (the archive's dialogue/)";
        }
        if (!d->text)
        {
            return "no textbox for the dialogue scripts";
        }
        const std::size_t count = d->data->cutscenes.size();
        if (id)
        {
            if (*id >= count)
            {
                return "no cutscene dialogue " + std::to_string(*id) + " (dialogue/cutscene_dialogue.yaml has " + std::to_string(count) + ")";
            }
            return Entry(*id);
        }
        // A computed id: any entry it may name
        for (std::size_t k = 0; k < count; ++k)
        {
            if (const std::string why = Entry(k); !why.empty())
            {
                char name[24];
                std::snprintf(name, sizeof name, "$%03zX", k);
                return std::string("entry ") + name + " " + why;
            }
        }
        return {};
    }

    void Begin(const cutscene::DialogueRequest& request) override
    {
        error.clear();
        current = request.id;
        const DialogueScripts* d = session->dialogue_scripts.get();
        if (!d || !d->data || !d->text)
        {
            error = d && d->data ? "no textbox for the dialogue scripts" : "no dialogue scripts (the archive's dialogue/)";
            Log("A cutscene dialogue didn't run: " + error);
            return;
        }
        if (!scripted)
        {
            DialogueScripts& w = session->EnsureDialogueScripts();
            Host* host = this;
            scripted = std::make_unique<cutscene::ScriptedCutsceneDialogue>(*w.data, w.gain_item, *w.text, w, host);
        }
        session->dialogue_scripts->session = session;
        scripted->Begin(request);
    }
    bool Tick(const Joypad& pad) override
    {
        if (!error.empty() || !scripted)
        {
            return true;
        }
        session->dialogue_scripts->session = session;
        return scripted->Tick(pad);
    }
    cutscene::DialogueResult Result() const override
    {
        if (!error.empty() || !scripted)
        {
            return {std::nullopt, error};
        }
        return scripted->Result();
    }

private:
    // ---- ScriptedCutsceneDialogue::Host
    void Acquire() override { session->EnsureDialogueScripts().Acquire(); }
    void Release() override { session->EnsureDialogueScripts().Release(); }
    void Hook(uint16_t id, int item) override
    {
        // (API 15) The dialogue hook's kind 4: a cutscene dialogue, the item whose post-use runs it
        session->DispatchHook("dialogue", {4, id, item});
    }
    void Record(std::vector<TextRequest> texts) override
    {
        std::vector<TextRequest>& to = frame ? frame->texts : session->events.texts;
        to.insert(to.end(), std::make_move_iterator(texts.begin()), std::make_move_iterator(texts.end()));
        // The script world's sounds of the frame, where the cutscene's own go (already sent to the
        // music clock)
        DialogueScripts& d = session->EnsureDialogueScripts();
        for (const uint16_t sound : d.sounds)
        {
            session->QueueActionSound(static_cast<uint8_t>(sound));
        }
        d.sounds.clear();
    }
    void Log(const std::string& message) override
    {
        if (const auto& log = session->entities.GetData().log)
        {
            log(message);
        }
    }

    // The capability check of entry k, as a cutscene dialogue (ScriptRunner::Missing), once
    const std::string& Entry(std::size_t k) const
    {
        const DialogueScripts& d = *session->dialogue_scripts;
        if (missing.size() != d.data->cutscenes.size())
        {
            missing.assign(d.data->cutscenes.size(), std::nullopt);
        }
        if (!missing[k])
        {
            dialogue::ScriptContext context;
            context.kind = dialogue::ScriptContext::Kind::CUTSCENE;
            const std::vector<std::string> needs = dialogue::ScriptRunner::Missing(*d.data, d.gain_item, d.data->cutscenes[k], context, d.GetCapabilities());
            missing[k] = needs.empty() ? std::string() : "needs " + Join(needs);
        }
        return *missing[k];
    }

    std::unique_ptr<cutscene::ScriptedCutsceneDialogue> scripted;
    mutable std::vector<std::optional<std::string>> missing;
    std::string error;
    std::optional<uint16_t> current;
};

void RoomSession::CutsceneDelete::operator()(CutsceneBox* p) const { delete p; }

RoomSession::DialogueScripts& RoomSession::EnsureDialogueScripts()
{
    if (!dialogue_scripts)
    {
        dialogue_scripts.reset(new DialogueScripts(this));
    }
    return *dialogue_scripts;
}

cutscene::CutsceneDialogue& RoomSession::DialogueSeam()
{
    if (!cutscene_box)
    {
        cutscene_box.reset(new CutsceneBox(this));
    }
    cutscene_box->session = this;
    return *cutscene_box;
}

dialogue::ScriptText* RoomSession::ScriptTextbox() const
{
    return dialogue_scripts ? dialogue_scripts->text : nullptr;
}

void RoomSession::HoldTextbox(bool hold)
{
    DialogueScripts& d = EnsureDialogueScripts();
    if (hold == d.cutscene_acquired)
    {
        return;
    }
    d.cutscene_acquired = hold;
    if (hold)
    {
        d.Acquire();
    }
    else
    {
        d.Release();
    }
}

bool RoomSession::DropCutsceneDialogue()
{
    return cutscene_box && cutscene_box->Drop();
}

std::optional<uint16_t> RoomSession::CutsceneDialogueId() const
{
    return cutscene_box ? cutscene_box->Current() : std::nullopt;
}

std::optional<std::size_t> RoomSession::CutsceneDialogueCount() const
{
    if (!dialogue_scripts || !dialogue_scripts->data)
    {
        return std::nullopt;
    }
    return dialogue_scripts->data->cutscenes.size();
}

void RoomSession::RouteCutsceneTexts(ActionSequence::Frame* frame)
{
    DialogueSeam();
    cutscene_box->frame = frame;
}

void RoomSession::SetDialogue(std::shared_ptr<const Landstalker::Dialogue::DialogueData> data, dialogue::GainItemRules gain_item,
                              std::function<uint8_t(uint16_t)> special_sfx)
{
    DialogueScripts& d = EnsureDialogueScripts();
    if (cutscene_box)
    {
        cutscene_box->Reset();
    }
    d.Drop();
    d.data = std::move(data);
    d.gain_item = std::move(gain_item);
    d.special_sfx = std::move(special_sfx);
    d.SetRules();
}

void RoomSession::SetScriptText(dialogue::ScriptText* text, std::function<void(bool running)> running)
{
    DialogueScripts& d = EnsureDialogueScripts();
    if (cutscene_box)
    {
        cutscene_box->Reset();
    }
    d.DropAll();
    d.text = text;
    d.running = std::move(running);
    if (d.acquired > 0 && d.running)
    {
        // (A cutscene's hold, kept across: the new box is the session's to step too)
        d.running(true);
    }
}

void RoomSession::BindPrintText()
{
    behaviours.SetPrintTextHost([this]() -> std::string {
        if (!dialogue_scripts || !dialogue_scripts->text)
        {
            return "no script textbox";
        }
        if (!dialogue_scripts->text->PrintsInstantly())
        {
            return "the script textbox can't print at once";
        }
        return {};
    });
}

void RoomSession::StartPrintText()
{
    // UpdateEntities stopped inside EB_PrintText: its frames (the session's ACTION step), then the
    // entity's tick past its record, and the entities after it
    const uint16_t id = behaviours.GetSuspended()->string;
    dialogue_scripts->session = this;
    actions.Sequence().Clear();
    actions.Sequence().Run(dialogue_scripts->PrintText(id), "print text");
    pause = Pause::ACTION;
    step_frame = 0;
    resume_text = true;
    steps.push_back({Step::Kind::ACTION, 0});
    if (StepAction())
    {
        return;
    }
    steps.clear();
    pause = Pause::NONE;
    resume_text = false;
    ResumeAfterText();
}

void RoomSession::ResumeAfterText()
{
    SpriteList& bodies = player.GetSprites();
    PendingHit& hit = player.GetPendingHit();
    const auto cells = [&map = room->map](int x, int y) { return map.GetHeightmapCell(x, y); };
    const std::optional<std::size_t> stopped =
        behaviours.Resume(EntityBehaviours::ResumeMode::NORMAL, bodies, cells, random, hit, player.GetRules());
    if (stopped)
    {
        OnEntitiesStopped(*stopped);
        return;
    }
    AfterEntities();
}

ActionScripts* RoomSession::Scripts()
{
    if (!dialogue_scripts)
    {
        return nullptr;
    }
    dialogue_scripts->session = this;
    return dialogue_scripts.get();
}

bool RoomSession::DropScripts()
{
    if (dialogue_scripts)
    {
        dialogue_scripts->DropAll();
    }
    // A flash cut short (the room left from outside the game): the player's colours are to be put back
    // (the room's come with its load)
    const bool player_flashed = palette_flash && palette_flash->OnPlayer();
    palette_flash.reset();
    screen_wave.reset();
    return player_flashed;
}
