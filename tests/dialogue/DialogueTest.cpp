// tests/dialogue/DialogueTest.cpp: the textbox printer (src/dialogue/TextPrinter.h) and the dialogue
// script runner (src/dialogue/ScriptRunner.h), headless, on each release's archive (dialogue scripts
// design §4, DS4 and DS5):
// - the printer's frame counts: LoadTextboxGraphics 3, OpenTextbox 2, ClearTextbox 2 (0 with the box
//   down), one more each with block copies pending where the release's ClearTextboxTiles waits for
//   them (US, EUR, DE, FR: never JP, BETA), a glyph a frame, a wait its frames;
// - the Yes/No prompt: no answer on its first frame, fresh presses only, B (first) answers No
//   silently, A or C where the arrow is with the confirm sound, Left and Right silent, moving the
//   arrow and restarting its blink (16 frames on, 16 off); its layout per release (DE's No, JP's Y);
// - the speaker name per release (JP, BETA: the name only; FR, DE: the items from the first again);
// - the runner's semantics on made-up scripts: the word's bit 14 before bit 13, action 7's last
//   write winning, a ProgressDependent's backwards signed scan (none: nothing, the function ends),
//   SetFlag's first and second time, an Ask loop leaving only on Yes, a Call's result (If, Answer),
//   Let across FallsInto and Branch, TakeItem never below 0, RemoveGold of the number then of all the
//   gold, the Shop (bought, refused, no money with its set pieces and latch), a box left up carried
//   over, ReceiveItem/ReceiveGold, Sleep n = n + 1 frames, RestoreBGM's wait, the capability check;
// - every entry of the archive (the characters, the cutscene dialogues, each shop's five actions,
//   each special record's three) run to its end, or refused by the capability check, under answer
//   patterns, with each ProgressDependent record's state.
//
// Usage: dialogue_test REL=ARCHIVE... (REL: US EUR DE FR JP BETA)
#include "dialogue/ScriptRunner.h"
#include "dialogue/TextPrinter.h"

#include "AssetSource.h"
#include "GameRandom.h"
#include "NewGame.h"
#include "TextEncoding.h"
#include "state/GameRules.h"

#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace
{
namespace D = Landstalker::Dialogue;
using dialogue::ScriptRunner;
using dialogue::TextPad;
using dialogue::TextPrinter;

int failures = 0, checks = 0;
std::string current;
#define CHECK_MSG(cond, msg)                                                                                           \
    do                                                                                                                 \
    {                                                                                                                  \
        ++checks;                                                                                                      \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            ++failures;                                                                                                \
            if (failures < 300)                                                                                        \
                std::printf("FAIL %s %s:%d: %s\n", current.c_str(), __FILE__, __LINE__, std::string(msg).c_str());   \
        }                                                                                                              \
    } while (0)
#define CHECK(cond) CHECK_MSG(cond, #cond)
#define CHECK_EQ(a, b) CHECK_MSG((a) == (b), std::string(#a " == " #b ": ") + std::to_string(a) + " vs " + std::to_string(b))

struct Release
{
    std::string name;
    std::shared_ptr<const AssetSource> assets;
    std::shared_ptr<const TextFont> font;
};

std::shared_ptr<const TextFont> MakeFont(const AssetSource& assets)
{
    auto font = std::make_shared<TextFont>(16, 15);
    assets.GetTextEncoding().MergeMainFont(*font, assets.GetTileImages("MainFont"));
    return font;
}

// Steps until idle (or limit frames), the pad given by frame; the frames taken
int Run(TextPrinter& p, const std::function<TextPad(int)>& pad = {}, int limit = 100000)
{
    int n = 0;
    while (n < limit && p.Step(pad ? pad(n) : TextPad{}))
    {
        ++n;
    }
    return n;
}

GameText Digits(const char* s)
{
    return TextFromUtf8(s);
}

int Printable(const GameText& text)
{
    int n = 0;
    for (const auto& c : text)
    {
        n += c.control ? 0 : 1;
    }
    return n;
}

// ---------------------------------------------------------------------------
// DS4: the printer

void CheckPrinterFrames(const Release& r)
{
    current = r.name + " printer frames";
    const bool waits = r.name != "JP" && r.name != "BETA";
    for (const bool pending : {false, true})
    {
        const int extra = pending && waits ? 1 : 0;
        const auto make = [&]
        {
            auto p = std::make_unique<TextPrinter>(r.assets, r.font);
            if (pending)
            {
                p->SetBlockCopiesPending([] { return true; });
            }
            return p;
        };
        CHECK_EQ(make()->GetRules().textbox_waits_for_block_copies, waits);
        // (M0) The textbox's sprite mask: TextBoxSprites' sprite 4 (line 161), every release
        CHECK_EQ(make()->GetRules().textbox_sprite_mask_y, 0x121);
        {
            auto p = make();
            p->LoadTextboxGraphics();
            CHECK_EQ(Run(*p), 3 + extra);
            CHECK(p->BoxVisible() && p->BoxUp());
            p->OpenTextbox();
            CHECK_EQ(Run(*p), 2 + extra);
            CHECK(p->BoxVisible());
            p->ClearTextbox();
            CHECK_EQ(Run(*p), 2 + extra);
            CHECK(!p->BoxVisible() && !p->BoxUp());
            p->ClearTextbox();
            CHECK_EQ(Run(*p), 0);
            // OpenTextbox doesn't bring the box up (the game's: only LoadTextboxGraphics does)
            p->OpenTextbox();
            CHECK_EQ(Run(*p), 2 + extra);
            CHECK(!p->BoxVisible() && !p->BoxUp());
            p->Wait(7);
            CHECK_EQ(Run(*p), 7);
            // A glyph a frame: the box brought up first
            p->DisplayText(Digits("12 34"));
            CHECK_EQ(Run(*p), 3 + extra + 5);
            p->DisplayText(Digits("12"));
            CHECK_EQ(Run(*p), 2);
            CHECK(!p->Busy());
        }
    }
}

