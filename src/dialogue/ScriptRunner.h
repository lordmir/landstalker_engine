#ifndef _DIALOGUE_SCRIPT_RUNNER_H_
#define _DIALOGUE_SCRIPT_RUNNER_H_

#include "ActionRules.h"
#include "dialogue/TextPrinter.h"
#include "state/GameState.h"

#include <landstalker/dialogue/Dialogue.h>

#include <bitset>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

// The game's dialogue scripts run (design "dialogue scripts" §3, DS5): RunTextCmd and what it runs
// (code/scripthandling: ProcessScriptWord's word blob, the script functions' statements as
// liblandstalker reads them, HandleProgressDependentDialogue, the shop and church helpers,
// GainItem), a frozen frame at a time, from the archive's dialogue data (Dialogue::DialogueData).
//
// The runner sits above the textbox (ScriptText: the TextPrinter, or a test's) and feeds it a
// statement or a word at a time, waiting for it to be idle before each next step, so that every
// effect (a flag, the gold, a sound) happens at the frame the game's would. Effects go through a
// ScriptWorld, never through the box. Nothing here is wired to the game yet (DS7 talk and signs,
// DS8 shops, DS9 cutscene dialogue).
namespace dialogue
{
// What a script entry needs that a world may not have (the capability check, design §3.5): an
// entry whose reach needs a missing one is never started
enum class Capability : uint8_t
{
    NO_MONEY,          // NoMoneyEffect / RestoreFromNoMoneyEffect's palette fades (Shop reaches them)
    FADE,              // ScriptFadeToBlack / ScriptFadeFromBlack
    CURE_PALETTE,      // CurePaletteEffect
    ISLAND_MAP,        // DisplayIslandMap, then the room's reload
    SPELLBOOK,         // SpellBook
    SAVE_GAME,         // SaveGame
    END_GAME,          // EndGame (the game restarts)
    ITEM_FOUND_STRING, // FR and DE's GetItemFoundString (strings/item_articles.yaml's FoundStringOffsets)
    ITEM_ARTICLES,     // FR and DE's GetItemArticle (strings/item_articles.yaml)
    COUNT
};
using Capabilities = std::bitset<static_cast<std::size_t>(Capability::COUNT)>;
const char* CapabilityName(Capability capability);
// Every capability
Capabilities AllCapabilities();

// Where an entry runs (design §3.3): what the host set up for it. The runner itself only needs the
// shop's records.
struct ScriptContext
{
    enum class Kind : uint8_t
    {
        TALK,
        SIGN,
        SHOP,
        CUTSCENE,
        ITEM_USE,
    };
    Kind kind = Kind::TALK;
    // a1: the room's ShopScript record (GetItemShopSellPrice's markups)
    const Landstalker::Dialogue::Shop* shop = nullptr;
    // a0: the special item's record (its bytes, its CustomItemAction columns)
    const Landstalker::Dialogue::SpecialItem* record = nullptr;
};

// The script RAM the runner shares with the rest of the game (the world keeps it)
struct ScriptRam
{
    uint8_t yes_no = 0;                // g_YesNoPromptResult ($FF Yes, 0 No)
    uint16_t pending_cutscene = 0xFFFF; // g_PendingCutsceneAction (action 7, QueueCutscene)
    uint8_t shop_item = 0;             // g_ShopItemId ($FF: the item sprite is consumed)
    bool no_money = false;             // g_TextboxState's TBS_SHOP_NOMONEY
    std::array<uint8_t, 8> progress{}; // g_GameFlagProgress1-8 (GetFlagProgress)
    std::array<uint8_t, 8> progress_floor{}; // g_GameFlagProgressFloor (nothing writes it)
};

// A set piece a script asks of the game (design §3.5)
struct SetPiece
{
    enum class Kind : uint8_t
    {
        NO_MONEY_DARKEN,  // NoMoneyEffect past its latch test: SND_Stop, NoMoneyDarken
        NO_MONEY_BRIGHTEN,// RestoreFromNoMoneyEffect past its: NoMoneyBrighten, the chest jingle, RestartBGM
        FADE_OUT,         // ScriptFadeToBlack
        FADE_IN,          // ScriptFadeFromBlack
        CURE_PALETTE,     // CurePaletteEffect
        ISLAND_MAP,       // DisplayIslandMap (arg: the map), LoadRoom, InitRoomDisplayAndFadeIn
        SPELLBOOK,        // SpellBook
        SAVE_GAME,        // SaveGame
    };
    Kind kind = Kind::FADE_OUT;
    int64_t arg = 0;
};
const char* SetPieceName(SetPiece::Kind kind);

// What the scripts read and change of the game
class ScriptWorld
{
public:
    virtual ~ScriptWorld() = default;
    // The story's state: flags, items, gold, health, status
    virtual GameState& State() = 0;
    virtual ScriptRam& Ram() = 0;
    // A sound command (trap #0's word: an effect, a track, SND_Stop...)
    virtual void Sound(uint16_t command) = 0;
    // g_BGM: the room's music (RestoreBGM's, RestartBGM's)
    virtual uint8_t Bgm() const = 0;
    // Whether the sound driver is ready (WaitUntilZ80Ready's byte), asked after each frame of
    // RestoreBGM's wait
    virtual bool MusicReady() = 0;
    // g_OriginalRoom's characters by dialogue slot (RoomDialogueTable's runs), nullopt if the room
    // has none (GetDialogueForRoom fails)
    virtual std::optional<std::vector<uint16_t>> RoomCharacters() = 0;
    // GetSpeakerSpriteId: the sprite id of the first talkable entity with the dialogue slot, if any
    virtual std::optional<uint8_t> SpeakerSprite(uint8_t slot) = 0;
    // SpriteIdToTalkSfx's voice for a sprite (0: none)
    virtual uint8_t SpriteTalkSfx(uint8_t sprite) = 0;
    // SpecialCharacterSfxList's voice for special character 1000 + index
    virtual uint8_t SpecialCharacterSfx(uint16_t index) = 0;
    // GenerateRandomNumber: 0 to range - 1 (d7), the RNG moved on
    virtual uint16_t Random(uint16_t range) = 0;
    // GetItemBuyPrice (ItemProperties' price word)
    virtual uint16_t ItemPrice(uint8_t item) = 0;
    // The loaded room's Life Stock sold flag (SetLifestockSoldFlag), if it has one
    virtual std::optional<uint16_t> LifeStockSoldFlag() = 0;
    // What the world can do: the set pieces it has, the strings it can find
    virtual Capabilities GetCapabilities() const = 0;
    // One frame of a set piece, frame counting from 0: true if it took the frame (it goes on),
    // false once it's over (no frame taken). Only asked for the capabilities the world has.
    virtual bool StepSetPiece(const SetPiece& piece, int frame) = 0;
};

// GainItem's strings and sound (ActionRules::GainItem's): each string by id, or (FR, DE) by
// GetItemFoundString's index (the *_article ones), which needs ITEM_FOUND_STRING
struct GainItemRules
{
    std::optional<uint16_t> full;
    std::optional<std::array<uint16_t, 2>> intro;
    std::optional<uint16_t> found;
    std::optional<uint16_t> got;
    std::optional<uint16_t> full_article;
    std::optional<std::array<uint16_t, 2>> intro_article;
    std::optional<uint16_t> found_article;
    std::optional<uint16_t> got_article;
    uint16_t intro_flag = 0;
    uint16_t intro_sleep = 0;
    uint16_t jingle = 0;
    // Every string has one form or the other
    bool Complete() const
    {
        return (full || full_article) && (intro || intro_article) && (found || found_article) && (got || got_article);
    }
    // A string is GetItemFoundString's
    bool ByArticle() const { return !full || !intro || !found || !got; }
};
// The release's (ActionRules::GainItem: actions/actions.yaml)
GainItemRules MakeGainItemRules(const ActionRules::GainItem& rules);

// Something the runner did, for the debug log and the tests
struct ScriptEvent
{
    enum class Kind : uint8_t
    {
        STRING,        // DisplayText: value the string; items, number, sfx as it printed
        OPEN,          // OpenTextbox
        CLEAR,         // ClearTextbox
        PROMPT,        // GetYesNoAnswer: value 1 Yes, 0 No
        SOUND,         // trap #0: value
        SET_PIECE,     // value: SetPiece::Kind, arg
        CUTSCENE,      // g_PendingCutsceneAction written: value
        END_GAME,
    };
    Kind kind = Kind::STRING;
    uint32_t value = 0;
    int64_t arg = 0;
    std::array<uint16_t, 4> items{};
    uint32_t number = 0;
    uint8_t sfx = 0;
    bool operator==(const ScriptEvent&) const = default;
};
std::string ToString(const ScriptEvent& event);

class ScriptRunner
{
public:
    using Data = Landstalker::Dialogue::DialogueData;
    using Action = Landstalker::Dialogue::Action;

