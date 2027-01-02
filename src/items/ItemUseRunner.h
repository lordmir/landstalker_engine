#ifndef _ITEM_USE_RUNNER_H_
#define _ITEM_USE_RUNNER_H_

// Item use (UseItem, itemdispatch.asm; the handlers of itemuse1.asm, itemuse2.asm and
// itempostuse.asm), run from the archive's items/use/ItemNNN.yaml and items/item_use.yaml
// (liblandstalker's ItemUse model, read by assets/ItemUseFiles):
//
// - ItemPass runs one pass (Pre or Post) a frame at a time: it yields for its waits (Sleep's
//   frames), for ConsumeItem's (ClearInventoryWindow's FlushDMACopyQueue) and for the texts the
//   menu prints (until its prompt is answered), and for a Post's cutscene dialogue (dialogue: the
//   flush frame, then the box's frames, through the world's CutsceneDialogue) and room loads (the
//   Einstein Whistle's, through the world's ItemRoomLoads).
// - ItemUseMenu is the menu's part (ItemMenuSelect's extra text, then _useItem's UseItem): the
//   handler, or Nothing happened ($16) with none, or the placeholder for an item that needs what the
//   engine doesn't have yet (FindMissing), or whose dialogue can't run (FindMissingDialogue), which is
//   never started: nothing consumed nor armed.
// - The Post pass runs in RoomSession after the menu's close (RunItemPostUse), on the frozen frames
//   of the reloaded room, or of the rooms it loads.
//
// The world a pass reads and changes beyond the game state (the room, the player's cell, the
// sprites, the sounds, the room's map) is its host's (ItemWorld).

#include "GameRandom.h"
#include "state/GameState.h"

#include <landstalker/items/ItemUse.h>

#include <bitset>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

struct Joypad;
namespace cutscene
{
class CutsceneDialogue;
}