struct Prompt
{
    int frames = 0;
    std::optional<bool> answer;
    std::vector<uint8_t> sounds;
    std::vector<std::optional<TextPrinter::Cursor>> cursors;
};

// A Yes/No prompt from a box with a line printed, the pad given by the prompt's frame
Prompt RunPrompt(const Release& r, const std::function<TextPad(int)>& pad, int limit = 400)
{
    TextPrinter p(r.assets, r.font);
    Prompt out;
    p.SetSoundHandler([&](uint8_t s) { out.sounds.push_back(s); });
    p.DisplayText(Digits("1"));
    Run(p);
    p.YesNo();
    int n = 0;
    while (n < limit && p.Step(pad(n)))
    {
        out.cursors.push_back(p.GetYesNoCursor());
        ++n;
    }
    out.frames = n;
    out.answer = p.TakeAnswer();
    return out;
}

void CheckPrompt(const Release& r)
{
    current = r.name + " prompt";
    const auto yn = TextPrinter(r.assets, r.font).GetRules().yes_no;
    // The layout, as each release's YesNoPrompt has it
    const int no_x = r.name == "DE" ? 0x128 : 0x120;
    const int y = r.name == "JP" ? 0x128 : 0x124;
    CHECK_EQ(yn.cursor_yes_x, 0xD0);
    CHECK_EQ(yn.cursor_no_x, no_x);
    CHECK_EQ(yn.cursor_y, y);
    CHECK_EQ(yn.no_x, r.name == "DE" ? 0xA8 : 0xA0);
    CHECK_EQ(yn.confirm_sound, 0x68);
    const TextPad none{};
    TextPad a{}, b{}, ab{}, right{}, left{}, c{};
    a.a = true;
    b.b = true;
    ab.a = ab.b = true;
    right.right = true;
    left.left = true;
    c.c = true;
    // Yes and No printed at once: a frame each (the instant print's copy), then the prompt's first
    // frame, which can't answer
    {
        // The first read (frame 3) can't answer either: its fresh-press mask starts at 0
        const auto first = RunPrompt(r, [&](int n) { return n == 3 ? a : none; }, 100);
        CHECK(!first.answer);
        const auto p = RunPrompt(r, [&](int n) { return n == 4 ? a : none; });
        CHECK_EQ(p.frames, 4);
        CHECK(p.answer == std::optional<bool>(true));
        CHECK(p.sounds == std::vector<uint8_t>{static_cast<uint8_t>(yn.confirm_sound)});
        CHECK(p.cursors.size() == 4 && p.cursors[2] && p.cursors[2]->x == 0xD0 && p.cursors[2]->y == 1 + y);
    }
    {
        // Pressed on the prompt's first frame and held: never fresh
        const auto p = RunPrompt(r, [&](int n) { return n >= 2 ? a : none; }, 100);
        CHECK_EQ(p.frames, 100);
        CHECK(!p.answer);
        // Let go, then pressed again: answered
        const auto q = RunPrompt(r, [&](int n) { return n >= 2 && n < 10 ? a : n == 12 ? c : none; });
        CHECK_EQ(q.frames, 12);
        CHECK(q.answer == std::optional<bool>(true));
    }
    {
        // B: No, silently; B wins over A on the same frame
        const auto p = RunPrompt(r, [&](int n) { return n == 4 ? b : none; });
        CHECK(p.answer == std::optional<bool>(false) && p.sounds.empty());
        const auto q = RunPrompt(r, [&](int n) { return n == 4 ? ab : none; });
        CHECK(q.answer == std::optional<bool>(false) && q.sounds.empty());
    }
    {
        // Right moves the arrow to No, silently; A there answers No with the sound
        const auto p = RunPrompt(r, [&](int n) { return n == 4 ? right : n == 6 ? a : none; });
        CHECK(p.answer == std::optional<bool>(false));
        CHECK(p.sounds == std::vector<uint8_t>{static_cast<uint8_t>(yn.confirm_sound)});
        CHECK(p.cursors.size() == 6 && p.cursors[4] && p.cursors[4]->x == no_x);
        // Left brings it back
        const auto q = RunPrompt(r, [&](int n) { return n == 4 ? right : n == 5 ? left : n == 7 ? a : none; });
        CHECK(q.answer == std::optional<bool>(true));
    }
    {
        // The blink: 16 frames shown, 16 hidden (8 a frame on its byte); a move restarts it
        const auto p = RunPrompt(r, [&](int n) { return n == 40 ? right : none; }, 80);
        int shown = 0;
        for (int n = 3; n < 3 + 32; ++n)
        {
            shown += p.cursors[n] ? 1 : 0;
        }
        CHECK_EQ(shown, 16);
        CHECK(!p.cursors[18] && p.cursors[17]);
        CHECK(p.cursors[40] && p.cursors[40]->x == no_x);
        // Held right at the No end: no restart
        const auto q = RunPrompt(r, [&](int n) { return n >= 3 ? right : none; }, 40);
        CHECK(q.cursors[4] && !q.cursors[19]);
    }
}