    ScriptRunner(const Data& data, GainItemRules gain_item, ScriptText& text, ScriptWorld& world);

    // What an entry needs that the capabilities lack (their names, and "Raw code in F", "no
    // function F", "special action N", "no record for CustomItemAction"...): empty, it can run
    static std::vector<std::string> Missing(const Data& data, const GainItemRules& gain_item, const Action& entry,
                                            const ScriptContext& context, const Capabilities& has);

    // Start an entry (RunTextCmd of it), refused (false, Error says why) if it needs a capability
    // the world hasn't
    bool Start(const Action& entry, const ScriptContext& context = {});
    // Start a cutscene dialogue (PlayCutsceneScript: CutsceneScriptTable's entry id)
    bool StartCutscene(uint16_t id);
    // A character's (PlayerTalk: CharacterScriptTable's entry)
    bool StartCharacter(uint16_t character, const ScriptContext& context = {});

    enum class Yield
    {
        FRAME,       // A frozen frame went by: call again next frame
        DONE,        // The entry ended (no frame taken by this call)
        UNSUPPORTED, // It reached what can't run (Error says what): stopped
        END_GAME,    // EndGame: the game restarts
    };
    // One frozen frame: the script runs until the box or a wait takes the frame, or it ends
    Yield Tick(const TextPad& pad);
    bool Running() const { return !tasks.empty() || text.Busy(); }
    const std::string& Error() const { return error; }

