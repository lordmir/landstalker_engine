#ifndef _CUTSCENE_RUNNER_H_
#define _CUTSCENE_RUNNER_H_

#include "cutscenes/CutsceneDialogue.h"

#include <landstalker/cutscenes/Cutscenes.h>

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The cutscene actions (the CSA_xxxx handlers, as cutscenes/CutsceneNNN.yaml and helpers.yaml hold
// them: liblandstalker's Cutscenes) run a frame at a time. The game runs a handler synchronously
// inside UpdateEntities, at the entity whose StartLoCutscene / StartHiCutscene record started it;
// the frames it waits (WaitUntilVBlank, Sleep, the dialogue box, the fades...) are frozen frames,
// each only the VBlank side. Here each of those frames is a Step that returns FRAME: the caller
// does the VBlank side and calls Step again on the next frame. The steps between two waits run in
// one Step, and those after the last wait in the Step that returns DONE.
//
// The runner does the control flow (if, repeat, call, goto, label, return, for_each_entity,
// wait_until), the data registers (let: d0-d7 and the saved copies, 32-bit as the 68000's), the
// entity and RAM fields (set, add, the bits), the flags and the dialogue (through CutsceneDialogue);
// a World does everything else (sound, fades, sprites, rooms...: Event), and holds the fields.
//
// Sizes: the files don't write an access's size; it comes from the operand. A hexadecimal immediate
// of 2, 4 or 8 digits is a byte, a word or a long (and a `let` of one replaces only those low bits
// of the register, as move.b/move.w do); a decimal immediate is moveq's (a sign-extended long) in a
// `let`, the field's own size elsewhere. A field's size otherwise is the table's (FieldSpec: a
// `{local}` stored to a word field is move.w). A comparison is unsigned (the 68000's bhi/bcs), at
// the immediate's size, or the field's.
namespace cutscene
{
using Landstalker::Cutscenes::Value;

// Whose fields: the entity the cutscene runs for (a5), the player, an entity slot (Sprite1 + n:
// slot 0 is the first entity after the player), or the entity that last talked (g_TalkingSprite)
struct Entity
{
    enum class Kind : uint8_t { SELF, PLAYER, SLOT, TALKER };
    Kind kind = Kind::SELF;
    int slot = 0;
    bool operator==(const Entity&) const = default;
};

// What an event did: the frames it took (the runner yields them), and its value for the steps that
// have one (`let: {dN: {random: n}}`: the number; `respawn`: 1 when the entity was placed, 0 when it
// wasn't, 2 when it wasn't and the for_each_entity it is in ends after this entity's steps: CSA_0157's
// loop counter, which ValidateSpritePosition clears for a collision with the player)
struct EventResult
{
    int frames = 0;
    uint32_t value = 0;
    // After its frames, a frame more each time World::Waiting still says so (RestoreBGM's wait for
    // the sound driver: a VBlank, then the test, again until it passes)
    bool poll = false;
};

class World
{
public:
    virtual ~World() = default;
    // An entity's field by its entity.inc name (CurrentHealth, RotationAndSize...) and size (1, 2 or
    // 4 bytes: a word from the field's byte on). Bits are the runner's (read, change, write).
    virtual uint32_t ReadField(const Entity& entity, std::string_view field, int size) = 0;
    virtual void WriteField(const Entity& entity, std::string_view field, int size, uint32_t value) = 0;
    // A RAM variable by its disassembly name (g_PlayerStatus, g_LockPlayerActions, g_BGM,
    // g_CurrentRoom, g_OriginalRoom, g_PrintNumericDwordValue, g_PlayerHurtTimer,
    // g_PlayerPendingHit, g_PlayerAnimation, g_YesNoPromptResult, g_FridayAnimation1/2,
    // gVDPSprFriday_Y), at a size
    virtual uint32_t ReadVar(std::string_view name, int size) = 0;
    virtual void WriteVar(std::string_view name, int size, uint32_t value) = 0;
    // The flag bytes (g_Flags + n)
    virtual uint8_t ReadFlagByte(int byte) = 0;
    virtual void WriteFlagByte(int byte, uint8_t value) = 0;
    // The steps the runner hands over: whether the world runs this one (the capability check, before
    // anything of the cutscene runs), and running it. operand is the step's operand with every
    // {local: dN} replaced by the register's value (a long). The names: sound, restart_bgm,
    // restore_bgm, redraw, refresh, rotate, hud, gold, health, take_item, hide, tile_swap,
    // open_door, heightmap, fade, darken, palette, visual_effect, textbox, load_room, playback,
    // playback_word, room_transition, ground_from_heightmap, handover, skip_records, set_behaviour,
    // respawn, random, intro_text, island_map, lithograph, swap_appearance, sword_effect_tiles,
    // retype_enemy, motion_program, shop_event, ending, credits, end_game, friday_wait
    virtual bool Supports(std::string_view event) const = 0;
    virtual EventResult Event(std::string_view event, const Value& operand) = 0;
    // Whether the world keeps an entity field the steps write (by its entity.inc name): the
    // capability check's too, so a cutscene writing one it doesn't is refused before it runs
    virtual bool SupportsField(std::string_view /*field*/) const { return true; }
    // The same of the player's (a `player:` target's writes): a world may keep a field of the
    // entities' it doesn't keep of the player's; by default SupportsField's answer
    virtual bool SupportsPlayerField(std::string_view field) const { return SupportsField(field); }
    // Whether the world has a field of the player's to read (a `from: {player: ...}`, a `player:` test):
    // one it hasn't would read 0, so the capability check refuses the cutscene
    virtual bool SupportsPlayerRead(std::string_view /*field*/) const { return true; }
    // Whether it keeps a RAM value (a `ram:` key's g_ name, read or written): one it doesn't would
    // be read as 0 and written to nothing, so the capability check refuses the cutscene
    virtual bool SupportsVar(std::string_view /*name*/) const { return true; }
    // A form of a step the world Supports but doesn't run (its operand as the file has it, before
    // the locals): what it is, or "" (the capability check's too)
    virtual std::string Unsupported(std::string_view /*event*/, const Value& /*operand*/) const { return {}; }
    // An event's poll (EventResult::poll): true while it still waits, tested after each frame
    virtual bool Waiting() { return false; }
    // (xf stage 3) Asked after each Event: not "" if the step couldn't be done as it resolved at run
    // time (a swap_appearance whose `self` names the player or no entity of the room), the fault's
    // reason, given once: the cutscene faults (what ran before it stays)
    virtual std::string TakeFault() { return {}; }
};

// (API 12) A cutscene's Lua: body (cutscenes/CutsceneNNN.yaml's Lua:), run as a coroutine on the
// archive's Lua host (docs/lua_api.md, Cutscenes and dialogue): each Resume runs the body to its next
// blocking call (a wait, a dialogue, a fade, a room load, a run) or its end, which the runner then
// does as the steps' would. The host's (the engine's: RoomSession's CutsceneWorld).
class LuaBodies
{
public:
    struct Segment
    {
        enum class Kind : uint8_t
        {
            FAULT,     // The segment failed (text: why; its writes rolled back): the cutscene stops
            END,       // The body returned (flag: cutscene.abandon())
            WAIT,      // value frames
            DIALOGUE,  // Cutscene dialogue value (the seam's), its Yes/No the next Resume's answer
            SAY,       // A text box of text (the seam's, as a dialogue's; flag: (API 15) kept up after)
            FADE,      // The steps' fade: text the shade, flag in (else out)
            LOAD_ROOM, // The steps' load_room of fields' room (text the display): the cutscene ends there
            RUN,       // Cutscene value, inline
        };
        Kind kind = Kind::END;
        int64_t value = 0;
        std::string text;
        bool flag = false;
        std::vector<std::pair<std::string, int64_t>> fields;
    };
    virtual ~LuaBodies() = default;
    // Cutscene index's body made ready (nothing of it run): its id, or 0 (why says why)
    virtual int Open(int cutscene, std::string& why) = 0;
    // Its next segment; answer: the last DIALOGUE's Yes/No
    virtual Segment Resume(int body, std::optional<bool> answer) = 0;
    virtual void Close(int body) = 0;
    // limits.cutscene_frames: the frames a cutscene's Lua may wait in all (nullopt unlimited)
    virtual std::optional<uint64_t> FrameCap() const = 0;
};

// A field key of the files (set/add/if/from): the struct field, its size, and the bit for a bit key
// (-1 none). Keys of the player's own RAM (hurt_timer...) have var set instead of field.
struct FieldSpec
{
    std::string_view key;
    std::string_view field;
    int size = 1;
    int bit = -1;
    std::string_view var;
};
// nullptr for a key the engine doesn't know
const FieldSpec* FindField(std::string_view key);
// The bytes a set/add of the field writes from its offset, by its operand (an immediate's digits:
// anim_ctrl: 0x8141 is a word over AnimCtrl and SpriteGraphic; a {local}'s or a decimal's the
// field's own size): what the capability check asks the world to keep, byte by byte
int WriteSize(const FieldSpec& spec, const Value& v, bool add);

// What a body names that the runner's vocabulary doesn't (the reader's strict check, beyond
// liblandstalker's Check): an entity field no key of FindField's, a set/add target or a top-level
// value that isn't one, a `ram:` name the game's RAM doesn't have, a test that isn't one, a
// dialogue key other than id/hold/local, a hold below 1 or an id at or past dialogues (when given), a fade's colour
// other than dark/white/black. "" if none, else "<path>: <what>".
std::string CheckVocabulary(const Value& body, std::optional<int> dialogues = std::nullopt);
// CheckVocabulary over a set's cutscenes (the steps', not the Lua ones) and helpers: "" or
// "cutscenes/CutsceneNNN.yaml: <path>: <what>" (helpers.yaml: <name>: ...) for the first problem.
// A game isn't played from a set with one (main's Init).
std::string CheckVocabulary(const Landstalker::Cutscenes::CutsceneSet& set, std::optional<int> dialogues = std::nullopt);

class Runner
{
public:
    enum class Status : uint8_t
    {
        FRAME,       // A frame waited: the VBlank side, then Step again next frame
        DONE,        // Returned (abandoned() says how)
        UNSUPPORTED, // Needs what the world hasn't (missing()): nothing of it ran
        FAULT,       // A step the runner can't do (error()); what ran before it stays
    };
    using LogFunction = std::function<void(const std::string&)>;

    Runner(const Landstalker::Cutscenes::CutsceneSet& set, World& world, CutsceneDialogue& dialogue, LogFunction log = {});
    ~Runner();
    Runner(const Runner&) = delete;
    Runner& operator=(const Runner&) = delete;
    // (API 12) The Lua host's bodies: without, a Lua: cutscene is refused (Missing)
    void SetLua(LuaBodies* bodies) { lua = bodies; }

    // The first event a cutscene needs (through its calls and gotos) the world doesn't run, or ""
    std::string Missing(int index) const;

    // Starts cutscene index (d0 = index as the game's dispatch leaves it). UNSUPPORTED (nothing run)
    // if it needs what the world hasn't; else Step runs it.
    Status Start(int index);
    Status Step(const Joypad& pad = {});

    // (EB fix-up) A helper of the set run to its end now, inside the step running (a world's event
    // that runs a routine of the game's helpers: CSA_00B2's ZakFlapWings, a step of a motion_program
    // each frame): its steps as a call's, the registers its, the cutscene's waits kept. A step that
    // waits (a frame, the dialogue, a wait_until, a world's poll) can't run inside one: the cutscene
    // faults (false, Error()), as does a helper the set hasn't or that is raw
    bool RunNow(const std::string& helper);
    bool Running() const { return running; }
    bool Abandoned() const { return abandoned; }
    const std::string& MissingName() const { return missing; }
    const std::string& Error() const { return error; }
    // Whether the error is a Lua body's (its call faulted, or it waited past limits.cutscene_frames)
    bool LuaFault() const { return lua_fault; }
    int Index() const { return index; }
    // The data registers (d0-d7 and saved_d0-saved_d7), as the steps left them
    uint32_t Register(const std::string& name) const;

    // The step the runner is at, for the debug overlay ("Do[3]: dialogue")
    std::string Where() const;

private:
    struct Frame
    {
        enum class Kind : uint8_t { BODY, CALL, BRANCH, REPEAT, UNTIL, EACH, LUA };
        Kind kind = Kind::BODY;
        const Value* list = nullptr;
        std::size_t pc = 0;
        int64_t remaining = 0;          // REPEAT: runs left after this one
        const Value* until = nullptr;   // UNTIL: the test after each run
        int slot = 0, end = 0;          // EACH: this slot, the one past the last
        std::string name;               // CALL / BODY: the cutscene or helper (for Where and labels)
        int body = 0;                   // LUA: the body (LuaBodies; list null)
    };

    void Fail(const std::string& message);
    const Value* BodyOf(const std::string& target, std::string* name) const;
    bool EnterAt(const Value* body, const std::string& name, const std::string& label, Frame::Kind kind);
    // A list run to its end: a REPEAT, UNTIL or EACH frame that runs it again (true: its pc back to 0)
    bool Again(Frame& f);
    // (API 12) A Lua: cutscene: whether it is one, entering it, its next segment, and every body
    // on the stack closed
    bool IsLua(int cutscene) const;
    bool EnterLua(int cutscene);
    std::optional<Status> StepLua();
    void CloseLua();
    bool FindLabel(const Value& list, const std::string& label, std::vector<std::pair<const Value*, std::size_t>>& path) const;
    void Need(const Value& body, std::vector<std::string>& seen, std::string& out) const;

    // One step; false when it waits (the frames are pending)
    bool Run(const Value& step);
    bool Test(const Value& test);
    bool TestEntity(const Entity& entity, const Value& fields);
    bool Compare(uint32_t value, int size, const Value& want, const char* rel);
    uint32_t Resolve(const Value& v, int* size = nullptr);
    uint32_t ReadRef(const Value& ref, int* size);
    Value Locals(const Value& v);
    void Let(const std::string& reg, const Value& v);
    void Assign(const Value& target, bool add);
    void AssignEntity(const Entity& entity, const Value& fields, bool add);
    void AssignFlags(const Value& spec, bool add);
    void AssignTop(const std::string& key, const Value& v, bool add);
    std::optional<Entity> EntityOf(const std::string& key, const Value& v, const Value** fields);
    void Dialogue(const Value& operand);
    bool Event(const std::string& name, const Value& operand, uint32_t* value = nullptr);
    bool Flag(int flag);
    void SetFlag(int flag, bool on);

    const Landstalker::Cutscenes::CutsceneSet& set;
    World& world;
    CutsceneDialogue& dialogue;
    LogFunction log;

    int index = -1;
    bool running = false;
    bool abandoned = false;
    std::string missing;
    std::string error;
    std::vector<Frame> stack;
    std::array<uint32_t, 8> d{};
    std::array<uint32_t, 8> saved{};
    int pending = 0;              // Frames still to wait before the next step
    enum class Phase : uint8_t { NONE, FLUSHED, BOX } phase = Phase::NONE;
    DialogueRequest request;
    const Value* polling = nullptr; // wait_until: tested after each frame
    bool world_wait = false;        // An event's poll (EventResult::poll): World::Waiting after each frame
    bool placed = false;          // respawn's result, for `if: placed`
    LuaBodies* lua = nullptr;
    bool lua_fault = false;
    uint64_t lua_frames = 0;           // The frames its Lua waited (limits.cutscene_frames)
    std::optional<bool> lua_answer;    // The last dialogue's Yes/No, for the Lua body's next resume
};
} // namespace cutscene

#endif // _CUTSCENE_RUNNER_H_