// JP and BETA: the name alone; the others: on a fresh line, the talk character and a space; FR and DE
// pop the items from the first again
void CheckSpeakerName(const Release& r)
{
    current = r.name + " speaker name";
    const auto form = TextPrinter(r.assets, r.font).GetRules().speaker_name;
    const bool name_only = r.name == "JP" || r.name == "BETA";
    const bool resets = r.name == "FR" || r.name == "DE";
    CHECK(form.newline == !name_only && form.talk_mode == !name_only && form.reset_items == resets);
    // Two characters whose names differ in length
    uint16_t first = 0, second = 1;
    for (uint16_t ch = 1; ch < 60; ++ch)
    {
        if (Printable(r.assets->GetCharacterName(ch)) != Printable(r.assets->GetCharacterName(first)))
        {
            second = ch;
            break;
        }
    }
    const uint16_t item = 0;
    TextPrinter p(r.assets, r.font);
    p.SetTextItem(0, first);
    p.SetTextItem(1, second);
    p.LoadTextboxGraphics();
    Run(p);
    GameText text{TextChar::Ctrl(TextChar::Control::INSERT_ITEM_NAME), TextChar::Ctrl(TextChar::Control::INSERT_SPEAKER_NAME)};
    (void)item;
    p.DisplayText(text);
    const int frames = Run(p);
    const int item_glyphs = Printable(r.assets->GetItemOrMenuString(first));
    const int name_glyphs = Printable(r.assets->GetCharacterName(resets ? first : second));
    CHECK_EQ(frames, item_glyphs + name_glyphs + (name_only ? 0 : 2));
    if (resets)
    {
        // The cursor put at 0 first: the name's glyphs from x 0
        CHECK(p.GetCursorX() > 0);
    }
}

// ---------------------------------------------------------------------------
// DS5: the runner

struct TestWorld : dialogue::ScriptWorld
{
    std::shared_ptr<GameState> state;
    dialogue::ScriptRam ram;
    std::vector<uint16_t> sounds;
    uint8_t bgm = 0x21;
    int music_busy = 0; // Frames of RestoreBGM's wait before the driver's ready
    std::optional<std::vector<uint16_t>> characters;
    std::map<uint8_t, uint8_t> slot_sprites;
    std::map<uint8_t, uint8_t> sprite_sfx;
    GameRandom rng{0x1234};
    std::map<uint8_t, uint16_t> prices;
    dialogue::Capabilities capabilities = dialogue::AllCapabilities();
    int set_piece_frames = 4;
    std::vector<std::pair<dialogue::SetPiece::Kind, int64_t>> set_pieces;
    const AssetSource* assets = nullptr;

    GameState& State() override { return *state; }
    dialogue::ScriptRam& Ram() override { return ram; }
    void Sound(uint16_t command) override { sounds.push_back(command); }
    uint8_t Bgm() const override { return bgm; }
    bool MusicReady() override { return music_busy-- <= 0; }
    std::optional<std::vector<uint16_t>> RoomCharacters() override { return characters; }
    std::optional<uint8_t> SpeakerSprite(uint8_t slot) override
    {
        const auto s = slot_sprites.find(slot);
        return s == slot_sprites.end() ? std::nullopt : std::optional<uint8_t>(s->second);
    }
    uint8_t SpriteTalkSfx(uint8_t sprite) override
    {
        const auto s = sprite_sfx.find(sprite);
        return s == sprite_sfx.end() ? 0 : s->second;
    }
    uint8_t SpecialCharacterSfx(uint16_t index) override { return assets ? assets->GetTalkSoundEffect(1000 + index) : 0; }
    uint16_t Random(uint16_t range) override { return static_cast<uint16_t>(rng.Next(range)); }
    uint16_t ItemPrice(uint8_t item) override
    {
        const auto p = prices.find(item);
        return p == prices.end() ? 100 : p->second;
    }
    std::optional<uint16_t> LifeStockSoldFlag() override { return 0x1F0; }
    dialogue::Capabilities GetCapabilities() const override { return capabilities; }
    bool StepSetPiece(const dialogue::SetPiece& piece, int frame) override
    {
        if (frame == 0)
        {
            set_pieces.push_back({piece.kind, piece.arg});
        }
        return frame < set_piece_frames;
    }
};

// A pad that answers the prompts from a list (then default), pressing A (Yes) or B (No) on every
// other frame, and A on the others' turns for the continue prompts
struct Answers
{
    std::vector<bool> list;
    bool otherwise = false;
    std::size_t next = 0;
    int asked = 0;
};

struct Outcome
{
    ScriptRunner::Yield yield = ScriptRunner::Yield::DONE;
    int frames = 0;
    std::vector<dialogue::ScriptEvent> events;
    int prompts = 0;
};

Outcome RunEntry(ScriptRunner& runner, TextPrinter& printer, Answers answers, int limit = 30000)
{
    Outcome out;
    bool was_prompt = false;
    for (int frame = 0; frame < limit; ++frame)
    {
        TextPad pad{};
        if (frame % 2 == 0)
        {
            if (printer.InYesNo())
            {
                const bool yes = answers.next < answers.list.size() ? answers.list[answers.next] : answers.otherwise;
                (yes ? pad.a : pad.b) = true;
            }
            else
            {
                pad.a = true;
            }
        }
        const auto y = runner.Tick(pad);
        if (was_prompt && !printer.InYesNo())
        {
            ++answers.next;
            ++out.prompts;
        }
        was_prompt = printer.InYesNo();
        if (y != ScriptRunner::Yield::FRAME)
        {
            out.yield = y;
            out.frames = frame;
            out.events = runner.TakeEvents();
            return out;
        }
    }
    out.yield = ScriptRunner::Yield::FRAME;
    out.frames = limit;
    out.events = runner.TakeEvents();
    return out;
}