namespace items {

namespace IU = Landstalker::ItemUse;

// What a step may need that the engine hasn't built yet (item-use design §3.4, csa §5.6)
enum class Capability : uint8_t
{
    STATUS_EFFECTS,     // inflict (AddStatusEffect: the ailments' counters)
    CHURCH_CURE,        // the curse inflicted (the Death Statue)
    GAIA_QUAKE,         // queue_gaia_attack (HandleAttack's quake)
    SWORD_CHARGE_TIMER, // golden_statue_timer (the sword charge reads it)
    DOOR_UNLOCK,        // locked_door, unlock_door, the ground height refresh
    LANTERN_PALETTE,    // lantern: unlit, light_room (SetRoomPal's lit palette)
    CUTSCENE_DIALOGUE,  // dialogue (not EngineCapabilities': the program's maker sets it with the archive's dialogue scripts)
    CUTSCENE_ROOM_LOAD, // fade, load_room, restart_bgm, the room and player writes (ItemRoomLoads)
    LUA_PASSES,         // a Lua pass (no host given)
    COUNT
};
using Capabilities = std::bitset<static_cast<std::size_t>(Capability::COUNT)>;
// "status effects", ... (the placeholder's words)
const char* CapabilityName(Capability capability);
// What the engine has now: Lua passes (with a host), the status effects, the Golden Statue's timer,
// (CB5b) the church's cure, (CB11) the Gaia quake, the Key's doors and the Einstein Whistle's room
// loads
Capabilities EngineCapabilities();
// The first capability a pass (its helpers followed) needs that have hasn't
std::optional<Capability> FindMissing(const IU::Pass& pass, const IU::Module& module, const Capabilities& have);
// Either pass's
std::optional<Capability> FindMissing(const IU::Entry& entry, const IU::Module& module, const Capabilities& have);

// Why a dialogue step of the Post (its branches too; a Pre or a helper has none) can't run its entry,
// as the world's cutscene dialogue says (CutsceneDialogue::Missing, which a cutscene's own check asks
// too): asked before anything of the item's use runs. "" if all can
std::string FindMissingDialogue(const IU::Entry& entry, const cutscene::CutsceneDialogue& dialogue);

// PostUseEinsteinWhistle's room loads and the RAM it writes around them (itempostuse.asm:40-70), the
// room's (RoomSession's item world). Only a Post has these steps (liblandstalker's reader refuses
// them in a Pre).
class ItemRoomLoads
{
public:
    virtual ~ItemRoomLoads() = default;
    virtual uint32_t PlayerPosition() const = 0;         // move.l (Player_X): X, Y, SubX, SubY, a byte each
    virtual void SetRoom(uint16_t room) = 0;             // g_CurrentRoom alone: the room is loaded by LoadRoom
    virtual void SetPlayerCell(uint8_t x, uint8_t y) = 0; // move.w (Player_X): the sub-positions kept
    virtual void SetPlayerPosition(uint32_t position) = 0; // move.l d0,(Player_X)
    virtual void SetPlayerNoDraw(bool on) = 0;           // IF_NO_DRAW of Player_InteractFlags
    // WarpToRoom (floortypes.asm:149) in its parts. FadeOutToDarkness: its frames
    virtual int FadeOut() = 0;
    // LookupWarpDestination at the player's cell, LoadRoom_0 of g_CurrentRoom (mode 0) and
    // InitRoomDisplayAndFadeIn: their frames, or -1 if the room couldn't load (the world says why)
    virtual int LoadRoom() = 0;
    // CheckBell, after them (floortypes.asm:549)
    virtual void CheckBell() = 0;
    virtual void RestartBgm() = 0;                       // move.b (g_BGM),d0; trap #0, SND_LoadFromD0
};

// The world a pass runs in, beyond the game state
class ItemWorld
{
public:
    virtual ~ItemWorld() = default;
    virtual uint16_t GetRoom() const = 0;                     // g_CurrentRoom
    virtual int64_t GetPlayer(IU::PlayerField field) const = 0; // X, Y, FLOOR, GROUND_TYPE (STATUS is the state's)
    // AnyHostileEnemies (combat)
    virtual bool AnyHostileEnemies() const { return false; }
    // CheckForLifestock's scan over the room's first slots sprites (the list's end stops it, a
    // parked one is passed over): an item sprite of item, or a chest of it
    virtual bool LifeStockNearby(uint8_t item, int slots) const = 0;
    // CheckIfRoomIsLit's lookup (itemuse1.asm:110): g_CurrentRoom's entry in LightableRooms, its flag;
    // none if the Lantern doesn't light the room
    virtual std::optional<uint16_t> LanternFlag() const = 0;
    virtual void PlaySound(uint8_t sound) = 0;
    // DoTileSwap: the room's swap trigger applied to its map at once; false if it has none
    virtual bool TileSwap(uint8_t trigger) = 0;
    // AddStatusEffect of the bit (g_PlayerStatus' STATUS_*: combat/Status.h), its sound (its trap #0;
    // none when the ring worn wards the ailment off) left in sound for the runner to play through
    // PlaySound, so that a world forwarding to another (the menu's) plays it as its own; false if the
    // world runs no status effects
    virtual bool Inflict(uint8_t bit, std::optional<uint8_t>& sound)
    {
        (void)bit;
        (void)sound;
        return false;
    }
    // The Key's doors (roomspriteflags.asm, mapflagchanges.asm), which every world must give (or
    // forward: the menu's):
    // CheckUnlockDoor (roomspriteflags.asm:230-241): the room's first LockedDoorSpriteFlags entry
    // exists and its flag is clear (the locked_door test)
    virtual bool LockedDoorUnlockable() const = 0;
    // UnlockDoor (roomspriteflags.asm:246-254): that entry's flag set, then $FFFF over its door
    // slot's X:Y, which ends the sprite list there; nothing with no entry (unlock_door: sprite)
    virtual void UnlockDoorSprite() = 0;
    // UnlockDoorTileSwap (mapflagchanges.asm:244-271): the room's first LockedDoorGfxSwapFlags entry
    // whose id (GameRules::TileSwapFlagId) is id, its flag set, then DoTileSwap of its swap; nothing
    // at all with none (unlock_door: {tileswap: ...})
    virtual void UnlockDoorTileSwap(uint8_t id) = 0;
    // PostUseKey's move.w (Player_HeightmapOffset),(Player_GroundHeight) (itempostuse.asm:112-115):
    // the ground word (its type with it) from the heightmap cell under the player
    // (set: {player: {ground_height: from_heightmap}})
    virtual void RefreshPlayerGround() = 0;
    // The cutscene dialogue a pass's dialogue step runs (PostUseShortcake's PlayCutsceneScript: the
    // archive's dialogue/cutscene_dialogue.yaml entry, in the script textbox, read with the hardware
    // pad), the cutscene runner's seam (the session's, cutscene::CutsceneDialogue); null: the world
    // has none (the step faults the pass). Every world must give it (or forward it: the menu's).
    virtual cutscene::CutsceneDialogue* CutsceneDialogue() = 0;
    // The room loads (the Einstein Whistle's); null: the world has none (a step that needs them faults
    // the pass). Every world must give it (or forward it: the menu's).
    virtual ItemRoomLoads* RoomLoads() = 0;
};

enum class UseResult : uint8_t
{
    SUCCESS,     // ReturnSuccess
    POST,        // ReturnSuccessAndEnablePostUse: the Post pass armed
    FAILURE,     // ReturnFailure (Nothing happened)
    NO_HANDLER,  // no Pre: Nothing happened
    SKIPPED,     // the B-skip: no UseItem, no post-use
    UNSUPPORTED, // the placeholder: nothing done
    FAULT,       // a Lua pass failed: nothing more done
};
const char* UseResultName(UseResult result); // "success", "post", ...

// A Lua pass's runner (the script host's: script/ItemLua.h), resumed a frame at a time as ItemPass
// is
class ItemLuaPass
{
public:
    virtual ~ItemLuaPass() = default;
    enum class Status : uint8_t { FRAME, TEXT, DONE };
    // Runs to its next yield: FRAME (resume next frame), TEXT (text() printed: resume once it's
    // answered) or DONE (result())
    virtual Status Resume(GameState& state, ItemWorld& world, GameRandom& random) = 0;
    virtual const std::optional<uint16_t>& GetTextString() const = 0;
    virtual const std::string& GetTextLiteral() const = 0;
    virtual UseResult GetResult() const = 0;
};
// Makes a Lua pass's runner for item (nullptr: no host, a fault already logged)
using ItemLuaFactory = std::function<std::unique_ptr<ItemLuaPass>(const IU::Pass& pass, IU::Context context, uint8_t item)>;

// One pass, run a frame at a time
class ItemPass
{
public:
    // The frames ConsumeItem waits (ClearInventoryWindow: two VBlanks, as the oracle counts them)
    static constexpr int CONSUME_FRAMES = 2;