    // What it did since the last TakeEvents
    std::vector<ScriptEvent> TakeEvents();
    // The registers the statements share (d0, d1, the Z flag) as the last step left them
    uint32_t D0() const { return d0; }
    bool Z() const { return z; }

private:
    using Function = Landstalker::Dialogue::Function;
    using Statement = Landstalker::Dialogue::Statement;

    // A step of the run, on a stack: a word of the blob, a statement of a function, or one of the
    // runner's own steps (a continuation)
    struct Task
    {
        enum class Kind : uint8_t { WORD, STATEMENT, STEP } kind = Kind::STEP;
        uint32_t index = 0;
        const Function* function = nullptr;
        // STEP: run once (DONE), or again next frame (FRAME, after taking it)
        std::function<bool()> step; // true: it took the frame
    };
    void Push(Task task) { tasks.push_back(std::move(task)); }
    void PushStep(std::function<void()> step);
    void PushFrameStep(std::function<bool()> step);
    void PushAction(const Action& action);
    void PushFunction(const std::string& name, uint32_t index = 0);
    bool RunTask(Task& task); // true: took a frame

    void RunWord(uint32_t index);
    void RunStatement(const Function& function, uint32_t index);
    void Fail(const std::string& why);

    // The routines
    void SwitchCharacter(uint16_t character);
    void ReceiveItem(const Landstalker::Dialogue::SpecialAction& action);
    void ReceiveGold(const Landstalker::Dialogue::SpecialAction& action);
    void PushRestoreBgm();
    void PushSleep(int frames);
    void PushGainItem();
    void PushSetPiece(SetPiece piece);
    void PushNoMoneyEffect();
    void PushAsk();
    void PushRestoreFromNoMoney();
    void GetItem(uint16_t item);
    void DisplayText(uint16_t id);
    void OpenTextbox();
    void ClearTextbox();
    void Sound(uint16_t command);
    void UpdateProgress();
    void Price();
    bool Test(const Landstalker::Dialogue::Test& test);
    uint32_t Value(const Landstalker::Dialogue::Operand& operand);
    uint8_t RecordByte(int64_t offset) const;
    std::optional<Action> RecordAction(int64_t offset) const;
    uint8_t ItemArticle(uint16_t item) const;
    // GetItemFoundString(index): index + ItemFoundStringOffsets[the article form of g_CurrentTextItem]
    // (none: Fail)
    std::optional<uint16_t> FoundString(uint16_t index);
    // A GainItem string: by id, or GetItemFoundString's
    void DisplayGainString(const std::optional<uint16_t>& id, const std::optional<uint16_t>& article);

    const Data& data;
    std::map<std::string, const Function*> functions;
    GainItemRules gain_item;
    ScriptText& text;
    ScriptWorld& world;
    ScriptContext context;
    std::vector<Task> tasks;
    std::vector<ScriptEvent> events;
    std::string error;

    uint32_t d0 = 0; // The locals (Let, the tests' loads) and the shop's item (Price)
    uint32_t d1 = 0; // Price's price, GetRemainingItemAllowedCount's count
    bool z = false;  // What a Call's caller branches on (beq)
    bool answer = false; // The last GetYesNoAnswer's (carry)
    // Save's pushes, which Restore pops (d0, d1 as the mask has them)
    struct Saved
    {
        uint16_t registers = 0;
        uint32_t d0 = 0, d1 = 0;
    };
    std::vector<Saved> saved;
};
} // namespace dialogue

#endif // _DIALOGUE_SCRIPT_RUNNER_H_