struct Fixture
{
    const Release& r;
    TestWorld world;
    TextPrinter printer;
    D::DialogueData data;
    std::unique_ptr<ScriptRunner> runner;
    dialogue::GainItemRules gain;

    Fixture(const Release& r, D::DialogueData d) : r(r), printer(r.assets, r.font), data(std::move(d))
    {
        world.state = MakeNewGame(*r.assets);
        world.assets = r.assets.get();
        world.sounds.clear();
        gain = dialogue::MakeGainItemRules(r.assets->GetActionRules().gain_item);
        runner = std::make_unique<ScriptRunner>(data, gain, printer, world);
    }
};

D::Word Str(uint16_t id, bool clear = false, bool end = false)
{
    D::Word w;
    w.kind = D::Word::Kind::STRING;
    w.value = id;
    w.clear = clear;
    w.end = end;
    return w;
}
D::Word Act(D::Word::Kind kind, uint16_t value, bool end = false, uint8_t slot = 0)
{
    D::Word w;
    w.kind = kind;
    w.value = value;
    w.slot = slot;
    w.end = end;
    return w;
}
D::Statement St(D::Statement::Kind kind)
{
    D::Statement s;
    s.kind = kind;
    return s;
}
D::Statement Do(const D::Action& a)
{
    auto s = St(D::Statement::Kind::ACTION);
    s.actions = {a};
    return s;
}
D::Function Fn(const std::string& name, std::vector<D::Statement> statements, const std::string& falls_into = "")
{
    D::Function f;
    f.name = name;
    f.statements = std::move(statements);
    f.falls_into = falls_into;
    return f;
}

std::vector<uint32_t> Strings(const std::vector<dialogue::ScriptEvent>& events)
{
    std::vector<uint32_t> out;
    for (const auto& e : events)
    {
        if (e.kind == dialogue::ScriptEvent::Kind::STRING)
        {
            out.push_back(e.value);
        }
    }
    return out;
}

D::DialogueData BaseData(const Release& r)
{
    D::DialogueData d;
    d.rules = r.assets->GetDialogue().rules;
    d.item_articles = r.assets->GetDialogue().item_articles;
    d.item_found_offsets = r.assets->GetDialogue().item_found_offsets;
    d.item_use_offsets = r.assets->GetDialogue().item_use_offsets;
    return d;
}

// GainItem (an item lifted with no shop record, or a shop script's GainItem) by the release's
// strings: by id (US, EUR, JP, BETA), or (FR, DE) GetItemFoundString's index plus the word of
// ItemFoundStringOffsets at the item's article (GetItemArticle, a byte offset): its found then
// got string, the jingle, the item given, g_ShopItemId $FF. Each item of the release's article
// table (or a few) checked, the table's words read from the archive.
void CheckGainItemStrings(const Release& r)
{
    current = r.name + " gain item";
    const auto& g = r.assets->GetActionRules().gain_item;
    const auto& dd = r.assets->GetDialogue();
    const dialogue::GainItemRules rules = dialogue::MakeGainItemRules(g);
    CHECK_MSG(rules.Complete(), "GainItem's strings");
    CHECK_MSG(rules.ByArticle() == !dd.item_articles.empty(), "the strings by article where the articles are");
    CHECK_MSG(dd.item_articles.empty() == dd.item_found_offsets.empty(), "ItemFoundStringOffsets with the articles");
    std::set<uint8_t> forms;
    for (uint16_t item = 0; item < 0x40; ++item)
    {
        const uint8_t form = item < dd.item_articles.size() ? dd.item_articles[item] : 0;
        if (!dd.item_articles.empty() && !forms.insert(form).second && item > 4)
        {
            continue; // One item a form, and the first few
        }
        if (dd.item_articles.empty() && item > 2)
        {
            break;
        }
        Fixture f(r, BaseData(r));
        if (f.world.state->inventory.Remaining(item) == 0 || f.world.state->flags.IsSet(g.intro_flag))
        {
            continue; // The full or intro strings: not these
        }
        f.world.ram.shop_item = static_cast<uint8_t>(item);
        const D::Action entry = D::Action::Jump(D::GAIN_ITEM);
        if (!f.runner->Start(entry))
        {
            CHECK_MSG(false, "GainItem refused: " + f.runner->Error());
            continue;
        }
        const auto o = RunEntry(*f.runner, f.printer, {}, 5000);
        CHECK_MSG(o.yield == ScriptRunner::Yield::DONE, "GainItem of " + std::to_string(item) + ": " + f.runner->Error());
        std::vector<uint32_t> want;
        if (rules.ByArticle())
        {
            CHECK_MSG(form % 2 == 0 && form / 2u < dd.item_found_offsets.size(), "article " + std::to_string(form));
            const uint16_t word = form / 2u < dd.item_found_offsets.size() ? dd.item_found_offsets[form / 2u] : 0;
            want = {static_cast<uint32_t>(*g.found_article + word), static_cast<uint32_t>(*g.got_article + word)};
        }
        else
        {
            want = {*g.found, *g.got};
        }
        CHECK_MSG(Strings(o.events) == want, "GainItem " + std::to_string(item) + "'s strings");
        CHECK_MSG(f.world.ram.shop_item == 0xFF, "g_ShopItemId $FF after GainItem");
        CHECK_MSG(!f.world.sounds.empty() && f.world.sounds.front() == g.jingle, "the jingle");
    }
}