    ItemPass(const IU::Pass& pass, IU::Context context, const IU::Module& module, uint8_t item, ItemLuaFactory lua = {});
    enum class Status : uint8_t
    {
        FRAME, // yielded: call Run again on the next frame
        TEXT,  // a text to print (GetText): call TextDone once its prompt is answered, then Run
        DONE,  // GetResult
    };
    // A frame of it (the first call starts it). pad: the hardware joypad this frame (the raw pad,
    // before the engine's post-menu mask), which a dialogue step's text reads (UpdateControllerInputs)
    Status Run(GameState& state, ItemWorld& world, GameRandom& random, const Joypad& pad);
    void TextDone();
    // The text: a main string, or (Lua's item.say) a literal
    const std::optional<uint16_t>& GetTextString() const { return text; }
    const std::string& GetTextLiteral() const { return literal; }
    UseResult GetResult() const { return result; }
    bool Consumed() const { return consumed; }
    // "step 2/5 consume" (the debug overlay)
    std::string Describe() const;
    // Where the pass says what it can't do (none: nowhere)
    void SetLog(std::function<void(const std::string&)> to) { log = std::move(to); }

private:
    struct Frame
    {
        const std::vector<IU::Step>* steps;
        std::size_t index;
    };
    bool Holds(const IU::Test& test, GameState& state, ItemWorld& world);
    bool Holds(const std::vector<IU::Test>& tests, GameState& state, ItemWorld& world);
    int64_t Evaluate(const IU::Value& value, GameState& state, ItemWorld& world, GameRandom& random) const;
    // The world's room loads for a step (named); null if it has none: logged, the pass faulted
    ItemRoomLoads* NeedRoomLoads(ItemWorld& world, const char* step);
    // One step; false to yield (status set)
    bool Step(const IU::Step& step, GameState& state, ItemWorld& world, GameRandom& random);
    // The dialogue step's run after its flush frame: false to yield (a frame of the box taken, or the
    // pass faulted: status set), true once it is over with no frame taken (the pass goes on)
    bool StepDialogue(ItemWorld& world, const Joypad& pad);
    void Finish(UseResult with) { result = with; status = Status::DONE; stack.clear(); }
    void Fail();
    void Log(const std::string& line) const { if (log) log(line); }