void CheckRunnerSemantics(const Release& r)
{
    current = r.name + " runner";
    using SK = D::Statement::Kind;
    using A = D::Action;
    const uint16_t s0 = static_cast<uint16_t>(r.assets->GetDialogue().rules.strings_begin);
    {
        // Words: string, bit 14 clears after it, bit 13 ends the run; action 7 twice, last wins and
        // the run goes on; a flag
        auto d = BaseData(r);
        d.script = {Act(D::Word::Kind::CUTSCENE, 0x21), Act(D::Word::Kind::CUTSCENE, 0x22), Act(D::Word::Kind::SET_FLAG, 0x40),
                    Str(s0, true, true), Str(s0 + 1, false, true)};
        Fixture f(r, d);
        CHECK(f.runner->Start(A::Script(0)));
        const auto o = RunEntry(*f.runner, f.printer, {});
        CHECK(o.yield == ScriptRunner::Yield::DONE);
        CHECK(f.world.ram.pending_cutscene == 0x22);
        CHECK(f.world.state->flags.IsSet(0x40));
        CHECK(Strings(o.events) == std::vector<uint32_t>{s0});
        CHECK(!o.events.empty() && o.events.back().kind == dialogue::ScriptEvent::Kind::CLEAR);
        CHECK(!f.printer.BoxUp());
    }
    {
        // ProgressDependent: the last record whose threshold the byte reaches (signed: $80 and up
        // are below 0), the function ended after it; none matching runs nothing and still ends it
        auto d = BaseData(r);
        d.script = {Str(s0, false, true), Str(s0 + 1, false, true), Str(s0 + 2, false, true), Str(s0 + 3, false, true)};
        D::Quest q;
        q.quest = 0;
        q.flags = {{0x50, 5}, {0x51, 3}, {0x52, 0x90}, {0x53, 4}};
        d.progress = {q};
        auto p = St(SK::PROGRESS);
        p.progress = {{0, 2, A::Script(0)}, {0, 4, A::Script(1)}, {0, 6, A::Script(2)}};
        d.character_functions = {Fn("Character000", {p, Do(A::Script(3)), St(SK::RETURN)})};
        d.characters = {A::Jump("Character000")};
        const auto run = [&](std::vector<uint16_t> flags)
        {
            Fixture f(r, d);
            for (const auto fl : flags) f.world.state->flags.Set(fl);
            f.runner->Start(d.characters[0]);
            return Strings(RunEntry(*f.runner, f.printer, {}).events);
        };
        CHECK(run({0x50}) == std::vector<uint32_t>{s0 + 1u});      // 5: the 4 record
        CHECK(run({0x51}) == std::vector<uint32_t>{s0});           // 3: the 2 record
        CHECK(run({0x53}) == std::vector<uint32_t>{s0 + 1u});      // 4: the 4 record (reached, not passed)
        CHECK(run({}).empty());                                    // 0: none, the function ended
        CHECK(run({0x52}).empty());                                // $90 < 0
    }
    {
        // SetFlag (SetFlagBitOnTalking) the first time and after; CheckFlag; an Ask loop that only
        // Yes leaves; Sleep n is n + 1 frames
        auto d = BaseData(r);
        d.script = {Str(s0, false, true), Str(s0 + 1, false, true), Str(s0 + 2, false, true)};
        auto once = St(SK::SET_FLAG_ONCE);
        once.operand = D::Operand::Number(0x60);
        once.actions = {A::Script(0), A::Script(1)};
        auto ask = St(SK::ASK);
        ask.label = "Character000_1";
        ask.flag = false; // IfNo
        d.character_functions = {Fn("Character000", {once, St(SK::RETURN)}),
                                 Fn("Character001", {Do(A::Script(2))}, "Character001_1"),
                                 Fn("Character001_1", {ask, St(SK::RETURN)})};
        d.character_functions[2].name = "Character001_1";
        d.character_functions[2].statements[0].label = "Character001_1";
        d.characters = {A::Jump("Character000"), A::Jump("Character001")};
        Fixture f(r, d);
        f.runner->Start(d.characters[0]);
        CHECK(Strings(RunEntry(*f.runner, f.printer, {}).events) == std::vector<uint32_t>{s0});
        CHECK(f.world.state->flags.IsSet(0x60));
        f.runner->Start(d.characters[0]);
        CHECK(Strings(RunEntry(*f.runner, f.printer, {}).events) == std::vector<uint32_t>{s0 + 1u});
        // No, No, then Yes: three prompts, then done
        f.runner->Start(d.characters[1]);
        const auto o = RunEntry(*f.runner, f.printer, {{false, false, true}, false});
        CHECK(o.yield == ScriptRunner::Yield::DONE);
        CHECK_EQ(o.prompts, 3);
        CHECK(f.world.ram.yes_no == 0xFF);
        // Always No: never leaves
        f.runner->Start(d.characters[1]);
        CHECK(RunEntry(*f.runner, f.printer, {{}, false}, 3000).yield == ScriptRunner::Yield::FRAME);
    }
    {
        // Call: the callee's Z (an If on an item, Answer no: clr.b sets Z); Let across FallsInto and
        // Branch; TakeItem never below 0; RemoveGold of the number, then all the gold
        auto d = BaseData(r);
        d.script = {Str(s0, false, true), Str(s0 + 1, false, true), Str(s0 + 2, false, true)};
        auto iff = St(SK::IF);
        iff.test.kind = D::Test::Kind::ITEM;
        iff.test.holds = true;
        iff.test.operand.kind = D::Operand::Kind::TEXT_ITEM;
        iff.test.operand.value = 1;
        iff.label = "Callee_1";
        auto no = St(SK::ANSWER);
        no.flag = false;
        auto yes = St(SK::ANSWER);
        yes.flag = true;
        auto call = St(SK::CALL);
        call.label = "Callee";
        call.label2 = "Caller_1";
        auto take = St(SK::TAKE_ITEM);
        take.operand = D::Operand::Number(3);
        auto let = St(SK::LET);
        let.name = "item";
        let.operand = D::Operand::Number(3);
        auto take_if = St(SK::IF);
        take_if.test.kind = D::Test::Kind::ITEM;
        take_if.test.holds = false;
        take_if.test.operand = D::Operand::Local("item");
        take_if.label = "Caller_1";
        d.character_functions = {
            Fn("Caller", {call, Do(A::Script(0)), St(SK::RETURN)}),
            Fn("Caller_1", {Do(A::Script(1)), St(SK::RETURN)}),
            Fn("Callee", {iff, no, St(SK::RETURN)}),
            Fn("Callee_1", {yes, St(SK::RETURN)}),
            Fn("Taker", {let}, "Taker_1"),
            Fn("Taker_1", {take_if, take, St(SK::RETURN)}),
        };
        d.characters = {A::Jump("Caller"), A::Jump("Taker")};
        Fixture f(r, d);
        // An item that can be carried 2 or more times
        uint16_t item = 0;
        while (f.world.state->inventory.MaxQuantity(item) < 2) ++item;
        for (auto* fn : {&f.data.character_functions[2], &f.data.character_functions[4], &f.data.character_functions[5]})
        {
            for (auto& st : fn->statements)
            {
                if (st.kind == SK::LET || st.kind == SK::TAKE_ITEM) st.operand = D::Operand::Number(item);
            }
        }
        f.printer.SetTextItem(1, item);
        // Item 3 not carried: Z set, the Call's beq taken
        f.runner->Start(d.characters[0]);
        CHECK(Strings(RunEntry(*f.runner, f.printer, {}).events) == std::vector<uint32_t>{s0 + 1u});
        CHECK(f.world.ram.yes_no == 0);
        f.world.state->inventory.SetQuantity(item, 2);
        f.runner->Start(d.characters[0]);
        CHECK(Strings(RunEntry(*f.runner, f.printer, {}).events) == std::vector<uint32_t>{s0});
        CHECK(f.world.ram.yes_no == 0xFF);
        // Taken twice, then not (none left: the If's Branch)
        for (int expect : {1, 0, 0})
        {
            f.runner->Start(d.characters[1]);
            RunEntry(*f.runner, f.printer, {});
            CHECK_EQ(f.world.state->inventory.Quantity(item), expect);
        }
    }
    {
        auto d = BaseData(r);
        d.script = {Str(s0, false, true), Str(s0 + 1, false, true)};
        auto number = St(SK::SET_NUMBER);
        number.operand = D::Operand::Number(150);
        auto pay = St(SK::REMOVE_GOLD);
        pay.operand.kind = D::Operand::Kind::NUMBER_VARIABLE;
        pay.label = "Pay_1";
        pay.flag = false; // IfShort
        auto all = St(SK::REMOVE_GOLD);
        all.operand.kind = D::Operand::Kind::ALL_GOLD;
        d.character_functions = {Fn("Pay", {number, pay, Do(A::Script(0)), St(SK::RETURN)}),
                                 Fn("Pay_1", {all, Do(A::Script(1)), St(SK::RETURN)})};
        d.characters = {A::Jump("Pay")};
        Fixture f(r, d);
        f.world.state->gold = 200;
        f.runner->Start(d.characters[0]);
        CHECK(Strings(RunEntry(*f.runner, f.printer, {}).events) == std::vector<uint32_t>{s0});
        CHECK_EQ(f.world.state->gold, 50);
        f.runner->Start(d.characters[0]);
        CHECK(Strings(RunEntry(*f.runner, f.printer, {}).events) == std::vector<uint32_t>{s0 + 1u});
        CHECK_EQ(f.world.state->gold, 0);
    }
    {
        // RemoveGold's Z (tst.b d0: the amount's low byte, once paid) as a Call's result
        auto d = BaseData(r);
        d.script = {Str(s0, false, true), Str(s0 + 1, false, true)};
        auto call = St(SK::CALL);
        call.label = "Payer";
        call.label2 = "Caller_1";
        auto pay = St(SK::REMOVE_GOLD);
        pay.operand = D::Operand::Number(0x100);
        auto pay_odd = St(SK::REMOVE_GOLD);
        pay_odd.operand = D::Operand::Number(0x101);
        d.character_functions = {Fn("Caller", {call, Do(A::Script(0)), St(SK::RETURN)}), Fn("Caller_1", {Do(A::Script(1)), St(SK::RETURN)}),
                                 Fn("Payer", {pay, St(SK::RETURN)})};
        d.characters = {A::Jump("Caller")};
        const auto run = [&](const D::Statement& payment)
        {
            auto data = d;
            data.character_functions[2].statements[0] = payment;
            Fixture f(r, data);
            f.world.state->gold = 0x300;
            f.runner->Start(data.characters[0]);
            return Strings(RunEntry(*f.runner, f.printer, {}).events);
        };
        CHECK(run(pay) == std::vector<uint32_t>{s0 + 1u}); // $100: low byte 0, Z set, the beq taken
        CHECK(run(pay_odd) == std::vector<uint32_t>{s0});  // $101: Z clear
    }
    {
        // The shop: the price (markup, >> 4) into the number and the second item; bought (gold
        // taken, item given, consumed), refused, no money (its set pieces once, latched, then
        // restored at the end)
        auto d = BaseData(r);
        d.script = {Str(s0, false, true), Str(s0 + 1, false, true), Str(s0 + 2, false, true), Str(s0 + 3, false, true)};
        auto shop = St(SK::SHOP);
        shop.actions = {A::Script(0), A::Script(1), A::Script(2), A::Script(3)};
        d.shop_functions = {Fn("Shop000_PutDown", {shop})};
        D::Shop record;
        record.item_markup = 0x18; // x1.5
        record.lifestock_markup = 0x10;
        dialogue::ScriptContext ctx;
        ctx.kind = dialogue::ScriptContext::Kind::SHOP;
        ctx.shop = &record;
        const auto run = [&](uint16_t gold, bool yes)
        {
            Fixture f(r, d);
            f.world.prices[4] = 20;
            f.world.ram.shop_item = 4;
            f.world.state->gold = gold;
            CHECK(f.runner->Start(A::Jump("Shop000_PutDown"), ctx));
            const auto o = RunEntry(*f.runner, f.printer, {{yes}, false});
            return std::make_tuple(Strings(o.events), f.world.state->gold, f.world.state->inventory.Quantity(4), f.world.ram.shop_item,
                                   f.world.set_pieces.size(), f.world.ram.no_money, f.printer.GetNumber());
        };
        const auto bought = run(40, true);
        CHECK(std::get<0>(bought) == (std::vector<uint32_t>{s0, s0 + 1u}));
        CHECK_EQ(std::get<1>(bought), 10);
        CHECK_EQ(std::get<2>(bought), 1);
        CHECK_EQ(std::get<3>(bought), 0xFF);
        CHECK_EQ(std::get<6>(bought), 30u);
        const auto refused = run(40, false);
        CHECK(std::get<0>(refused) == (std::vector<uint32_t>{s0, s0 + 3u}));
        CHECK_EQ(std::get<1>(refused), 40);
        CHECK_EQ(std::get<3>(refused), 4);
        const auto poor = run(10, true);
        CHECK(std::get<0>(poor) == (std::vector<uint32_t>{s0, s0 + 2u}));
        CHECK_EQ(std::get<1>(poor), 10);
        CHECK_EQ(std::get<4>(poor), 2u); // Darken, then brighten
        CHECK(!std::get<5>(poor));
        // Without the no-money effect the shop is never started
        Fixture f(r, d);
        f.world.capabilities.reset(static_cast<std::size_t>(dialogue::Capability::NO_MONEY));
        CHECK(!f.runner->Start(A::Jump("Shop000_PutDown"), ctx));
        CHECK(f.runner->Error().find("no_money_effect") != std::string::npos);
    }
    {
        // ReceiveItem and ReceiveGold (OpenTextbox, the jingle, the effect, the string, RestoreBGM's
        // wait: a frame, then until the driver's ready); a box left up carried into the next run
        auto d = BaseData(r);
        std::optional<uint16_t> receive_item, receive_gold;
        for (std::size_t i = 0; i < d.rules.special_actions.size(); ++i)
        {
            const auto k = d.rules.special_actions[i].kind;
            if (k == D::SpecialAction::Kind::RECEIVE_ITEM && !d.rules.special_actions[i].found_string) receive_item = 1000 + i;
            if (k == D::SpecialAction::Kind::RECEIVE_GOLD) receive_gold = 1000 + i;
        }
        CHECK(receive_gold.has_value());
        d.script = {Str(s0, false, true), Act(D::Word::Kind::NUMBER, 300), Act(D::Word::Kind::SPECIAL, *receive_gold, true)};
        if (receive_item)
        {
            d.script.push_back(Act(D::Word::Kind::LOAD_ITEM, 5, false, 0));
            d.script.push_back(Act(D::Word::Kind::SPECIAL, *receive_item, true));
        }
        Fixture f(r, d);
        f.world.state->gold = 0xFFF0;
        f.runner->Start(A::Script(0));
        const auto first = RunEntry(*f.runner, f.printer, {});
        CHECK(f.printer.BoxUp());
        f.world.music_busy = 5;
        f.runner->Start(A::Script(1));
        const auto gold = RunEntry(*f.runner, f.printer, {});
        CHECK_EQ(f.world.state->gold, 0xFFFF);
        const auto& sp = d.rules.special_actions[*receive_gold - 1000];
        CHECK(f.world.sounds.size() >= 2 && f.world.sounds[f.world.sounds.size() - 2] == sp.sound && f.world.sounds.back() == f.world.bgm);
        // No box opening (carried over): OpenTextbox 2 + the string + RestoreBGM's 1 + 5
        const int glyphs = Printable(r.assets->GetMainString(static_cast<std::size_t>(sp.string)));
        CHECK(gold.frames >= 2 + 6 + glyphs);
        CHECK(gold.events.size() > 1 && gold.events[0].kind == dialogue::ScriptEvent::Kind::OPEN);
        (void)first;
        if (receive_item)
        {
            f.runner->Start(A::Script(3));
            RunEntry(*f.runner, f.printer, {});
            CHECK_EQ(f.world.state->inventory.Quantity(5), 1);
        }
    }
}

// Every entry of the archive run, under answer patterns, with each ProgressDependent record's state
void CheckEveryEntry(const Release& r)
{
    current = r.name + " every entry";
    const D::DialogueData& data = r.assets->GetDialogue();
    const auto by_name = data.FunctionsByName();
    struct Entry
    {
        std::string what;
        D::Action action;
        dialogue::ScriptContext context;
        uint8_t shop_item = 0;
    };
    std::vector<Entry> entries;
    for (std::size_t i = 0; i < data.characters.size(); ++i)
    {
        entries.push_back({"character " + std::to_string(i), data.characters[i], {}});
    }
    for (std::size_t i = 0; i < data.cutscenes.size(); ++i)
    {
        dialogue::ScriptContext c;
        c.kind = dialogue::ScriptContext::Kind::CUTSCENE;
        entries.push_back({"cutscene " + std::to_string(i), data.cutscenes[i], c});
    }
    for (const D::Shop& shop : data.shops)
    {
        dialogue::ScriptContext c;
        c.kind = dialogue::ScriptContext::Kind::SHOP;
        c.shop = &shop;
        int column = 0;
        for (const D::Action* a : {&shop.on_enter, &shop.on_leave, &shop.on_pick_up, &shop.on_put_down, &shop.on_steal})
        {
            entries.push_back({"shop " + std::to_string(shop.room) + " " + std::to_string(column++), *a, c, 0});
        }
    }
    for (const D::SpecialItem& record : data.special_items)
    {
        dialogue::ScriptContext c;
        c.kind = dialogue::ScriptContext::Kind::SHOP;
        c.record = &record;
        c.shop = data.shops.empty() ? nullptr : &data.shops.front();
        for (const int64_t col : {D::PICK_UP_COLUMN, D::PUT_DOWN_COLUMN, D::STEAL_COLUMN})
        {
            const auto it = record.columns.find(col);
            if (it != record.columns.end() && it->second.action)
            {
                entries.push_back({"special " + std::to_string(record.item) + " " + std::to_string(col), *it->second.action, c,
                                   static_cast<uint8_t>(record.item)});
            }
        }
    }
    // Each quest's states: each of its flags alone
    const auto progress_states = [&](const D::Action& entry)
    {
        std::vector<std::vector<uint16_t>> states{{}};
        std::set<int64_t> quests;
        for (const auto& name : D::Reach(data, entry))
        {
            const auto f = by_name.find(name);
            if (f == by_name.end()) continue;
            for (const auto& s : f->second->statements)
                for (const auto& rec : s.progress) quests.insert(rec.quest);
        }
        for (const auto& q : data.progress)
        {
            if (!quests.count(q.quest)) continue;
            for (const auto& fl : q.flags) states.push_back({static_cast<uint16_t>(fl.flag)});
        }
        return states;
    };
    int runs = 0, ended = 0, refused = 0, looping = 0, end_game = 0;
    std::map<std::string, int> refusals;
    const std::vector<Answers> patterns{{{}, false}, {{}, true}, {{true, false, false}, false}, {{false, true}, true}};
    for (const Entry& e : entries)
    {
        bool any_end = false;
        for (const auto& flags : progress_states(e.action))
        {
            for (const Answers& answers : patterns)
            {
                TestWorld world;
                world.state = MakeNewGame(*r.assets);
                world.assets = r.assets.get();
                world.state->gold = 500;
                world.ram.shop_item = e.shop_item;
                for (const auto fl : flags) world.state->flags.Set(fl);
                // As the session has them (RoomSession::DialogueScripts): the articles and the found
                // strings where the release has their tables (FR, DE)
                if (data.item_found_offsets.empty()) world.capabilities.reset(static_cast<std::size_t>(dialogue::Capability::ITEM_FOUND_STRING));
                if (data.item_articles.empty()) world.capabilities.reset(static_cast<std::size_t>(dialogue::Capability::ITEM_ARTICLES));
                TextPrinter printer(r.assets, r.font);
                const dialogue::GainItemRules gain = dialogue::MakeGainItemRules(r.assets->GetActionRules().gain_item);
                ScriptRunner runner(data, gain, printer, world);
                ++runs;
                if (!runner.Start(e.action, e.context))
                {
                    ++refused;
                    ++refusals[runner.Error()];
                    any_end = true;
                    break;
                }
                const auto o = RunEntry(runner, printer, answers, 20000);
                CHECK_MSG(o.yield != ScriptRunner::Yield::UNSUPPORTED, e.what + ": " + runner.Error());
                if (o.yield == ScriptRunner::Yield::DONE) ++ended, any_end = true;
                if (o.yield == ScriptRunner::Yield::END_GAME) ++end_game, any_end = true;
                if (o.yield == ScriptRunner::Yield::FRAME) ++looping;
            }
        }
        CHECK_MSG(any_end, e.what + " ends under no answer pattern");
    }
    std::printf("%s: %zu entries (%zu characters, %zu cutscene dialogues, %zu shops x 5, %zu special records), %d runs: %d ended, "
                "%d end the game, %d still running at 20000 frames (answer loops), %d refused\n",
                r.name.c_str(), entries.size(), data.characters.size(), data.cutscenes.size(), data.shops.size(), data.special_items.size(),
                runs, ended, end_game, looping, refused);
    for (const auto& [why, n] : refusals)
    {
        std::printf("  refused %d: %s\n", n, why.c_str());
    }
}
} // namespace

int main(int argc, char** argv)
{
    std::vector<Release> releases;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        const auto eq = arg.find('=');
        if (eq == std::string::npos)
        {
            std::fprintf(stderr, "usage: %s REL=ARCHIVE...\n", argv[0]);
            return 2;
        }
        Release r;
        r.name = arg.substr(0, eq);
        r.assets = OpenAssetSource(arg.substr(eq + 1));
        if (!r.assets->GetDialogueError().empty())
        {
            std::printf("FAIL %s: %s\n", r.name.c_str(), r.assets->GetDialogueError().c_str());
            ++failures;
            continue;
        }
        r.font = MakeFont(*r.assets);
        releases.push_back(r);
    }
    if (releases.empty())
    {
        std::fprintf(stderr, "usage: %s REL=ARCHIVE...\n", argv[0]);
        return 2;
    }
    for (const Release& r : releases)
    {
        CheckPrinterFrames(r);
        CheckPrompt(r);
        CheckSpeakerName(r);
        CheckRunnerSemantics(r);
        CheckGainItemStrings(r);
        CheckEveryEntry(r);
    }
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