    const IU::Pass& pass;
    IU::Context context;
    const IU::Module& module;
    uint8_t item;
    std::vector<Frame> stack;
    std::map<std::string, int64_t> locals;
    bool started = false;
    int wait = 0;
    Status status = Status::FRAME;
    bool failing = false; // Nothing happened printed: the pass ends once it's answered
    // The Pawn Ticket's drain: going round (its wait yields between steps)
    bool draining = false;
    const IU::Drain* drain_of = nullptr;
    // The dialogue step (PlayCutsceneScript): its id, FLUSHED after the flush frame (Begin next),
    // BOX while the box runs
    enum class Dialogue : uint8_t { NONE, FLUSHED, BOX };
    Dialogue dialogue = Dialogue::NONE;
    uint16_t dialogue_id = 0;
    // A load_room's CheckBell (bell: true), run once its frames are over
    bool bell = false;
    // The flag the lantern test found (CheckIfRoomIsLit's d0 and d1), which light_room sets
    std::optional<uint16_t> lantern;
    std::optional<uint16_t> text;
    std::string literal;
    UseResult result = UseResult::SUCCESS;
    bool consumed = false;
    std::unique_ptr<ItemLuaPass> lua;
    ItemLuaFactory lua_factory;
    std::function<void(const std::string&)> log;
};

// The game's item use, as the archive has it, and the capabilities the engine has
struct ItemUseProgram
{
    std::shared_ptr<const IU::ItemUseData> data;
    Capabilities capabilities = EngineCapabilities();
    ItemLuaFactory lua;
    // The items' names, for the placeholder (optional)
    std::function<std::string(uint8_t)> name;
    // Where each use's line goes (none: nowhere)
    std::function<void(const std::string&)> log;
    void Log(const std::string& line) const { if (log) log(line); }
    // The items whose missing capability has been logged (once each), and those whose Lua pass
    // faulted (disabled for the session: their later uses show the placeholder)
    mutable std::map<int64_t, bool> logged;
    mutable std::map<int64_t, bool> disabled;

    const IU::Entry* Find(uint8_t item) const;
    // The MenuText entry for item (ItemMenuSelect's extra text), or null
    const IU::MenuText* FindMenuText(uint8_t item) const;
};

// The menu's part of a use: begun as the use string has been printed and answered, a frame at a
// time from then until it's done
class ItemUseMenu
{
public:
    ItemUseMenu(std::shared_ptr<const ItemUseProgram> program, uint8_t item);
    // The Lua passes' runner (else the program's)
    void SetLua(ItemLuaFactory factory) { lua = std::move(factory); }
    // The extra text (ItemMenuSelect's MenuText: $19 with the explored percentage, $1A, $1B), if
    // the item has one: print it, then call Skip with whether B or Start is held as it's answered
    // (ItemMenuExit's ReadMenuExitButtons): held, the use is skipped (no UseItem, no post-use)
    std::optional<uint16_t> GetExtraText() const;
    // The explored percentage the extra text shows (SetNumber), with the rooms visited
    int64_t GetExploredPercent(const GameState& state) const;
    void Skip(bool held);

    enum class Status : uint8_t { FRAME, TEXT, DONE };
    // A frame of UseItem: the first sets g_ItemBeingUsed and starts the handler
    Status Tick(GameState& state, ItemWorld& world, GameRandom& random);
    void TextDone();
    const std::optional<uint16_t>& GetTextString() const { return text; }
    const std::string& GetTextLiteral() const { return literal; }
    UseResult GetResult() const { return result; }
    // Whether RunItemPostUse has a pass to run (g_ItemBeingUsed's bit 7, and the item's Post)
    bool PostArmed() const;
    std::string Describe() const;

private:
    std::shared_ptr<const ItemUseProgram> program;
    uint8_t item;
    const IU::Entry* entry;
    bool started = false;
    bool skipped = false;
    Status status = Status::FRAME;
    std::optional<uint16_t> text;
    std::string literal;
    UseResult result = UseResult::SUCCESS;
    std::unique_ptr<ItemPass> pass;
    ItemLuaFactory lua;
};

// CheckForLifestock (itemuse2.asm:297), by the module's life_stock_nearby (Item, Slots, Sound): the
// chime as it finds one
bool ChimeForLifeStock(const IU::Module& module, ItemWorld& world);
// CheckBell (floortypes.asm:549), as a room change ends: with bell_item (player_actions.yaml's
// room_change) carried at some time, if none are left too, that chime
void CheckBell(const IU::Module& module, const Inventory& inventory, uint8_t bell_item, ItemWorld& world);

// One line for the log: "Item 0 Pre: success, consumed"
std::string DescribeUse(uint8_t item, const char* pass, UseResult result, bool consumed);

} // namespace items

#endif // _ITEM_USE_RUNNER_H_
