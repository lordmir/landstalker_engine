// RoomSession's cutscene actions (the cutscene design, §5.3): the runner (cutscene::Runner) over the
// session's room, entities, player and game state, inside UpdateEntities (Pause::CUTSCENE)
#include "RoomSession.h"

#include "EnemyStats.h"
#include "EngineWorld.h"
#include "RoomExits.h"
#include "TileSwaps.h"
#include "cutscenes/CutsceneDialogue.h"
#include "cutscenes/CutsceneRunner.h"
#include "dialogue/TextPrinter.h"
#include "state/GameRules.h"

#include <landstalker/cutscenes/Cutscenes.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <format>
#include <optional>
#include <string_view>

namespace Cs = Landstalker::Cutscenes;
using cutscene::Value;

namespace
{
    constexpr int CUTSCENE_BLACK = 7; // GetDarkness' black

    // The struct fields (entity.inc) the cutscene world keeps, by offset: a field is read and written
    // as the struct's bytes from its offset, big-endian, so a word over two byte fields (X:Y, the
    // BehavParam:BehavCmd word) is the two. kept: whose it is kept of, so who a cutscene may write it of
    // (a write of any other is refused before anything runs); all are read, but for the player's that
    // PlayerField hasn't (a cutscene that reads one is refused too). Written of the player, not their
    // centre and hitbox words (worked out from where they are), MovedDirFlags (Player.cpp's
    // MOVED_ALL_DIRECTIONS) nor what only a script or a spawn has; of an entity, not TempHealth (the
    // player's), nor SpriteGraphic and SpriteType, which swap_appearance changes
    enum class Kept
    {
        BOTH,
        PLAYER,
        ENTITY,
    };
    struct FieldAt
    {
        std::string_view name;
        int offset;
        Kept kept = Kept::BOTH;
    };
    constexpr FieldAt FIELDS[] = {
        {"X", 0x00}, {"Y", 0x01}, {"SubX", 0x02}, {"SubY", 0x03}, {"RotationAndSize", 0x04}, {"Height", 0x05},
        {"StateFlags", 0x08}, {"Speed", 0x09}, {"AnimCtrl", 0x0A}, {"SpriteGraphic", 0x0B, Kept::PLAYER}, {"InteractFlags", 0x0C},
        {"AnimPhase", 0x0D}, {"Z", 0x12}, {"CentreX", 0x14, Kept::ENTITY}, {"CentreY", 0x16, Kept::ENTITY},
        {"HitBoxXStart", 0x18, Kept::ENTITY}, {"HitBoxXEnd", 0x1A, Kept::ENTITY}, {"HitBoxYStart", 0x1C, Kept::ENTITY},
        {"HitBoxYEnd", 0x1E, Kept::ENTITY}, {"FallRate", 0x20}, {"JumpRate", 0x21}, {"GroundHeight", 0x22},
        {"GroundType", 0x23}, {"AnimationIndex", 0x24}, {"AnimationIndex1", 0x25}, {"AnimationFrame", 0x26},
        {"AnimationFrame1", 0x27}, {"BehavParam", 0x2A, Kept::ENTITY}, {"BehavCmd", 0x2B, Kept::ENTITY}, {"QueuedAction", 0x2C}, {"Action1", 0x2D},
        {"PrevAction", 0x2E}, {"AnimAction1", 0x2F}, {"CombatFlags", 0x38}, {"FloorHeight", 0x39},
        {"SpriteType", 0x3B, Kept::PLAYER}, {"AttackStrength", 0x3C}, {"CurrentHealth", 0x3E}, {"CurrentSubHealth", 0x3F},
        {"InitX", 0x40, Kept::ENTITY}, {"InitY", 0x41, Kept::ENTITY}, {"RenderFlags", 0x48},
        {"InitInteractFlags", 0x4C, Kept::ENTITY}, {"InitZ", 0x52, Kept::ENTITY}, {"HitBoxZEnd", 0x54}, {"HitBoxSubZEnd", 0x55},
        {"TempHealth", 0x58, Kept::PLAYER}, {"RepeatCount", 0x66, Kept::ENTITY}, {"MovedDirFlags", 0x6D, Kept::ENTITY}, {"AnimFlags", 0x6F}, {"MaxHealth", 0x7E},
    };
    // (CurrentSubHealth and HitBoxSubZEnd are the low bytes of the health and HitBoxZEnd words the
    // engine keeps, which a word's write covers: Runner::Need asks for every field a write covers)
    const FieldAt* FindFieldAt(std::string_view name)
    {
        const auto at = std::find_if(std::begin(FIELDS), std::end(FIELDS), [name](const FieldAt& f) { return f.name == name; });
        return at != std::end(FIELDS) ? at : nullptr;
    }
    std::optional<int> FieldOffset(std::string_view name)
    {
        const FieldAt* f = FindFieldAt(name);
        return f ? std::optional<int>(f->offset) : std::nullopt;
    }
    std::string Hex(unsigned value, int digits)
    {
        char text[16];
        std::snprintf(text, sizeof text, "$%0*X", digits, value);
        return text;
    }
    std::string Label(uint16_t id)
    {
        char text[48];
        std::snprintf(text, sizeof text, "Cutscene%03u (CSA_%04X)", static_cast<unsigned>(id), static_cast<unsigned>(id));
        return text;
    }
    bool Is(const Value& v, const char* text) { return v.IsStr() && v.text == text; }
    const Value* Key(const Value& v, const char* key) { return v.IsMap() ? v.Find(key) : nullptr; }
    int64_t Number(const Value* v, int64_t otherwise = 0) { return v && (v->IsInt() || v->type == Value::Type::BOOL) ? v->number : otherwise; }
} // namespace

// The running cutscene's own state: who started it, its frames, and the RAM it keeps that the
// engine doesn't (g_CurrentRoom as it writes it before a load)
struct RoomSession::Cutscene
{
    uint16_t id = 0;
    std::size_t entity = 0;       // The entity that started it (its index among the room's)
    std::string room_name;        // Its room, for the overlay
    int frame = 0;                // Its frames so far (the first, where it started, 0)
    bool loaded_room = false;     // A load_room ran: its caller's room is gone
    uint16_t current_room = 0;    // g_CurrentRoom (set: {room}), loaded by load_room
    std::vector<bool> frame_dirty; // AnimCtrl's AC_FRAME_DIRTY written, by entity: posed afresh at the next redraw
    bool text_wait = false;       // A `textbox:` step's frames on the script textbox, until it's idle
    bool shop_wait = false;       // A `shop_event:` step's frames: the action sequence's, until it's done
    // The colours: a fade's steps (from a level, a step each step_frames, steps of them, up or down:
    // RoomSession::GetDarkness' levels), from frame start; and _fadeSteps' count since InitFadeToBlackParams
    int shade_from = 0, shade_dir = 0, shade_steps = 0, shade_step_frames = 1, shade_start = 0;
    bool shade_whole = false;     // The fade is of all 64 colours (RoomSession::IsWholePaletteFade)
    int blank_at = -1;            // FadeOutToDarkness blanks the screen after this frame
    int unblank_at = -1;          // FadeInFromDarkness unblanks it as this frame starts
    int bell_at = -1;             // WarpToRoom's CheckBell (load_room's bell) runs as this frame starts
    int darken_count = 0;
    bool restore_wait = false;    // RestoreBGM's WaitUntilZ80Ready, g_BGM sent once it's over
    bool talk = false;            // A talk's action (or a sign's, or cutscene.start's): no caller
    bool collapse = false;        // (CB13) The collapse's (LoadPlayerSpecialAnimation's): no caller, the frame on at :46
    // (CB12A) A motion_program's run (CSA_00B2: Zak's flight with Lara): the pair's first entity, the
    // program's [routine, count] pairs, the pair it is on and the steps of it left (count + 1 at first)
    struct Motion
    {
        std::size_t entity = 0;
        std::vector<std::pair<uint8_t, uint8_t>> program;
        std::size_t at = 0;
        int left = 0;
    };
    std::optional<Motion> motion;
    int Shade() const
    {
        const int t = frame - shade_start;
        if (shade_dir == 0 || t < 0)
        {
            return shade_from;
        }
        return shade_from + shade_dir * std::min(t / shade_step_frames + 1, shade_steps);
    }
};

class RoomSession::CutsceneWorld final : public cutscene::World, public cutscene::LuaBodies
{
public:
    explicit CutsceneWorld(RoomSession* session) : session(session) {}
    RoomSession* session;

    // (API 12) The Lua: bodies, on the session's host
    int Open(int cutscene, std::string& why) override;
    Segment Resume(int body, std::optional<bool> answer) override;
    void Close(int body) override;
    std::optional<uint64_t> FrameCap() const override;

    uint32_t ReadField(const cutscene::Entity& entity, std::string_view field, int size) override
    {
        const std::optional<int> offset = FieldOffset(field);
        if (!offset)
        {
            return 0;
        }
        uint32_t value = 0;
        for (int k = 0; k < size; ++k)
        {
            value = value << 8 | GetByte(entity, *offset + k);
        }
        return value;
    }
    void WriteField(const cutscene::Entity& entity, std::string_view field, int size, uint32_t value) override
    {
        const std::optional<int> offset = FieldOffset(field);
        if (!offset)
        {
            return;
        }
        for (int k = 0; k < size; ++k)
        {
            SetByte(entity, *offset + k, static_cast<uint8_t>(value >> (8 * (size - 1 - k))));
        }
    }
    bool SupportsField(std::string_view field) const override
    {
        const FieldAt* f = FindFieldAt(field);
        return f && f->kept != Kept::PLAYER;
    }
    bool SupportsPlayerField(std::string_view field) const override
    {
        const FieldAt* f = FindFieldAt(field);
        return f && f->kept != Kept::ENTITY;
    }
    bool SupportsPlayerRead(std::string_view field) const override
    {
        const std::optional<int> offset = FieldOffset(field);
        return offset && PlayerField(*offset).has_value();
    }
    bool SupportsVar(std::string_view name) const override
    {
        // ReadVar's and WriteVar's: the RAM the session keeps
        static constexpr std::string_view KEPT[] = {"g_PlayerStatus", "g_LockPlayerActions", "g_BGM", "g_CurrentRoom", "g_OriginalRoom",
                                                    "g_PrintNumericDwordValue", "g_PlayerHurtTimer", "g_PlayerPendingHit", "g_PlayerAnimation",
                                                    "g_YesNoPromptResult", "g_FridayAnimation1", "g_FridayAnimation2", "gVDPSprFriday_Y"};
        return std::find(std::begin(KEPT), std::end(KEPT), name) != std::end(KEPT);
    }

    uint32_t ReadVar(std::string_view name, int size) override;
    void WriteVar(std::string_view name, int size, uint32_t value) override;
    uint8_t ReadFlagByte(int byte) override
    {
        GameState* state = session->state.get();
        return state && byte >= 0 && static_cast<std::size_t>(byte) < state->flags.ByteCount() ? state->flags.Byte(static_cast<std::size_t>(byte)) : 0;
    }
    void WriteFlagByte(int byte, uint8_t value) override
    {
        GameState* state = session->state.get();
        if (state && byte >= 0 && static_cast<std::size_t>(byte) < state->flags.ByteCount())
        {
            state->flags.SetByte(static_cast<std::size_t>(byte), value);
        }
    }
    bool Supports(std::string_view event) const override;
    std::string Unsupported(std::string_view event, const Value& operand) const override;
    cutscene::EventResult Event(std::string_view event, const Value& operand) override;
    bool Waiting() override;
    // (xf stage 3) A step's run-time fault (SwapAppearance's), taken once
    std::string TakeFault() override { return std::exchange(fault, {}); }
    // The script textbox's next frame (a `textbox:` step's): whether it took one
    bool StepText();

private:
    // The entity's index among the room's, or none for the player (or for a slot past the room's:
    // nothing there)
    struct Who
    {
        bool player = false;
        std::optional<std::size_t> index;
    };
    Who Resolve(const cutscene::Entity& entity) const
    {
        using Kind = cutscene::Entity::Kind;
        switch (entity.kind)
        {
        case Kind::PLAYER:
            return {true, std::nullopt};
        case Kind::SELF:
            if (self_as)
            {
                return {false, self_as};
            }
            return {false, session->cutscene ? std::optional<std::size_t>(session->cutscene->entity) : std::nullopt};
        case Kind::TALKER:
        {
            const std::optional<int> body = session->actions.TalkingEntity();
            if (!body || *body <= 0)
            {
                return {body && *body == 0, std::nullopt};
            }
            return {false, static_cast<std::size_t>(*body - 1)};
        }
        case Kind::SLOT:
            return {false, entity.slot >= 0 ? std::optional<std::size_t>(static_cast<std::size_t>(entity.slot)) : std::nullopt};
        }
        return {};
    }
    bool Valid(std::size_t index) const
    {
        return index < session->entities.GetEntities().size() && index + 1 < session->player.GetSprites().size() &&
               index < session->behaviours.GetEntities().size();
    }
    uint8_t GetByte(const cutscene::Entity& entity, int offset);
    void SetByte(const cutscene::Entity& entity, int offset, uint8_t value);
    // A byte of the player's struct by its offset: none for one the engine doesn't keep (which the
    // capability check asks: SupportsPlayerRead), read as 0
    std::optional<uint8_t> PlayerField(int offset) const;
    uint8_t PlayerByte(int offset) const { return PlayerField(offset).value_or(0); }
    void SetPlayerByte(int offset, uint8_t value);
    // A byte of the player's appearance written: the state's, and the player's in the room
    void SetPlayerLook(uint8_t PlayerLook::*byte, uint8_t value);
    uint8_t EntityByte(std::size_t index, int offset);
    void SetEntityByte(std::size_t index, int offset, uint8_t value);
    // A word field's half written: the word with that byte replaced
    static uint16_t Half(uint16_t word, int offset, uint8_t value)
    {
        return (offset & 1) ? static_cast<uint16_t>((word & 0xFF00) | value) : static_cast<uint16_t>((word & 0x00FF) | value << 8);
    }
    static uint8_t Of(uint16_t word, int offset) { return (offset & 1) ? static_cast<uint8_t>(word) : static_cast<uint8_t>(word >> 8); }
    void Log(const std::string& message)
    {
        if (const auto& log = session->entities.GetData().log)
        {
            log(message);
        }
    }
    void Sound(uint8_t sound)
    {
        session->QueueActionSound(sound);
        if (session->music_clock)
        {
            session->music_clock->Command(sound);
        }
    }
    void Shade(int from, int dir, int steps, int step_frames, bool whole = false)
    {
        Cutscene& c = *session->cutscene;
        c.shade_whole = whole;
        c.shade_from = from;
        c.shade_dir = dir;
        c.shade_steps = steps;
        c.shade_step_frames = step_frames;
        c.shade_start = c.frame;
    }
    cutscene::EventResult LoadRoom(const Value& operand);
    cutscene::EventResult Script(std::string_view event, const Value& operand);
    // (CB12A) motion_program: the operand's pair (self, or an entity's index) and program checked
    // (Unsupported's reason, or ""); a word of an entity changed by delta (Z, HitBoxZEnd, CentreX...);
    // a routine of CSA_00B2's table run on the pair; ZakFlapWings on the first; one frame's step
    std::string MotionRefusal(const Value& operand) const;
    void AddWord(std::size_t index, int offset, int delta);
    void MotionRoutine(std::size_t entity, uint8_t routine);
    void FlapWings(std::size_t entity);
    void MotionStep();
    // (EB fix-up) ZakFlapWings is the set's helper (cutscenes/helpers.yaml's zak_flap_wings, which
    // goes to flap_common), run by the runner inside the step (Runner::RunNow) with self the pair's
    // first entity (self_as, while it runs)
    static constexpr const char* FLAP_WINGS = "zak_flap_wings";
    std::optional<std::size_t> self_as;
    // (CB12A) LoadSprites: the entities posed where their bodies are (those a write marked, afresh), the
    // sprites listed again (the redraw step's, and each frame of a motion_program's)
    void Redraw();
    // (CB13) retype_enemy (CSA_0031, CSA_0032's head): an entity slot retyped, by the counter byte's
    // entry of the enemies list (by_wins) or to a type (to)
    void RetypeEnemy(const Value& operand);
    // (CB13) An entity's InteractFlags or InitInteractFlags bit by its field key (hostile, talkable,
    // init_hostile: the disassembly's IF_ names), set or cleared
    void SetEntityBit(std::size_t index, const char* key, bool on);
    // (xf stage 3) swap_appearance ([a, b]: SwapSpriteAppearance's d0 and d1): the form refused
    // before anything runs (SwapRefusal's reason, or ""): an operand not a number, self or
    // {self_plus: k}, one that names the player (d0 -1: the game's arithmetic reaches Player_X's
    // struct and the player's piece buffer, which the engine doesn't swap), a number past the room's
    // entities (with a room loaded); an operand resolved (SwapSlot: the byte the template computes,
    // ext.w'd as the routine does; none for a form refused); the swap (the cutscene's fault for a
    // `self` that resolves to the player or past the room's entities)
    std::string SwapRefusal(const Value& operand) const;
    std::optional<int> SwapSlot(const Value& item, std::optional<int> self) const;
    cutscene::EventResult SwapAppearance(const Value& operand);
    // shop_event (CSA_00F0's jmp RunShopWelcome, CSA_00F1's to RunShopSteal and RunShopFarewell): the
    // shop's dialogue by the original room's record, the first of its frames this one, the rest Waiting's
    cutscene::EventResult ShopEvent(const Value& operand);
    // respawn (CSA_0157): the entity back where it spawned (EntityBehaviours::PlaceAtSpawn), the
    // caller's place validated; its value as EventResult has it
    cutscene::EventResult Respawn(const Value& operand);
    std::string fault; // TakeFault's
};

uint8_t RoomSession::CutsceneWorld::GetByte(const cutscene::Entity& entity, int offset)
{
    const Who who = Resolve(entity);
    if (who.player)
    {
        return PlayerByte(offset);
    }
    if (who.index && Valid(*who.index))
    {
        return EntityByte(*who.index, offset);
    }
    // The slot after the room's last entity holds the list's end, $FFFF over its X:Y word
    // (the room load's _endTable, loadroomsprites.asm:542-544), which for_each_entity stops at; its other bytes, and the slots past
    // it, are ClearSpriteTable's zeros
    return who.index && *who.index == session->entities.GetEntities().size() && (offset == 0x00 || offset == 0x01) ? 0xFF : 0;
}

void RoomSession::CutsceneWorld::SetByte(const cutscene::Entity& entity, int offset, uint8_t value)
{
    const Who who = Resolve(entity);
    if (who.player)
    {
        SetPlayerByte(offset, value);
    }
    else if (who.index && Valid(*who.index))
    {
        SetEntityByte(*who.index, offset, value);
    }
}

std::optional<uint8_t> RoomSession::CutsceneWorld::PlayerField(int offset) const
{
    const Player& player = session->player;
    const SpriteBody& body = player.GetSprites()[0];
    const EntityPosition& p = player.GetPosition();
    GameState* state = session->state.get();
    const SpritePose& pose = player.GetPose();
    switch (offset)
    {
    case 0x00: return static_cast<uint8_t>(p.x);
    case 0x01: return static_cast<uint8_t>(p.y);
    case 0x02: return static_cast<uint8_t>(p.sub_x);
    case 0x03: return static_cast<uint8_t>(p.sub_y);
    case 0x04: return static_cast<uint8_t>(static_cast<int>(p.facing) << 6 | body.size);
    case 0x05: return body.height;
    case 0x08: return body.state_flags;
    case 0x09: return body.speed;
    case 0x0A: return player.GetLook().anim_ctrl;
    case 0x0B: return player.GetLook().graphic;
    case 0x0C: return body.interact;
    case 0x0D: return player.GetAnimation().GetPhase();
    case 0x12: case 0x13: return Of(static_cast<uint16_t>(p.z), offset);
    case 0x14: case 0x15: return Of(body.centre_x, offset);
    case 0x16: case 0x17: return Of(body.centre_y, offset);
    case 0x18: case 0x19: return Of(body.box.x_start, offset);
    case 0x1A: case 0x1B: return Of(body.box.x_end, offset);
    case 0x1C: case 0x1D: return Of(body.box.y_start, offset);
    case 0x1E: case 0x1F: return Of(body.box.y_end, offset);
    case 0x20: return body.fall_rate;
    case 0x21: return body.jump_rate;
    case 0x22: case 0x23: return Of(body.ground, offset);
    case 0x24: case 0x25: return Of(static_cast<uint16_t>(pose.animation * 4), offset);
    case 0x26: case 0x27: return Of(static_cast<uint16_t>(pose.frame * 4), offset);
    // Player_Action: the word the tick's walk and the action button wrote (the carry's $C0 in Action1)
    case 0x2C: case 0x2D: return Of(player.GetState().action, offset);
    case 0x2E: case 0x2F: return Of(player.GetAnimation().GetPreviousAction(), offset);
    case 0x38: return body.combat_flags;
    case 0x39: return body.floor_height;
    case 0x3B: return player.GetLook().sprite_type;
    case 0x3C: case 0x3D: return Of(state ? state->transient.combat.pending_hit.strength : body.attack_strength, offset);
    case 0x3E: case 0x3F: return Of(state ? state->health : body.health, offset);
    case 0x48: return static_cast<uint8_t>((body.layout_dirty ? 0x80 : 0) | (state ? state->transient.combat.hit_effect : 0));
    case 0x54: case 0x55: return Of(body.box.z_end, offset);
    case 0x58: case 0x59: return Of(state ? state->transient.temp_health : 0, offset);
    case 0x6D: return body.moved_dir_flags;
    case 0x6F: return player.GetLook().anim_flags;
    case 0x7E: case 0x7F: return Of(state ? state->max_health : body.max_health, offset);
    default: return std::nullopt;
    }
}

void RoomSession::CutsceneWorld::SetPlayerLook(uint8_t PlayerLook::*byte, uint8_t value)
{
    PlayerLook look = session->player.GetLook();
    look.*byte = value;
    session->player.SetLook(look);
    if (session->state)
    {
        session->state->transient.look = look;
    }
}

void RoomSession::CutsceneWorld::SetPlayerByte(int offset, uint8_t value)
{
    Player& player = session->player;
    SpriteBody& body = player.GetSprites()[0];
    EntityPosition p = player.GetPosition();
    GameState* state = session->state.get();
    if (offset <= 0x03 || offset == 0x12 || offset == 0x13)
    {
        // The view stays where it is until the room it loads next (GetCameraAnchor)
        session->HoldView();
    }
    switch (offset)
    {
    case 0x00: p.x = value; player.SetPosition(p); return;
    case 0x01: p.y = value; player.SetPosition(p); return;
    case 0x02: p.sub_x = value; player.SetPosition(p); return;
    case 0x03: p.sub_y = value; player.SetPosition(p); return;
    case 0x04:
        // (Their size is physics.yaml's: InitPlayerBody's)
        player.SetFacing(static_cast<Facing>(value >> 6));
        return;
    case 0x05: body.height = value; return;
    case 0x08: body.state_flags = value; return;
    // (A form's animator steps by it: Player::Animate. g_PlayerSpeed is no field of theirs)
    case 0x09: body.speed = value; return;
    // (A new graphic shows from the next LoadSprites, which loads its tiles: RoomSession::LoadPlayerTiles)
    case 0x0A: SetPlayerLook(&PlayerLook::anim_ctrl, value); return;
    case 0x0B: SetPlayerLook(&PlayerLook::graphic, value); return;
    case 0x0C:
        // IF_HURT, IF_NO_ROTATE and IF_NO_DRAW are combat's (the state's); the rest the body's
        body.interact = value;
        if (state)
        {
            state->transient.combat.hurt = (value & SpriteBody::IF_HURT) != 0;
            state->transient.combat.no_rotate = (value & SpriteBody::IF_NO_ROTATE) != 0;
            state->transient.combat.no_draw = (value & SpriteBody::IF_NO_DRAW) != 0;
            session->SyncPlayerCombat();
        }
        return;
    case 0x0D: player.SetAnimPhase(value); return;
    case 0x12: case 0x13: p.z = Half(static_cast<uint16_t>(p.z), offset, value); player.SetPosition(p); return;
    case 0x20: player.SetRates(value, player.GetState().jump_rate); return;
    case 0x21: player.SetRates(player.GetState().fall_rate, value); return;
    case 0x22: case 0x23: player.SetGround(Half(player.GetState().ground, offset, value)); return;
    case 0x24: case 0x25:
    {
        const SpritePose pose = player.GetPose();
        player.SetSpecialPose(Half(static_cast<uint16_t>(pose.animation * 4), offset, value) / 4, pose.frame);
        return;
    }
    case 0x26: case 0x27:
    {
        const SpritePose pose = player.GetPose();
        player.SetSpecialPose(pose.animation, Half(static_cast<uint16_t>(pose.frame * 4), offset, value) / 4);
        return;
    }
    // Player_Action, which UpdatePlayerSprite poses them by later in the frame and the next frame's
    // controls clear (but for the climb); and Player_PrevAction, which it is compared with
    case 0x2C: case 0x2D: player.SetAction(Half(player.GetState().action, offset, value)); return;
    case 0x2E: case 0x2F: player.SetPreviousAction(Half(player.GetAnimation().GetPreviousAction(), offset, value)); return;
    case 0x38: body.combat_flags = value; return;
    case 0x39: player.SetFloor(value); return;
    case 0x3B: SetPlayerLook(&PlayerLook::sprite_type, value); return;
    case 0x3C: case 0x3D:
        if (state)
        {
            // Player_AttackStrength: the pending hit's (as the tick's start takes it)
            state->transient.combat.pending_hit.strength = Half(state->transient.combat.pending_hit.strength, offset, value);
            player.GetPendingHit().strength = state->transient.combat.pending_hit.strength;
        }
        return;
    case 0x3E: case 0x3F:
        if (state)
        {
            state->health = Half(state->health, offset, value);
        }
        return;
    case 0x48:
        body.layout_dirty = (value & 0x80) != 0;
        if (state)
        {
            state->transient.combat.hit_effect = static_cast<uint8_t>(value & 7);
        }
        return;
    case 0x54: case 0x55: player.SetHead(Half(player.GetState().head, offset, value)); return;
    case 0x58: case 0x59:
        if (state)
        {
            state->transient.temp_health = Half(state->transient.temp_health, offset, value);
        }
        return;
    case 0x6F: SetPlayerLook(&PlayerLook::anim_flags, value); return;
    case 0x7E: case 0x7F:
        if (state)
        {
            state->max_health = Half(state->max_health, offset, value);
        }
        return;
    default: return;
    }
}

uint8_t RoomSession::CutsceneWorld::EntityByte(std::size_t index, int offset)
{
    const SpriteBody& body = session->player.GetSprites()[index + 1];
    const RoomEntities::Entity& drawn = session->entities.GetEntities()[index];
    EntityBehaviours::Entity& script = session->behaviours.GetEntity(index);
    const bool parked_x = body.parked != SpriteBody::Parked::NO;
    switch (offset)
    {
    // (The list's end there: the X:Y word $FFFF, as UnlockDoor writes it)
    case 0x00: return body.list_end ? 0xFF : parked_x ? 0x7F : static_cast<uint8_t>(body.cell_x);
    case 0x01: return body.list_end ? 0xFF : body.parked == SpriteBody::Parked::XY ? 0x7F : static_cast<uint8_t>(body.cell_y);
    case 0x02: return static_cast<uint8_t>(body.centre_x - body.cell_x * 16);
    case 0x03: return static_cast<uint8_t>(body.centre_y - body.cell_y * 16);
    case 0x04: return static_cast<uint8_t>(body.facing | body.size);
    case 0x05: return body.height;
    case 0x08: return body.state_flags;
    case 0x09: return body.speed;
    case 0x0A:
        // AnimCtrl: its low bits the body's (1 as it spawns: it animates), AC_FRAME_DIRTY the
        // cutscene's mark
        return static_cast<uint8_t>((body.anim_ctrl & 0x7F) |
                                    (session->cutscene && index < session->cutscene->frame_dirty.size() && session->cutscene->frame_dirty[index] ? 0x80 : 0));
    case 0x0B: return body.graphic;
    case 0x0C: return body.interact;
    case 0x0D: return body.anim_phase;
    case 0x12: case 0x13: return Of(body.box.z, offset);
    case 0x14: case 0x15: return Of(body.centre_x, offset);
    case 0x16: case 0x17: return Of(body.centre_y, offset);
    case 0x18: case 0x19: return Of(body.box.x_start, offset);
    case 0x1A: case 0x1B: return Of(body.box.x_end, offset);
    case 0x1C: case 0x1D: return Of(body.box.y_start, offset);
    case 0x1E: case 0x1F: return Of(body.box.y_end, offset);
    case 0x20: return body.fall_rate;
    case 0x21: return body.jump_rate;
    case 0x22: case 0x23: return Of(body.ground, offset);
    case 0x24: case 0x25: return Of(static_cast<uint16_t>(drawn.pose.animation * 4), offset);
    case 0x26: case 0x27: return Of(static_cast<uint16_t>(drawn.pose.frame * 4), offset);
    case 0x2A: return script.state.param;
    case 0x2B: return script.state.cmd;
    case 0x2C: case 0x2D: return Of(body.action, offset);
    case 0x2E: case 0x2F: return Of(body.prev_action, offset);
    case 0x38: return body.combat_flags;
    case 0x39: return body.floor_height;
    case 0x3B: return body.sprite_type;
    case 0x3C: case 0x3D: return Of(body.attack_strength, offset);
    case 0x3E: case 0x3F: return Of(body.health, offset);
    case 0x40: return static_cast<uint8_t>(script.spawn.cell_x);
    case 0x41: return static_cast<uint8_t>(script.spawn.cell_y);
    case 0x48: return static_cast<uint8_t>((body.layout_dirty ? 0x80 : 0) | body.hit_effect);
    case 0x4C: return script.spawn.interact;
    case 0x52: case 0x53: return Of(script.spawn.z, offset);
    case 0x54: case 0x55: return Of(body.box.z_end, offset);
    case 0x66: return script.state.repeat_count;
    case 0x6D: return body.moved_dir_flags;
    case 0x6F: return drawn.animation_flags;
    case 0x7E: case 0x7F: return Of(body.max_health, offset);
    default: return 0;
    }
}

void RoomSession::CutsceneWorld::SetEntityByte(std::size_t index, int offset, uint8_t value)
{
    SpriteBody& body = session->player.GetSprites()[index + 1];
    EntityBehaviours::Entity& script = session->behaviours.GetEntity(index);
    switch (offset)
    {
    case 0x00:
        // X: $7F parks it (as the game's UpdateEntities, gravity and the frame updates skip it); any
        // other with bit 7 set ends the game's sprite list there, as UnlockDoor's $FFFF does
        // (RoomSession::EndSpriteList: the walks that test for the end stop before it, the body and
        // its cell kept; its X and Y read $FF): Cutscene234's (CSA_00EA, dialogueactions.asm:3294-
        // 3296, move.w #$FFFF,(Sprite2_X)), Room 488's rafts, Duke Chair and soldiers out of the
        // room with slot 1. $7F or less over an end reopens the list
        if (value & 0x80)
        {
            Log(session->RoomName() + "'s entity " + std::to_string(index) + ": a cutscene writes X " + Hex(value, 2) +
                ", which ends the sprite list there");
            session->EndSpriteList(index);
            return;
        }
        body.list_end = false;
        if (value == 0x7F)
        {
            body.parked = body.parked == SpriteBody::Parked::XY ? SpriteBody::Parked::XY : SpriteBody::Parked::X;
            return;
        }
        // (SubX is its own byte in the game: the centre moves with the cell, the sub kept)
        body.centre_x = static_cast<uint16_t>(value * 16 + (body.centre_x - body.cell_x * 16));
        body.cell_x = value;
        body.parked = SpriteBody::Parked::NO;
        return;
    case 0x01:
        if (body.list_end)
        {
            // Y of the list's end (CSA_00EA's word's low byte): the end reads $FF/$FF and the body
            // keeps its cell and centre, as after UnlockDoor's write (the game's CentreY isn't
            // written); a Y other than $FF isn't kept (logged)
            if (value != 0xFF)
            {
                Log(session->RoomName() + "'s entity " + std::to_string(index) + ": a cutscene writes Y " + Hex(value, 2) +
                    " at the end of the sprite list, which reads $FF (not kept)");
            }
            return;
        }
        if (value == 0x7F && body.parked != SpriteBody::Parked::NO)
        {
            body.parked = SpriteBody::Parked::XY;
            return;
        }
        body.centre_y = static_cast<uint16_t>(value * 16 + (body.centre_y - body.cell_y * 16));
        body.cell_y = value;
        if (body.parked == SpriteBody::Parked::XY)
        {
            body.parked = SpriteBody::Parked::X;
        }
        return;
    case 0x02: body.centre_x = static_cast<uint16_t>(body.cell_x * 16 + value); return;
    case 0x03: body.centre_y = static_cast<uint16_t>(body.cell_y * 16 + value); return;
    case 0x04:
        body.facing = static_cast<uint8_t>(value & SpriteBody::FACING_MASK);
        body.size = static_cast<uint8_t>(value & 0x3E);
        return;
    case 0x05: body.height = value; return;
    case 0x08: body.state_flags = value; return;
    case 0x09: body.speed = value; return;
    case 0x0A:
        // Its low bits the body's (0 holds its pose as written: UpdateSpriteFrame's _clrForce),
        // AC_FRAME_DIRTY the cutscene's mark (posed afresh at the next redraw)
        body.anim_ctrl = static_cast<uint8_t>(value & 0x7F);
        if (session->cutscene)
        {
            std::vector<bool>& dirty = session->cutscene->frame_dirty;
            dirty.resize(std::max(dirty.size(), index + 1));
            dirty[index] = (value & 0x80) != 0;
        }
        return;
    case 0x0C: body.interact = value; return;
    case 0x0D: body.anim_phase = value; return;
    case 0x12: case 0x13: body.box.z = Half(body.box.z, offset, value); return;
    case 0x14: case 0x15: body.centre_x = Half(body.centre_x, offset, value); return;
    case 0x16: case 0x17: body.centre_y = Half(body.centre_y, offset, value); return;
    case 0x18: case 0x19: body.box.x_start = Half(body.box.x_start, offset, value); return;
    case 0x1A: case 0x1B: body.box.x_end = Half(body.box.x_end, offset, value); return;
    case 0x1C: case 0x1D: body.box.y_start = Half(body.box.y_start, offset, value); return;
    case 0x1E: case 0x1F: body.box.y_end = Half(body.box.y_end, offset, value); return;
    case 0x20: body.fall_rate = value; return;
    case 0x21: body.jump_rate = value; return;
    case 0x22: case 0x23: body.ground = Half(body.ground, offset, value); return;
    case 0x24: case 0x25: case 0x26: case 0x27:
    {
        SpritePose pose = session->entities.GetEntities()[index].pose;
        if (offset < 0x26)
        {
            pose.animation = Half(static_cast<uint16_t>(pose.animation * 4), offset, value) / 4u;
        }
        else
        {
            pose.frame = Half(static_cast<uint16_t>(pose.frame * 4), offset, value) / 4u;
        }
        session->entities.SetPose(index, pose);
        return;
    }
    case 0x2A: script.state.param = value; body.behaviour_param = script.state.Word(); return;
    case 0x2B: script.state.cmd = value; body.behaviour_param = script.state.Word(); return;
    case 0x2C: case 0x2D: body.action = Half(body.action, offset, value); return;
    case 0x2E: case 0x2F: body.prev_action = Half(body.prev_action, offset, value); return;
    case 0x38: body.combat_flags = value; return;
    case 0x39: body.floor_height = value; return;
    case 0x3C: case 0x3D: body.attack_strength = Half(body.attack_strength, offset, value); return;
    case 0x3E: case 0x3F: body.health = Half(body.health, offset, value); return;
    case 0x40: script.spawn.cell_x = value; return;
    case 0x41: script.spawn.cell_y = value; return;
    case 0x48:
        body.layout_dirty = (value & 0x80) != 0;
        body.hit_effect = static_cast<uint8_t>(value & 7);
        return;
    case 0x4C: script.spawn.interact = value; return;
    case 0x52: case 0x53: script.spawn.z = Half(script.spawn.z, offset, value); return;
    case 0x54: case 0x55: body.box.z_end = Half(body.box.z_end, offset, value); return;
    case 0x66: script.state.repeat_count = value; return;
    case 0x6D: body.moved_dir_flags = value; return;
    case 0x6F: session->entities.SetAnimationFlags(index, value); return;
    case 0x7E: case 0x7F: body.max_health = Half(body.max_health, offset, value); return;
    default: return;
    }
}

uint32_t RoomSession::CutsceneWorld::ReadVar(std::string_view name, int size)
{
    GameState* state = session->state.get();
    Cutscene* c = session->cutscene.get();
    uint32_t value = 0;
    if (name == "g_PlayerStatus")
    {
        value = state ? state->status : 0;
    }
    else if (name == "g_LockPlayerActions")
    {
        value = state ? (state->transient.pickup_locked ? GameState::LOCK_PICKUP : 0u) |
                            (state->transient.attack_locked ? GameState::LOCK_ATTACK : 0u) |
                            (state->transient.menu_locked ? GameState::LOCK_MENU : 0u)
                      : 0;
    }
    else if (name == "g_BGM")
    {
        value = session->bgm.value_or(0);
    }
    else if (name == "g_CurrentRoom")
    {
        value = c ? c->current_room : session->room_index;
    }
    else if (name == "g_OriginalRoom")
    {
        value = state ? state->original_room : 0;
    }
    else if (name == "g_PrintNumericDwordValue")
    {
        // The script textbox's number (the talks' and the cutscene dialogues' one RAM value)
        const dialogue::ScriptText* text = session->ScriptTextbox();
        value = text ? text->GetNumber() : 0;
    }
    else if (name == "g_PlayerHurtTimer")
    {
        value = state ? state->transient.combat.hurt_timer : 0;
    }
    else if (name == "g_PlayerPendingHit")
    {
        value = state ? state->transient.combat.pending_hit.code : 0;
    }
    else if (name == "g_PlayerAnimation")
    {
        value = state ? state->transient.combat.special_animation : 0;
    }
    else if (name == "g_YesNoPromptResult")
    {
        // (The script RAM's: the dialogue scripts' prompts and the cutscenes' share it)
        value = session->actions.Ram().yes_no;
    }
    else if (name == "g_FridayAnimation1")
    {
        value = state ? state->transient.friday.current : 0;
    }
    else if (name == "g_FridayAnimation2")
    {
        value = state ? state->transient.friday.next : 0;
    }
    else if (name == "gVDPSprFriday_Y")
    {
        value = state ? state->transient.friday.y : 0;
    }
    return size >= 4 ? value : value & ((1u << (8 * size)) - 1);
}

void RoomSession::CutsceneWorld::WriteVar(std::string_view name, int size, uint32_t value)
{
    (void)size;
    GameState* state = session->state.get();
    Cutscene* c = session->cutscene.get();
    if (name == "g_PlayerStatus" && state)
    {
        state->status = static_cast<uint8_t>(value);
    }
    else if (name == "g_LockPlayerActions" && state)
    {
        state->transient.pickup_locked = (value & GameState::LOCK_PICKUP) != 0;
        state->transient.attack_locked = (value & GameState::LOCK_ATTACK) != 0;
        state->transient.menu_locked = (value & GameState::LOCK_MENU) != 0;
    }
    else if (name == "g_BGM")
    {
        session->bgm = static_cast<uint8_t>(value);
    }
    else if (name == "g_CurrentRoom" && c)
    {
        c->current_room = static_cast<uint16_t>(value);
    }
    else if (name == "g_OriginalRoom" && state)
    {
        state->original_room = static_cast<uint16_t>(value);
    }
    else if (name == "g_PrintNumericDwordValue")
    {
        // move.l d0,(g_PrintNumericDwordValue): at once (a CSA writes it between dialogues)
        if (dialogue::ScriptText* text = session->ScriptTextbox())
        {
            text->SetNumberNow(value);
        }
    }
    else if (name == "g_PlayerHurtTimer" && state)
    {
        state->transient.combat.hurt_timer = static_cast<uint8_t>(value);
        session->SyncPlayerCombat();
    }
    else if (name == "g_PlayerPendingHit" && state)
    {
        // The state's, and the player's copy (the tick's end stores the copy: StorePendingHit)
        state->transient.combat.pending_hit.code = static_cast<uint8_t>(value);
        PendingHit& hit = session->player.GetPendingHit();
        hit.code = static_cast<uint8_t>(value);
        hit.pending = value != 0;
    }
    else if (name == "g_PlayerAnimation" && state)
    {
        state->transient.combat.special_animation = static_cast<uint8_t>(value);
    }
    else if (name == "g_YesNoPromptResult")
    {
        session->actions.Ram().yes_no = static_cast<uint8_t>(value);
    }
    else if (name == "g_FridayAnimation1" && state)
    {
        state->transient.friday.current = static_cast<uint8_t>(value);
    }
    else if (name == "g_FridayAnimation2" && state)
    {
        state->transient.friday.next = static_cast<uint8_t>(value);
    }
    else if (name == "gVDPSprFriday_Y" && state)
    {
        state->transient.friday.y = static_cast<uint16_t>(value);
    }
}

bool RoomSession::CutsceneWorld::Supports(std::string_view event) const
{
    // What the engine's systems run; the rest (the set pieces of tier C and D: the intro's and the
    // ending's screens, the island map, the lithograph) refuse the cutscene. ((CB13) retype_enemy: the
    // dojo's, CSA_0031 and CSA_0032. (xf stage 3) swap_appearance: Room 28's, CSA_0009, CSA_000A and
    // CSA_000C.)
    static constexpr std::string_view RUN[] = {
        "sound", "restart_bgm", "restore_bgm", "redraw", "refresh", "rotate", "hud", "gold", "health", "take_item", "hide",
        "tile_swap", "open_door", "fade", "darken", "palette", "visual_effect", "textbox", "load_room", "playback",
        "playback_word", "room_transition", "ground_from_heightmap", "handover", "skip_records", "set_behaviour", "random",
        "friday_wait", "sword_effect_tiles", "motion_program", "heightmap", "retype_enemy", "swap_appearance",
        "shop_event", "respawn"};
    return std::find(std::begin(RUN), std::end(RUN), event) != std::end(RUN);
}

std::string RoomSession::CutsceneWorld::Unsupported(std::string_view event, const Value& operand) const
{
    if (event == "load_room")
    {
        if (const Value* display = Key(operand, "display"); display && Is(*display, "start_game"))
        {
            return "StartGame's start of the game";
        }
    }
    else if (event == "hud")
    {
        if (Key(operand, "fill"))
        {
            return "the HUD's tiles written over";
        }
    }
    else if (event == "refresh")
    {
        if (Is(operand, "pose_target"))
        {
            return "the ending's pose";
        }
    }
    else if (event == "motion_program")
    {
        return MotionRefusal(operand);
    }
    else if (event == "swap_appearance")
    {
        return SwapRefusal(operand);
    }
    else if (event == "shop_event")
    {
        // (The game's CSAs' own: CSA_00F0 and CSA_00F1. A pick-up or a put-down needs EB_Item's item)
        if (!Is(operand, "welcome") && !Is(operand, "farewell") && !Is(operand, "steal"))
        {
            return "a shop event other than welcome, farewell or steal";
        }
    }
    return {};
}

bool RoomSession::CutsceneWorld::StepText()
{
    // A frame of the script textbox (no pad: the `textbox:` steps read none): whether it took one
    dialogue::ScriptText* text = session->ScriptTextbox();
    bool took = false;
    while (text && !took && text->Busy())
    {
        took = text->Step({});
    }
    return took;
}

bool RoomSession::CutsceneWorld::Waiting()
{
    Cutscene* c = session->cutscene.get();
    // A `textbox:` step's next frame, until the box is idle
    if (c && c->text_wait)
    {
        if (StepText())
        {
            return true;
        }
        c->text_wait = false;
        return false;
    }
    // A `shop_event:` step's next frame: the shop's text, with the frame's pad, until its box is closed
    if (c && c->shop_wait)
    {
        c->shop_wait = session->StepAction();
        return c->shop_wait;
    }
    // (CB12A) A motion_program's next frame: its step, until the program's end
    if (c && c->motion)
    {
        if (c->motion->at < c->motion->program.size())
        {
            MotionStep();
            return true;
        }
        c->motion.reset();
        return false;
    }
    if (!c || !c->restore_wait)
    {
        return false;
    }
    // WaitUntilZ80Ready: a VBlank, then the driver's flag; again until it's set. Then g_BGM sent.
    if (session->music_clock && !session->music_clock->ChannelDone(0))
    {
        return true;
    }
    c->restore_wait = false;
    if (session->bgm)
    {
        Sound(*session->bgm);
    }
    return false;
}

cutscene::EventResult RoomSession::CutsceneWorld::Event(std::string_view event, const Value& operand)
{
    Cutscene& c = *session->cutscene;
    GameState* state = session->state.get();
    if (event == "sound")
    {
        // trap #0: an effect or a track, as the game sends it
        Sound(static_cast<uint8_t>(Number(&operand)));
        return {};
    }
    if (event == "restart_bgm")
    {
        if (session->bgm)
        {
            Sound(*session->bgm);
        }
        return {};
    }
    if (event == "restore_bgm")
    {
        c.restore_wait = true;
        return {1, 0, true};
    }
    if (event == "redraw")
    {
        if (Is(operand, "dma"))
        {
            return {};
        }
        // LoadSprites: the entities posed where their bodies are (a pose a write marked to refresh
        // posed for its facing), the sprites listed again
        Redraw();
        return {};
    }
    if (event == "swap_appearance")
    {
        return SwapAppearance(operand);
    }
    if (event == "shop_event")
    {
        return ShopEvent(operand);
    }
    if (event == "respawn")
    {
        return Respawn(operand);
    }
    if (event == "refresh")
    {
        if (Is(operand, "idle_pose"))
        {
            session->player.SetIdlePose();
        }
        else if (const Value* who = Key(operand, "idle_frame"))
        {
            // ForceIdleFrame: frame 0 of its pose for its facing
            const std::size_t index = Is(*who, "self") ? c.entity : static_cast<std::size_t>(Number(who));
            if (Valid(index))
            {
                session->entities.Sync(index, session->player.GetSprites()[index + 1], session->room->map, false);
                session->entities.SetRotationPose(index);
            }
        }
        return {};
    }
    if (event == "rotate")
    {
        // SetSpriteRotationAnimFlags: the pose for d1's facing (the facing byte left as it is, but
        // for NE's andi #$3F)
        const Value* target = Key(operand, "target");
        const Value* facing = Key(operand, "facing");
        const bool player = target && Is(*target, "player");
        if (facing && Is(*facing, "NE"))
        {
            if (player)
            {
                session->player.SetFacing(Facing::NORTH_EAST);
            }
            else if (Valid(c.entity))
            {
                session->player.GetSprites()[c.entity + 1].facing = SpriteBody::FACING_NE;
            }
        }
        std::optional<Facing> pose_facing;
        if (facing && facing->IsInt())
        {
            pose_facing = static_cast<Facing>((facing->number >> 6) & 3);
        }
        if (player)
        {
            Player& who = session->player;
            const Facing way = pose_facing.value_or(who.GetPosition().facing);
            const auto& rules = session->entities.GetData().rules;
            if (!rules)
            {
                who.SetIdlePose(way);
                return {};
            }
            // By their graphic and AnimFlags, as any sprite's
            SpriteBody& body = who.GetSprites()[0];
            const auto [pose, ambush] = RoomEntities::RotationPose(*rules, who.GetLook().graphic, who.GetLook().anim_flags, way,
                                                                   (body.interact & SpriteBody::IF_NO_ROTATE) != 0, who.GetPose());
            who.SetPose(pose);
            if (ambush)
            {
                // _initAmbush: move.b #$10,AIState; move.b #$40,CombatFlags
                body.ai_state = SpriteBody::AI_STATE_AMBUSH;
                body.combat_flags = SpriteBody::CF_ALT_ANIM_BANK;
            }
        }
        else if (Valid(c.entity))
        {
            session->entities.Sync(c.entity, session->player.GetSprites()[c.entity + 1], session->room->map, false);
            session->entities.SetRotationPose(c.entity, pose_facing);
        }
        return {};
    }
    if (event == "hud")
    {
        // The engine draws the HUD from the state each frame
        return {};
    }
    if (event == "gold")
    {
        if (state)
        {
            if (const Value* add = Key(operand, "add"))
            {
                GameRules::AddGold(*state, static_cast<uint16_t>(Number(add)));
            }
            else
            {
                GameRules::RemoveGold(*state, static_cast<uint16_t>(Number(Key(operand, "remove"))));
            }
        }
        return {};
    }
    if (event == "health")
    {
        if (state)
        {
            if (const Value* add = Key(operand, "add"))
            {
                GameRules::AddHealth(*state, static_cast<uint16_t>(Number(add)));
            }
            else
            {
                GameRules::RemoveHealth(*state, static_cast<uint16_t>(Number(Key(operand, "remove"))));
            }
        }
        return {};
    }
    if (event == "take_item")
    {
        if (state)
        {
            state->inventory.Consume(static_cast<uint16_t>(Number(&operand)));
        }
        return {};
    }
    if (event == "hide")
    {
        for (const Value& who : operand.items)
        {
            const std::size_t index = Is(who, "self") ? c.entity : static_cast<std::size_t>(Number(&who));
            if (Valid(index))
            {
                HideSprite(session->player.GetSprites()[index + 1]);
            }
        }
        return {};
    }
    if (event == "tile_swap")
    {
        // DoTileSwap's d0, (n + 1) * 8: the swap whose trigger is n (LoadTileSwap)
        const auto trigger = static_cast<uint8_t>(Number(&operand) & 0x1F);
        if (!session->GetItemWorld().TileSwap(trigger))
        {
            Log(session->RoomName() + ": " + Label(c.id) + " applies tile swap " + std::to_string(trigger) +
                ", which the room hasn't (the game hangs there): nothing done");
        }
        return {};
    }
    if (event == "heightmap")
    {
        // (CB12B) CSA_014E's or.w run: each column's cells, from its first (g_HeightMap's cell [x, y]:
        // map space, as a sprite's HeightmapOffset, Y * $94 + X * 2) down rows rows (+$94 each), ORed
        // with the word (Nole's room: $4000, nothing can stand there). A cell past the room's
        // heightmap is the buffer's $4000 fill: ORing $4000 there changes nothing the engine reads
        const Value* columns = Key(operand, "columns");
        const auto value = static_cast<uint16_t>(Number(Key(operand, "or")));
        const auto rows = static_cast<int>(Number(Key(operand, "rows")));
        if (columns && session->room)
        {
            RoomMap& map = session->room->map;
            for (const Value& column : columns->items)
            {
                if (column.items.size() != 2)
                {
                    continue;
                }
                const int x = static_cast<int>(column.items[0].number) - RoomMap::HEIGHTMAP_OFFSET;
                for (int row = 0; row < rows; ++row)
                {
                    const int y = static_cast<int>(column.items[1].number) + row - RoomMap::HEIGHTMAP_OFFSET;
                    if (x >= 0 && y >= 0 && x < map.heightmap_width && y < map.heightmap_height)
                    {
                        map.heightmap[static_cast<std::size_t>(y) * map.heightmap_width + x] |= value;
                    }
                }
            }
            session->events.map_changed = true;
            session->player.SetMap(map);
        }
        return {};
    }
    if (event == "open_door")
    {
        // CheckForDoorNW at the cell: the door's blocks cleared
        const Value* cell = Key(operand, "cell");
        if (cell && cell->items.size() == 2 && session->room)
        {
            const int x = static_cast<int>(cell->items[0].number);
            const int y = static_cast<int>(cell->items[1].number);
            if (const auto blocks = FindDoorBlocks(session->room->map, session->room->doors, x, y, false))
            {
                RoomMap& map = session->room->map;
                for (const auto& [bx, by] : *blocks)
                {
                    map.foreground[static_cast<std::size_t>(by) * map.width + bx] = 0;
                }
                session->events.doors_opened = true;
            }
        }
        return {};
    }
    if (event == "fade")
    {
        const Value* out = Key(operand, "out");
        const Value* in = Key(operand, "in");
        // Each fade from the room's own colours (DarkenPalette from g_Pal0Base)
        session->events.palette_changed = session->palettes.Restore() || session->events.palette_changed;
        if (out && Is(*out, "white"))
        {
            // FadeToWhite: 7 steps brighter, Sleep(4) after each
            Shade(0, -1, 7, 5, true);
            return {35};
        }
        if (out && Is(*out, "black"))
        {
            // FadeToBlack: InitFadeToBlackParams, 7 steps darker, Sleep(1) after each
            c.darken_count = 7;
            Shade(0, 1, 7, 2, true);
            return {14};
        }
        if (out)
        {
            // FadeOutToDarkness: 7 steps darker, Sleep(2) after each, then the screen blanked
            c.darken_count = 7;
            Shade(0, 1, 7, 3);
            c.blank_at = c.frame + 20;
            return {21};
        }
        if (in && Is(*in, "white"))
        {
            // FadeFromWhite: from 6 steps brighter to the room's own, Sleep(4) after each
            Shade(-7, 1, 7, 5, true);
            return {35};
        }
        // FadeInFromDarkness: the screen shown again, then from 6 steps darker to the room's own
        session->blanked = false;
        session->blank_after_frame = false;
        c.blank_at = -1;
        Shade(7, -1, 7, 3);
        return {21};
    }
    if (event == "darken")
    {
        if (Is(operand, "prepare"))
        {
            // InitFadeToBlackParams: the next step darkens by one
            c.darken_count = 0;
            return {};
        }
        // _fadeSteps: d6 + 1 steps, each a step darker than the last, Sleep(20) after each
        const int steps = static_cast<int>(Number(Key(operand, "steps"), 1));
        Shade(c.darken_count, 1, steps, 21);
        c.darken_count = std::min(c.darken_count + steps, CUTSCENE_BLACK + 1);
        return {steps * 21};
    }
    if (event == "palette")
    {
        // CopyBasePaletteToActivePalette (after the player's or the equipment's colours, which the
        // engine draws from the archive): the room's own colours. (CB11) A sword_effect_tiles' line 2
        // colours go: CRAM's alone at the palette's DMA, g_Pal2Base's at UpdateEquipPal's
        Shade(0, 0, 0, 1);
        session->events.palette_changed = session->palettes.Restore() || session->events.palette_changed;
        if (session->sword_colours && (session->sword_colours_cram || Is(operand, "equipment")))
        {
            session->sword_colours.reset();
            session->events.player_palette_changed = true;
        }
        return {};
    }
    if (event == "sword_effect_tiles")
    {
        // (CB11) CSA_00E3, CSA_0153 (dialogueactions.asm:3216-3240, 4744-4767): LoadMagicSwordEffect
        // with d0 = 1 (the template's) into VRAM $F180 (and $9880: second_copy), colours 13-14 of
        // palette's line (base and active), and of line 2's CRAM alone (palette2_colours)
        using Tiles = GameState::Transient::Combat::EffectTiles;
        constexpr uint8_t TEMPLATE_ITEM = 1; // move.b #$01,d0
        const combat::SpawnRules* rules = session->spawn_rules.get();
        const Tiles tiles = rules && TEMPLATE_ITEM == rules->magic_item     ? Tiles::MAGIC
                          : rules && TEMPLATE_ITEM == rules->thunder_item ? Tiles::THUNDER : Tiles::ICE;
        if (state)
        {
            state->transient.combat.effect_tiles.f180 = tiles;
            if (const Value* second = Key(operand, "second_copy"); second && Number(second) != 0)
            {
                state->transient.combat.effect_tiles.x9880 = tiles;
            }
        }
        const auto pair = [](const Value* list) -> std::optional<std::array<uint16_t, 2>> {
            if (!list || list->items.size() != 2)
            {
                return std::nullopt;
            }
            return std::array<uint16_t, 2>{static_cast<uint16_t>(list->items[0].number), static_cast<uint16_t>(list->items[1].number)};
        };
        const auto colours = pair(Key(operand, "colours"));
        const int64_t line = Number(Key(operand, "palette"));
        if (colours && line == 1)
        {
            session->entities.SetLine1Colours(colours);
            session->events.sprites_changed = true;
        }
        else if (colours && line == 2)
        {
            session->sword_colours = colours;
            session->sword_colours_cram = false;
            session->events.player_palette_changed = true;
        }
        if (const auto cram = pair(Key(operand, "palette2_colours")))
        {
            session->sword_colours = cram;
            session->sword_colours_cram = true;
            session->events.player_palette_changed = true;
        }
        return {};
    }
    if (event == "motion_program")
    {
        // (CB12A) CSA_00B2 (dialogueactions.asm:2495-2530): the pair's boxes moved by hitbox_offset
        // (out of reach: HitBoxXStart, XEnd, YStart, YEnd of both), then each [routine, count] of the
        // program run count + 1 times, a frame each (the routine, ZakFlapWings, LoadSprites,
        // FlushDMACopyQueue's VBlank), to a count with bit 7 set: the first step now, one each frame
        // after (Waiting)
        const Value* pair = Key(operand, "pair");
        const std::size_t entity = pair && Is(*pair, "self") ? c.entity : static_cast<std::size_t>(Number(pair));
        if (!Valid(entity) || !Valid(entity + 1))
        {
            Log(Label(c.id) + "'s motion_program moves entities " + std::to_string(entity) + " and " + std::to_string(entity + 1) +
                ", which the room hasn't: nothing done");
            return {};
        }
        const int offset = static_cast<int>(Number(Key(operand, "hitbox_offset")));
        for (const std::size_t index : {entity, entity + 1})
        {
            for (const int field : {0x18, 0x1A, 0x1C, 0x1E})
            {
                AddWord(index, field, offset);
            }
        }
        Cutscene::Motion motion;
        motion.entity = entity;
        if (const Value* program = Key(operand, "program"))
        {
            for (const Value& step : program->items)
            {
                if (step.items.size() != 2 || (static_cast<uint8_t>(step.items[1].number) & 0x80))
                {
                    break; // bmi: the program's end
                }
                motion.program.emplace_back(static_cast<uint8_t>(step.items[0].number), static_cast<uint8_t>(step.items[1].number));
            }
        }
        if (motion.program.empty())
        {
            return {};
        }
        motion.left = motion.program.front().second + 1;
        c.motion = std::move(motion);
        MotionStep();
        return {0, 0, true};
    }
    if (event == "visual_effect")
    {
        VisualEffect::Id id = VisualEffect::Id::PAD;
        if (!Is(operand, "warp_pad"))
        {
            const int64_t n = Number(&operand);
            if (n < 0 || n >= VisualEffect::ID_COUNT)
            {
                Log(Label(c.id) + " plays visual effect " + std::to_string(n) + ", which the engine hasn't: nothing done");
                return {};
            }
            id = static_cast<VisualEffect::Id>(n);
        }
        session->transition.Start(id);
        Shade(0, 0, 0, 1);
        session->events.palette_changed = session->palettes.Restore() || session->events.palette_changed;
        return {VisualEffect::Duration(id)};
    }
    if (event == "textbox")
    {
        // On the script textbox, which the cutscene holds: j_ClearTextbox (its frames if the box is
        // up, none if it's down), CSA_0058's SetUpTextbox and CSA_0059's SetUpTextDisplay (textbox.asm:
        // shown and hidden past the up bit), each a frame at a time until the box is idle (none of
        // them reads the pad). The first frame is this step's, the rest World::Waiting's.
        dialogue::ScriptText* text = session->ScriptTextbox();
        if (!text)
        {
            // (A session without the dialogue scripts: its cutscenes with a dialogue are refused)
            Log(Label(c.id) + "'s textbox: " + (operand.IsStr() ? operand.text : std::string("?")) +
                " has no script textbox: no frames");
            return {};
        }
        if (Is(operand, "clear"))
        {
            text->ClearTextbox();
        }
        else if (Is(operand, "open"))
        {
            text->SetUpTextbox();
        }
        else
        {
            text->SetUpTextDisplay();
        }
        if (!StepText())
        {
            return {};
        }
        c.text_wait = true;
        return {1, 0, true};
    }
    if (event == "load_room")
    {
        return LoadRoom(operand);
    }
    if (event == "random")
    {
        // GenerateRandomNumber(d6): d7
        return {0, static_cast<uint32_t>(session->random.Next(static_cast<int>(Number(&operand))))};
    }
    if (event == "friday_wait")
    {
        return {};
    }
    return Script(event, operand);
}

void RoomSession::CutsceneWorld::Redraw()
{
    Cutscene& c = *session->cutscene;
    SpriteList& bodies = session->player.GetSprites();
    const std::size_t count = session->ListLength(); // (ProjectAllSprites stops at the list's end)
    for (std::size_t i = 0; i < count && i + 1 < bodies.size(); ++i)
    {
        const bool dirty = i < c.frame_dirty.size() && c.frame_dirty[i];
        session->entities.Sync(i, bodies[i + 1], session->room->map, dirty);
        if (dirty)
        {
            c.frame_dirty[i] = false;
        }
    }
    session->LoadSprites();
}

std::optional<int> RoomSession::CutsceneWorld::SwapSlot(const Value& item, std::optional<int> self) const
{
    // The templates' d0 and d1 (tools/cutscene_templates.yaml): move.b #n; or the caller's index,
    // (a5 - Player_X) >> 7 - 1, then addi.b #k to it. A byte, which SwapSpriteAppearance ext.w's:
    // -1 is the player's struct (Sprite1_X - $80), lower ones the RAM before it
    int byte = 0;
    const Value* plus = item.IsMap() && item.fields.size() == 1 ? Key(item, "self_plus") : nullptr;
    if (item.IsInt())
    {
        byte = static_cast<int>(item.number & 0xFF);
    }
    else if (Is(item, "self") && self)
    {
        byte = *self & 0xFF;
    }
    else if (plus && plus->IsInt() && self)
    {
        byte = static_cast<int>((*self + plus->number) & 0xFF);
    }
    else
    {
        return std::nullopt;
    }
    return static_cast<int>(static_cast<int8_t>(static_cast<uint8_t>(byte)));
}

std::string RoomSession::CutsceneWorld::SwapRefusal(const Value& operand) const
{
    if (!operand.IsList() || operand.items.size() != 2)
    {
        return "an operand other than two entities";
    }
    for (const Value& item : operand.items)
    {
        const Value* plus = item.IsMap() && item.fields.size() == 1 ? Key(item, "self_plus") : nullptr;
        if (Is(item, "self") || (plus && plus->IsInt()))
        {
            // (The caller's index is known as it runs: one that names the player, or no entity, is
            // its fault then)
            continue;
        }
        if (!item.IsInt())
        {
            return "an operand that isn't an entity's index, self or {self_plus: k}";
        }
        const int slot = *SwapSlot(item, std::nullopt);
        if (slot == -1)
        {
            return "the player as an operand";
        }
        if (slot < 0)
        {
            return "an operand before the player's struct";
        }
        // (With no room, the census's, every index is let through)
        if (session->room && !Valid(static_cast<std::size_t>(slot)))
        {
            return "entity " + std::to_string(slot) + ", which " + session->RoomName() + " hasn't";
        }
    }
    return {};
}

cutscene::EventResult RoomSession::CutsceneWorld::ShopEvent(const Value& operand)
{
    using Kind = PlayerActions::ShopEvent;
    const Kind event = Is(operand, "welcome") ? Kind::ENTER : Is(operand, "steal") ? Kind::STEAL : Kind::LEAVE;
    if (!session->actions.Sequence().Empty())
    {
        // (A cutscene a talk's action runs steps inside that sequence, which the shop's would replace)
        fault = "a shop's event over a running action sequence";
        return {};
    }
    session->events.shop_event = PlayerActions::ShopEventName(event);
    // (No shopkeeper, character or record: said, the game's rts with no text, no frame. An action that
    // is nothing takes none either)
    if (!session->actions.RunShopEvent(session->ActionRoom(), event) || !session->StepAction())
    {
        return {};
    }
    session->cutscene->shop_wait = true;
    return {1, 0, true};
}

cutscene::EventResult RoomSession::CutsceneWorld::Respawn(const Value& operand)
{
    const Cutscene& c = *session->cutscene;
    const std::size_t self = self_as.value_or(c.entity);
    const Value* slot = Key(operand, "slot");
    if (c.talk || c.collapse || !Valid(self) || !slot)
    {
        fault = "a respawn needs its caller, whose place it validates, and an entity";
        return {};
    }
    const auto index = static_cast<std::size_t>(Number(slot));
    if (!Valid(index))
    {
        // (for_each_entity stops at the list's end)
        return {};
    }
    const auto cells = [&map = session->room->map](int x, int y) { return map.GetHeightmapCell(x, y); };
    using Placed = EntityBehaviours::Placed;
    switch (EntityBehaviours::PlaceAtSpawn(session->player.GetSprites(), index, session->behaviours.GetEntity(index).spawn, self, cells,
                                           session->player.GetRules()))
    {
    case Placed::YES: return {0, 1};
    case Placed::NO_SCAN_ENDS: return {0, 2};
    case Placed::NO: break;
    }
    return {0, 0};
}

void RoomSession::SwapAppearance(std::size_t a, std::size_t b)
{
    SpriteList& bodies = player.GetSprites();
    entities.SwapAppearance(a, b, bodies);
    if (cutscene)
    {
        // AnimCtrl's AC_FRAME_DIRTY goes with the word: the cutscene's own marks
        std::vector<bool>& dirty = cutscene->frame_dirty;
        dirty.resize(std::max(dirty.size(), std::max(a, b) + 1));
        const bool mark = dirty[a];
        dirty[a] = dirty[b];
        dirty[b] = mark;
    }
    // And what the frame's draw has still to take of the same words as the scripts and the AI wrote
    // them: AnimCtrl's mark, the pose (AnimationIndex, AnimationFrame, TS_HFLIP), TileSource
    EntityBehaviours::Entity& x = behaviours.GetEntity(a);
    EntityBehaviours::Entity& y = behaviours.GetEntity(b);
    std::swap(x.ai_frame_dirty, y.ai_frame_dirty);
    std::swap(x.state.refresh_pose, y.state.refresh_pose);
    std::swap(x.state.rotation_pose, y.state.rotation_pose);
    std::swap(x.ai_pose, y.ai_pose);
    std::swap(x.ai_tile_source, y.ai_tile_source);
    // SpriteType: the Dialogue word's low byte, which the scripts' type (the AI dispatch, MakeHostile's
    // stats, Lua's type) is read from in the game (Dialogue & $3FF)
    for (const std::size_t k : {a, b})
    {
        const uint16_t type = behaviours.GetEntities()[k].type;
        behaviours.SetEntityType(k, static_cast<uint16_t>((type & 0x300) | bodies[k + 1].sprite_type));
    }
    // The view's sheets and palettes again (their sprites moved)
    events.sprites_changed = true;
}

cutscene::EventResult RoomSession::CutsceneWorld::SwapAppearance(const Value& operand)
{
    Cutscene& c = *session->cutscene;
    // self: the caller's index (a5's)
    const auto self = static_cast<int>(self_as.value_or(c.entity));
    std::array<std::size_t, 2> slots{};
    for (std::size_t k = 0; k < slots.size(); ++k)
    {
        const std::optional<int> slot = operand.IsList() && operand.items.size() == 2 ? SwapSlot(operand.items[k], self) : std::nullopt;
        if (!slot || *slot < 0 || !Valid(static_cast<std::size_t>(*slot)))
        {
            fault = "swap_appearance names " + (!slot ? std::string("what it can't resolve")
                                                      : *slot == -1 ? std::string("the player")
                                                                    : "entity " + std::to_string(*slot) + ", which " + session->RoomName() + " hasn't");
            return {};
        }
        slots[k] = static_cast<std::size_t>(*slot);
    }
    session->SwapAppearance(slots[0], slots[1]);
    return {};
}

std::string RoomSession::CutsceneWorld::MotionRefusal(const Value& operand) const
{
    // CSA_00B2's table has routines 0-10 (bra.s each): a higher one jumps past it
    constexpr int64_t ROUTINES = 11;
    const Value* pair = Key(operand, "pair");
    if (!pair || (!Is(*pair, "self") && !pair->IsInt()))
    {
        return "a motion_program whose pair isn't self or an entity's index";
    }
    // Each frame's ZakFlapWings is the set's helper (FlapWings)
    const Landstalker::Cutscenes::Helper* flap = session->cutscene_set ? session->cutscene_set->FindHelper(FLAP_WINGS) : nullptr;
    if (!flap || flap->raw)
    {
        return std::string("a motion_program, whose ZakFlapWings is the helper ") + FLAP_WINGS +
               (flap ? ", which is raw (its code not read)" : ", which cutscenes/helpers.yaml hasn't");
    }
    if (const Value* program = Key(operand, "program"))
    {
        for (const Value& step : program->items)
        {
            if (step.items.size() != 2 || (static_cast<uint8_t>(step.items[1].number) & 0x80))
            {
                break;
            }
            if (step.items[0].number < 0 || step.items[0].number >= ROUTINES)
            {
                return "a motion_program's routine " + std::to_string(step.items[0].number) + ", past CSA_00B2's table (0-10)";
            }
        }
    }
    return {};
}

void RoomSession::CutsceneWorld::AddWord(std::size_t index, int offset, int delta)
{
    const uint16_t word = static_cast<uint16_t>(EntityByte(index, offset) << 8 | EntityByte(index, offset + 1));
    const auto value = static_cast<uint16_t>(word + delta);
    SetEntityByte(index, offset, static_cast<uint8_t>(value >> 8));
    SetEntityByte(index, offset + 1, static_cast<uint8_t>(value));
}

void RoomSession::CutsceneWorld::MotionRoutine(std::size_t entity, uint8_t routine)
{
    // CSA_00B2's routines (dialogueactions.asm:2542-2642) on a5 = the first of the pair, the second
    // at a5 + SPRITE_SIZE: Z $12, CentreX $14, CentreY $16, HitBoxZEnd $54
    constexpr int Z = 0x12, CENTRE_X = 0x14, CENTRE_Y = 0x16, Z_END = 0x54;
    const std::size_t other = entity + 1;
    const auto fly_up = [&] { AddWord(entity, Z, 1); AddWord(entity, Z_END, 1); };
    const auto move_up = [&] { AddWord(other, Z, 1); AddWord(other, Z_END, 1); fly_up(); };
    const auto both = [&](int field, int delta) { AddWord(entity, field, delta); AddWord(other, field, delta); };
    const auto fly_up_se = [&] {
        move_up();
        move_up();
        both(CENTRE_X, 1);
        both(CENTRE_X, 1);
        both(CENTRE_X, 1);
        FlapWings(entity);
    };
    const auto spd2 = [&] {
        fly_up_se();
        move_up();
        both(CENTRE_X, 1);
        both(CENTRE_X, 1);
        FlapWings(entity);
        FlapWings(entity);
        FlapWings(entity);
    };
    switch (routine)
    {
    case 0: fly_up(); return;                                  // ZakOnlyFlyUp
    case 1: AddWord(entity, CENTRE_X, -1); return;             // ZakOnlyMoveNW
    case 2: move_up(); return;                                 // MoveUp
    case 3: both(CENTRE_Y, 1); return;                         // MoveSW
    case 4: both(CENTRE_Y, -1); return;                        // MoveNE
    case 5: both(CENTRE_X, 1); return;                         // MoveSE
    case 6: both(CENTRE_X, -1); return;                        // MoveNW
    case 7: fly_up_se(); return;                               // FlyUpSE
    case 8: both(CENTRE_Y, 1); both(CENTRE_X, 1); FlapWings(entity); return; // FlyS
    case 9: spd2(); return;                                    // FlyUpSE_Spd2
    case 10:                                                   // FlyUpSE_Spd3
        spd2();
        move_up();
        both(CENTRE_X, 1);
        both(CENTRE_X, 1);
        FlapWings(entity);
        FlapWings(entity);
        FlapWings(entity);
        return;
    default: return; // MotionRefusal refused it
    }
}

void RoomSession::CutsceneWorld::FlapWings(std::size_t entity)
{
    // ZakFlapWings (dialogueactions.asm:2650-2668), bsr'd by CSA_00B2 and its routines on a5: the set's
    // helper (stock: AnimationIndex $14, then _flapCommon's AnimPhase up one and each fourth
    // AnimationFrame1 4 more within $0C, RF_LAYOUT_DIRTY and SND_Slash1), on the pair's first
    if (!session->cutscene_runner)
    {
        return;
    }
    const std::optional<std::size_t> was = self_as;
    self_as = entity;
    session->cutscene_runner->RunNow(FLAP_WINGS);
    self_as = was;
}

void RoomSession::CutsceneWorld::MotionStep()
{
    // One frame of CSA_00B2's loop: the routine, ZakFlapWings, LoadSprites; then the count down (dbf),
    // and past it the program's next pair
    Cutscene& c = *session->cutscene;
    Cutscene::Motion& m = *c.motion;
    MotionRoutine(m.entity, m.program[m.at].first);
    FlapWings(m.entity);
    Redraw();
    if (--m.left == 0 && ++m.at < m.program.size())
    {
        m.left = m.program[m.at].second + 1;
    }
}

cutscene::EventResult RoomSession::CutsceneWorld::Script(std::string_view event, const Value& operand)
{
    Cutscene& c = *session->cutscene;
    ControllerPlayback& playback = session->player.GetPlayback();
    const ControllerPlayback::Owner csa{ControllerPlayback::Owner::Kind::CSA};
    if (event == "playback")
    {
        // PlaybackInput (d0): the sequence started, the cutscene its owner
        playback.Start(static_cast<std::size_t>(Number(Key(operand, "start")) & 0xFF), csa);
        return {};
    }
    if (event == "playback_word")
    {
        const auto word = static_cast<uint16_t>(Number(&operand));
        if (word == 0)
        {
            playback.Stop(csa);
        }
        else if (word == 0x00FE)
        {
            playback.Lock(csa);
        }
        else
        {
            playback.SetWord(word, csa);
        }
        return {};
    }
    if (event == "room_transition")
    {
        // CheckForRoomTransition of g_CurrentRoom, by the flags now
        GameState* state = session->state.get();
        c.current_room = StoryRoom(session->transitions, c.current_room, [state](uint16_t flag) { return state && state->flags.IsSet(flag); });
        return {};
    }
    if (event == "ground_from_heightmap")
    {
        session->player.RefreshGround();
        return {};
    }
    if (event == "retype_enemy")
    {
        RetypeEnemy(operand);
        return {};
    }
    if (event == "handover" || event == "skip_records" || event == "set_behaviour")
    {
        // The target's BehaviourLUTPtr (from the caller's at the record + at, its own + bytes, or its
        // behaviour's start: LoadSpriteBehaviour) and its record's two bytes; a script that had
        // stopped runs its new record (the engine's stop is the engine's alone)
        const BehaviourProgram& program = session->behaviours.GetData().behaviours->program;
        const char* slot_key = event == "handover" ? "to" : "slot";
        const Value* slot = Key(operand, slot_key);
        const std::size_t index = slot && Is(*slot, "self") ? c.entity : static_cast<std::size_t>(Number(slot));
        if (!Valid(index))
        {
            return {};
        }
        EntityBehaviours::Entity& target = session->behaviours.GetEntity(index);
        uint32_t ptr = 0;
        if (event == "handover")
        {
            EntityBehaviours::Entity& caller = session->behaviours.GetEntity(c.entity);
            ptr = caller.state.ptr + static_cast<uint32_t>(Number(Key(operand, "at")));
            if (const Value* skip = Key(operand, "caller_skip"))
            {
                caller.state.ptr += static_cast<uint32_t>(Number(skip));
            }
        }
        else if (event == "skip_records")
        {
            ptr = target.state.ptr + static_cast<uint32_t>(Number(Key(operand, "bytes")));
        }
        else
        {
            const auto behaviour = static_cast<std::size_t>(Number(Key(operand, "behaviour")));
            if (behaviour >= program.GetScriptCount())
            {
                Log(Label(c.id) + " gives entity " + std::to_string(index) + " behaviour " + std::to_string(behaviour) +
                    ", which the program hasn't: nothing done");
                return {};
            }
            ptr = program.GetScriptStart(behaviour);
        }
        target.state.ptr = ptr;
        target.state.cmd = program.GetByte(ptr);
        target.state.param = program.GetByte(ptr + 1);
        target.state.stopped = BehaviourState::Stop::NONE;
        session->player.GetSprites()[index + 1].behaviour_param = target.state.Word();
        return {};
    }
    Log(Label(c.id) + ": the engine has no " + std::string(event) + " (nothing done)");
    return {};
}

void RoomSession::CutsceneWorld::SetEntityBit(std::size_t index, const char* key, bool on)
{
    const cutscene::FieldSpec* spec = cutscene::FindField(key);
    const std::optional<int> offset = spec && spec->bit >= 0 ? FieldOffset(spec->field) : std::nullopt;
    if (!offset)
    {
        Log(std::string("retype_enemy: the disassembly has no field ") + key + " (nothing done)");
        return;
    }
    const auto bit = static_cast<uint8_t>(1u << spec->bit);
    const uint8_t was = EntityByte(index, *offset);
    SetEntityByte(index, *offset, static_cast<uint8_t>(on ? was | bit : was & ~bit));
}

void RoomSession::CutsceneWorld::RetypeEnemy(const Value& operand)
{
    // CSA_0031 (dialogueactions.asm, the dojo's duel): Sprite1's Speed, IF_HOSTILE set in
    // InteractFlags and InitInteractFlags, IF_TALKABLE cleared, SpriteType the FahlEnemyList entry the
    // wins byte picks, its graphic (LookupSpriteGfxIndex), its enemy stats (GetEnemyStats), then
    // _fahlApplySprite: GetSpriteDims on the d0 GetEnemyStats leaves (twice its drop chance's index,
    // or SpriteType without stats: the dims of that graphic, ORed into RotationAndSize, Height set; no
    // CalcSpriteHitbox), LookupSpriteAnimFlags, SetSpriteRotationAnimFlags, GetSpritePalette, the
    // sound, CopyBasePaletteToActivePalette, RF_LAYOUT_DIRTY, LoadSprites; then RunEnemyAI_B for a5
    // (the caller). CSA_0032's head: BehavParam cleared, IF_HOSTILE cleared in both, SpriteType the
    // type, its graphic, _fahlApplySprite on the graphic.
    Cutscene& c = *session->cutscene;
    const Value* slot = Key(operand, "slot");
    const std::size_t index = slot && Is(*slot, "self") ? c.entity : static_cast<std::size_t>(Number(slot));
    const RoomEntities::Data& data = session->entities.GetData();
    if (!Valid(index) || !data.types || !data.rules || !session->room)
    {
        Log(Label(c.id) + " retypes entity " + std::to_string(index) + ", which the room hasn't (nothing done)");
        return;
    }
    SpriteBody& body = session->player.GetSprites()[index + 1];
    const Value* wins = Key(operand, "by_wins");
    uint8_t type = 0;
    if (wins)
    {
        body.speed = static_cast<uint8_t>(Number(Key(operand, "speed")));
        SetEntityBit(index, "hostile", true);
        SetEntityBit(index, "init_hostile", true);
        SetEntityBit(index, "talkable", false);
        const uint8_t n = ReadFlagByte(static_cast<int>(Number(wins) / 8));
        const Value* list = Key(operand, "enemies");
        if (!list || n >= list->items.size())
        {
            // The game reads on past FahlEnemyList (into CSA_0032's code) for a type: unreachable in
            // the game (the count is reset at 50, the list's length)
            Log(Label(c.id) + ": the wins byte (" + std::to_string(n) + ") is past the enemies list (" +
                std::to_string(list ? list->items.size() : 0) + "), which the game reads on past: entity " + std::to_string(index) +
                " isn't retyped");
            return;
        }
        type = static_cast<uint8_t>(list->items[n].number);
    }
    else
    {
        EntityBehaviours::Entity& script = session->behaviours.GetEntity(index);
        script.state.param = 0;
        script.state.cmd = 0;
        body.behaviour_param = script.state.Word();
        SetEntityBit(index, "hostile", false);
        SetEntityBit(index, "init_hostile", false);
        type = static_cast<uint8_t>(Number(Key(operand, "to")));
    }
    // SpriteType: the Dialogue word's low byte (the entity's type, its high bits kept)
    body.sprite_type = type;
    EntityBehaviours::Entity& script = session->behaviours.GetEntity(index);
    session->behaviours.SetEntityType(index, static_cast<uint16_t>((script.type & 0x300) | type));
    script.ai_stopped = false;
    // LookupSpriteGfxIndex: the type's graphic (the game's scan has no end: a type with none runs on)
    const auto found = data.types->find(type);
    if (found == data.types->end())
    {
        Log(Label(c.id) + " retypes entity " + std::to_string(index) + " to type " + std::to_string(type) +
            ", which entities/entities.yaml hasn't (the game's LookupSpriteGfxIndex runs on): it is drawn as it was");
        return;
    }
    body.graphic = found->second.sprite;
    uint8_t d0 = body.graphic;
    if (wins)
    {
        // GetEnemyStats (its d0 out: twice the stats' drop chance index, or SpriteType without stats)
        ApplyEnemyStats(body, found->second, *data.rules);
        d0 = found->second.enemy_stats ? static_cast<uint8_t>(found->second.enemy_stats->item_drop_probability * 2) : type;
    }
    // GetSpriteDims on d0: that graphic's size ORed in, its Height
    const std::shared_ptr<const SpriteSheet> dims = data.sheets ? data.sheets(d0) : nullptr;
    if (dims)
    {
        body.size = static_cast<uint8_t>(body.size | dims->size);
        body.height = static_cast<uint8_t>(dims->height);
    }
    else
    {
        Log(Label(c.id) + ": GetSpriteDims on " + std::to_string(d0) + ", a sprite that can't be read: entity " + std::to_string(index) +
            "'s size and height stay");
    }
    // SetSpriteRotationAnimFlags' ambush (_initAmbush: AIState and CombatFlags written)
    const auto special = data.rules->spawn_poses.find(body.graphic);
    if (special != data.rules->spawn_poses.end() && !special->second.flip_with_facing)
    {
        body.ai_state = SpriteBody::AI_STATE_AMBUSH;
        body.combat_flags = SpriteBody::CF_ALT_ANIM_BANK;
    }
    session->entities.Retyped(index, type, body, *session->room);
    // Its new SpriteGraphic (LoadSprites reads it: Redraw, below) and maybe a palette of its own
    // (InitSpritePalettes): the view's sheets and palettes again
    session->events.sprites_changed = true;
    // _fahlApplySprite's sound: CSA_0031's (CSA_0032 calls the same code)
    const Value* sound = Key(operand, "sound");
    if (!sound && session->cutscene_set)
    {
        for (const auto& other : session->cutscene_set->cutscenes)
        {
            if (!sound && other.body.IsList() && !other.body.items.empty() && other.body.items[0].Op() == "retype_enemy")
            {
                sound = Key(other.body.items[0].fields[0].second, "sound");
            }
        }
    }
    if (sound)
    {
        Sound(static_cast<uint8_t>(Number(sound)));
    }
    else
    {
        Log(Label(c.id) + ": no cutscene of the set has _fahlApplySprite's sound (none played)");
    }
    body.layout_dirty = true;
    Redraw();
    // RunEnemyAI_B for a5 (the caller): its type's B routine and OnTick, with the frame's parts
    if (Number(Key(operand, "run_ai")) && Valid(c.entity))
    {
        SpriteList& bodies = session->player.GetSprites();
        const auto cells = [&map = session->room->map](int x, int y) { return map.GetHeightmapCell(x, y); };
        session->behaviours.RunEnemyAiB(c.entity, bodies, cells, session->random, session->player.GetPendingHit(), session->player.GetRules(),
                                        "CSA_" + Hex(c.id, 4).substr(1));
    }
}

cutscene::EventResult RoomSession::CutsceneWorld::LoadRoom(const Value& operand)
{
    // LookupWarpDestination on the room's warps at the player's cell (unless lookup_warp: false):
    // with an entry, g_OriginalRoom its room, g_CurrentRoom the story's variant of it, the player on
    // its cell at $0808; then LoadRoom_0 of g_CurrentRoom with mode 0 (the player's height kept above
    // the floor), then InitRoomDisplay, faded in or not (InitRoomDisplayAndFadeIn: WarpToRoomNoFade)
    Cutscene& c = *session->cutscene;
    GameState* state = session->state.get();
    const Value* lookup = Key(operand, "lookup_warp");
    FloorEvent load;
    load.kind = FloorEvent::Kind::DEBUG_WARP;
    load.room = c.current_room;
    if (!lookup || Number(lookup) != 0)
    {
        const std::vector<WarpEntry> warps = BuildWarpTable(session->room->warps);
        const EntityPosition& p = session->player.GetPosition();
        if (const WarpEntry* entry = FindWarp(warps, p.x, p.y))
        {
            load.kind = FloorEvent::Kind::DOOR;
            load.original = entry->room;
            load.room = StoryRoom(session->transitions, entry->room, [state](uint16_t flag) { return state && state->flags.IsSet(flag); });
            load.arrival = EntityPosition{entry->target_x, entry->target_y, 8, 8, p.z, p.facing};
            if (state)
            {
                state->original_room = entry->room;
            }
            c.current_room = load.room;
        }
    }
    // The effect's last frame stays through the load only for the Nole warp's (as LOAD's)
    if (!(session->transition.Active() && VisualEffect::IsNoleOut(session->transition.GetId())))
    {
        session->transition = {};
    }
    session->change = load;
    session->Load();
    if (!session->room)
    {
        return {};
    }
    c.loaded_room = true;
    c.frame_dirty.clear();
    const Value* display = Key(operand, "display");
    const int load_frames = session->load_frames + session->load_beeps;
    const Value* bell = Key(operand, "bell");
    const bool rings = bell && Number(bell) != 0;
    if (display && Is(*display, "fade_in"))
    {
        // The screen black for the load, then FadeInFromDarkness
        session->blanked = true;
        Shade(CUTSCENE_BLACK, 0, 0, 1);
        c.shade_start = c.frame + load_frames;
        c.shade_dir = -1;
        c.shade_steps = 7;
        c.shade_step_frames = 3;
        c.blank_at = -1;
        // FadeInFromDarkness unblanks the screen as it starts ($8AB8), before its first wait
        c.unblank_at = c.shade_start;
        // WarpToRoomNoFade's CheckBell, as the fade's last wait returns
        c.bell_at = rings ? c.shade_start + RoomSession::FADE_FRAMES : -1;
        return {load_frames + RoomSession::FADE_FRAMES};
    }
    // InitRoomDisplay: the screen as the fades before it left it
    c.bell_at = rings ? c.frame + load_frames : -1;
    return {load_frames};
}

void RoomSession::SetCutscenes(std::shared_ptr<const Landstalker::Cutscenes::CutsceneSet> set)
{
    cutscene_set = std::move(set);
    cutscene_runner.reset();
    BindCutscenes();
}

int RoomSession::CutsceneWorld::Open(int index, std::string& why)
{
    script::ScriptHost* host = session->scripts ? session->scripts->Get() : nullptr;
    if (!host)
    {
        why = session->scripts && !session->scripts->Error().empty() ? session->scripts->Error() : "the archive has no Lua host";
        return 0;
    }
    const Cs::Cutscene& c = session->cutscene_set->cutscenes[static_cast<std::size_t>(index)];
    try
    {
        const script::ScriptHost::FunctionRef fn = host->CutsceneBody("cutscenes/" + Cs::CutsceneName(index) + ".yaml", c.lua);
        script::ScriptHost::BodyInfo info;
        info.kind = script::ScriptHost::BodyKind::CUTSCENE;
        info.id = index;
        if (session->cutscene && !session->cutscene->talk)
        {
            info.self = static_cast<int>(session->cutscene->entity);
        }
        const int body = host->StartBody(fn, info);
        if (body == 0)
        {
            why = "the Lua VM has no room for its coroutine";
        }
        return body;
    }
    catch (const std::exception& e)
    {
        why = e.what();
        return 0;
    }
}

cutscene::LuaBodies::Segment RoomSession::CutsceneWorld::Resume(int body, std::optional<bool> answer)
{
    using Request = script::ScriptHost::BodyCall::Request;
    using Effect = script::ScriptHost::BodyCall::Effect;
    Segment segment;
    script::ScriptHost* host = session->scripts ? session->scripts->Peek() : nullptr;
    if (!host)
    {
        segment.kind = Segment::Kind::FAULT;
        segment.text = "the Lua host is gone";
        return segment;
    }
    session->behaviours.SetSession(session->LuaSession());
    std::vector<uint8_t> sounds;
    script::ScriptHost::BodyCall call;
    script::ScriptHost::Outcome outcome;
    {
        EngineWorld world(EngineWorld::Parts{session->behaviours, session->player.GetSprites(), sounds, session->random});
        outcome = host->ResumeBody(body, world, call, answer);
    }
    session->behaviours.GetJournal().Clear();
    session->events.sounds.insert(session->events.sounds.end(), sounds.begin(), sounds.end());
    if (outcome.kind != script::ScriptHost::Outcome::Kind::MET)
    {
        segment.kind = Segment::Kind::FAULT;
        segment.text = outcome.message;
        if (const auto& log = session->entities.GetData().log; log && !outcome.traceback.empty())
        {
            log("Lua: " + outcome.message + "\n" + outcome.traceback);
        }
        return segment;
    }
    // Its non-blocking calls, in order
    for (const Effect& effect : call.effects)
    {
        switch (effect.kind)
        {
        case Effect::Kind::REDRAW:
            Event("redraw", Value());
            break;
        case Effect::Kind::FRIDAY:
            if (effect.a >= 0)
            {
                WriteVar("g_FridayAnimation1", 1, static_cast<uint32_t>(effect.a));
            }
            if (effect.b >= 0)
            {
                WriteVar("g_FridayAnimation2", 1, static_cast<uint32_t>(effect.b));
            }
            break;
        }
    }
    const Request& request = call.request;
    segment.value = request.value;
    segment.text = request.text;
    segment.flag = request.flag;
    segment.fields = request.fields;
    switch (request.kind)
    {
    case Request::Kind::END: segment.kind = Segment::Kind::END; break;
    case Request::Kind::WAIT: segment.kind = Segment::Kind::WAIT; break;
    case Request::Kind::DIALOGUE: segment.kind = Segment::Kind::DIALOGUE; break;
    case Request::Kind::SAY: segment.kind = Segment::Kind::SAY; break;
    case Request::Kind::FADE: segment.kind = Segment::Kind::FADE; break;
    case Request::Kind::RUN: segment.kind = Segment::Kind::RUN; break;
    case Request::Kind::LOAD_ROOM:
        if (session->cutscene && session->cutscene->talk)
        {
            segment = Segment{};
            segment.kind = Segment::Kind::FAULT;
            segment.text = "cutscene.load_room inside a talk (a cutscene of steps, which cutscene.run runs, can load a room there and abandon the talk)";
            break;
        }
        segment.kind = Segment::Kind::LOAD_ROOM;
        break;
    }
    return segment;
}

void RoomSession::CutsceneWorld::Close(int body)
{
    if (script::ScriptHost* host = session->scripts ? session->scripts->Peek() : nullptr)
    {
        host->EndBody(body);
    }
}

std::optional<uint64_t> RoomSession::CutsceneWorld::FrameCap() const
{
    script::ScriptHost* host = session->scripts ? session->scripts->Peek() : nullptr;
    return host ? host->BodyFrames(script::ScriptHost::BodyKind::CUTSCENE) : std::nullopt;
}

void RoomSession::CutsceneStarted(uint16_t id, int64_t caller)
{
    // (API 12) The cutscene hooks, observe-only: cutscene (id, the caller's slot or -1) as it
    // starts, cutscene_end (id, abandoned) as it ends; cutscene.running between
    if (script::ScriptHost* host = scripts ? scripts->Peek() : nullptr)
    {
        host->SetRunningCutscene(id);
        // (API 15) cutscene.dialogue's ids: the archive's table
        const std::optional<std::size_t> dialogues = CutsceneDialogueCount();
        host->SetCutsceneDialogues(dialogues ? std::optional<int64_t>(static_cast<int64_t>(*dialogues)) : std::nullopt);
        DispatchHook("cutscene", {id, caller});
    }
}

void RoomSession::CutsceneEnded(uint16_t id, bool abandoned)
{
    if (script::ScriptHost* host = scripts ? scripts->Peek() : nullptr)
    {
        host->SetRunningCutscene(std::nullopt);
        DispatchHook("cutscene_end", {id, abandoned ? 1 : 0});
    }
}

void RoomSession::StartQueuedCutscenes()
{
    // (API 12) cutscene.start's requests, at the ACTION point (no talk this frame): each run as a
    // talk's action is (no caller, its room kept), one after the other
    script::ScriptHost* host = scripts ? scripts->Peek() : nullptr;
    if (!host)
    {
        return;
    }
    for (const int64_t id : host->TakeStartedCutscenes())
    {
        std::string why;
        ActionScripts::Run run = TalkCutscene(static_cast<uint16_t>(id), false, {}, why, true);
        if (!run)
        {
            if (const auto& log = entities.GetData().log)
            {
                log("Lua: cutscene.start(" + std::to_string(id) + ") not run: " + why);
            }
            continue;
        }
        actions.Sequence().Run(std::move(run), "cutscene.start");
    }
}

void RoomSession::MakeCutsceneRunner()
{
    if (cutscene_runner || !cutscene_set)
    {
        return;
    }
    const auto& log = entities.GetData().log;
    cutscene_world.reset(new CutsceneWorld(this));
    cutscene_runner.reset(new cutscene::Runner(*cutscene_set, *cutscene_world, DialogueSeam(), log));
    if (scripts)
    {
        cutscene_runner->SetLua(cutscene_world.get());
    }
}

std::string RoomSession::CutsceneMissing(uint16_t id) const
{
    if (!cutscene_set)
    {
        return "the archive has no cutscenes";
    }
    if (!state)
    {
        return "no game state";
    }
    if (id >= cutscene_set->cutscenes.size())
    {
        return "the archive's cutscenes end at " + std::to_string(cutscene_set->cutscenes.size() - 1);
    }
    if (!behaviours.GetData().behaviours)
    {
        return "no behaviour scripts";
    }
    const_cast<RoomSession*>(this)->MakeCutsceneRunner();
    cutscene_world->session = const_cast<RoomSession*>(this);
    const std::string missing = cutscene_runner->Missing(id);
    return missing.empty() ? std::string() : "it needs " + missing + ", which the engine doesn't run yet";
}

void RoomSession::BindCutscenes()
{
    if (!cutscene_set)
    {
        behaviours.SetCutsceneHost({});
        return;
    }
    EntityBehaviours::CutsceneHost host;
    host.check = [this](uint16_t id, std::size_t) { return CutsceneMissing(id); };
    host.lock = [this](uint16_t id, EntityBehaviours::WalkMode mode) {
        // What the cutscene does to a playback lock, for the guard's walk: one the engine can't run
        // stops the walk there (as an unbound command); one that stops the playback (`set:
        // {playback: {word: 0}}`) or starts a sequence that ends live (`playback: {start: n}`, as
        // WalkLock's PlaybackInput: one that ends in a hold only takes over a lock) releases it;
        // else the walk goes on past its record (its normal return: the record done)
        using Step = BehaviourProgram::WalkStep;
        const InputPlaybackRules* rules = player.GetPlayback().GetRules();
        const auto ends = [rules](const Value& start, bool hold) {
            if (!rules || !start.IsInt())
            {
                return false;
            }
            const std::size_t k = static_cast<std::size_t>(start.number & 0xFF) >= 0x80 ? 0 : static_cast<std::size_t>(start.number & 0xFF);
            return k < rules->sequences.size() && !rules->sequences[k].steps.empty() && rules->sequences[k].steps.back().IsHold() == hold;
        };
        if (!CutsceneMissing(id).empty())
        {
            return Step::STOP;
        }
        if (mode == EntityBehaviours::WalkMode::REACH)
        {
            return Step::GO;
        }
        bool releases = false;
        std::vector<std::string> seen;
        std::function<void(const Value&)> scan = [&](const Value& body) {
            Cs::ForEachStep(body, "", [&](const Value& s, const std::string&) {
                const std::string op = s.Op();
                if (!s.IsMap())
                {
                    return;
                }
                const Value& v = s.fields[0].second;
                if (op == "playback")
                {
                    if (const Value* start = v.Find("start");
                        start && (ends(*start, false) || (mode == EntityBehaviours::WalkMode::TAKEOVER && ends(*start, true))))
                    {
                        releases = true;
                    }
                }
                else if (op == "set")
                {
                    if (const Value* p = v.Find("playback"); p && p->IsMap())
                    {
                        if (const Value* w = p->Find("word"); w && w->IsInt() && w->number == 0)
                        {
                            releases = true;
                        }
                    }
                }
                else if (op == "call" || op == "goto")
                {
                    std::string target;
                    if (v.IsStr())
                    {
                        target = v.text;
                    }
                    else if (const Value* h = v.Find("helper"))
                    {
                        target = h->text;
                    }
                    else if (const Value* t = v.Find("cutscene"))
                    {
                        target = t->text;
                    }
                    if (target.empty() || std::find(seen.begin(), seen.end(), target) != seen.end())
                    {
                        return;
                    }
                    seen.push_back(target);
                    if (const auto index = Cs::CutsceneIndex(target); index && *index < static_cast<int>(cutscene_set->cutscenes.size()))
                    {
                        scan(cutscene_set->cutscenes[static_cast<std::size_t>(*index)].body);
                    }
                    else if (const Cs::Helper* helper = cutscene_set->FindHelper(target))
                    {
                        scan(helper->body);
                    }
                }
            });
        };
        scan(cutscene_set->cutscenes[id].body);
        return releases ? Step::RELEASE : Step::GO;
    };
    behaviours.SetCutsceneHost(std::move(host));
}

std::optional<uint16_t> RoomSession::GetCutsceneId() const
{
    if (!cutscene)
    {
        return std::nullopt;
    }
    return cutscene->id;
}

std::string RoomSession::DescribeCutscene() const
{
    if (!cutscene || !cutscene_runner)
    {
        return {};
    }
    std::string text = Label(cutscene->id) + " at " + cutscene_runner->Where() + ", frame " + std::to_string(cutscene->frame) +
                        ", for " + cutscene->room_name + "'s entity " + std::to_string(cutscene->entity);
    if (const std::optional<uint16_t> dialogue = CutsceneDialogueId())
    {
        text += "; dialogue " + Hex(*dialogue, 3);
    }
    return text;
}

void RoomSession::StartCutscene(std::size_t index)
{
    const uint16_t id = behaviours.GetSuspended()->cutscene;
    MakeCutsceneRunner();
    cutscene_world->session = this;
    NewCutscene();
    cutscene->id = id;
    cutscene->entity = index;
    cutscene->room_name = RoomName();
    cutscene->current_room = room_index;
    cutscene->shade_from = darkness;
    cutscene->shade_whole = whole_palette_fade;
    events.cutscene_started = id;
    if (const auto& log = entities.GetData().log)
    {
        log(RoomName() + "'s entity " + std::to_string(index) + " starts " + Label(id) + " (" + behaviours.Describe(index) + ")");
    }
    CutsceneStarted(id, static_cast<int64_t>(index));
    pause = Pause::CUTSCENE;
    step_frame = 0;
    steps.push_back({Step::Kind::CUTSCENE, 0});
    const cutscene::Runner::Status started = cutscene_runner->Start(id);
    if (started == cutscene::Runner::Status::UNSUPPORTED)
    {
        // (The check before it should have refused it: as an abandon, the record kept)
        OnCutsceneStatus(static_cast<int>(started));
        return;
    }
    OnCutsceneStatus(static_cast<int>(cutscene_runner->Step(raw_pad)));
}

bool RoomSession::StartCollapseCutscene(uint16_t id)
{
    const auto& log = entities.GetData().log;
    const std::string missing = CutsceneMissing(id);
    if (!missing.empty())
    {
        if (log && !logged_duel)
        {
            logged_duel = true;
            log(RoomName() + ": the player fainted in Fahl's duel: " + Label(id) + " (ProcessDialogueScriptAction) isn't run (" + missing +
                "), the collapse's count goes on as the code leaves it (said once)");
        }
        return true;
    }
    // a5 as the frame's code left it at :45: MoveSpritesWithPlatforms' last slot, the list's end (the
    // first from Sprite1 whose X byte is negative, or the one after the fifteenth); ProcessPlayerDamage
    // returns before it writes a5 while the collapse runs
    const SpriteList& bodies = player.GetSprites();
    std::size_t end = entities.GetEntities().size();
    for (std::size_t k = 0; k < end && k + 1 < bodies.size(); ++k)
    {
        if (bodies[k + 1].list_end)
        {
            end = k;
            break;
        }
    }
    MakeCutsceneRunner();
    cutscene_world->session = this;
    NewCutscene();
    cutscene->id = id;
    cutscene->collapse = true;
    cutscene->entity = end;
    cutscene->room_name = RoomName();
    cutscene->current_room = room_index;
    cutscene->shade_from = darkness;
    cutscene->shade_whole = whole_palette_fade;
    events.cutscene_started = id;
    if (log)
    {
        log(RoomName() + ": the player's collapse in Fahl's duel starts " + Label(id) + " (its `self` the sprite list's end, slot " +
            std::to_string(end) + ")");
    }
    CutsceneStarted(id, -1);
    pause = Pause::CUTSCENE;
    step_frame = 0;
    steps.push_back({Step::Kind::CUTSCENE, 0});
    cutscene::Runner::Status status = cutscene_runner->Start(id);
    if (status != cutscene::Runner::Status::UNSUPPORTED)
    {
        status = cutscene_runner->Step(raw_pad);
    }
    return !OnCutsceneStatus(static_cast<int>(status));
}

void RoomSession::NextCutsceneFrame()
{
    cutscene_world->session = this;
    ++cutscene->frame;
    if (cutscene->bell_at >= 0 && cutscene->frame >= cutscene->bell_at)
    {
        cutscene->bell_at = -1;
        CheckBell();
    }
}

void RoomSession::StepCutscene()
{
    // A frozen frame: the runner's next steps, up to its next wait or its end
    NextCutsceneFrame();
    // (The dialogue reads the hardware pad, UpdateControllerInputs': not through the menu's mask)
    OnCutsceneStatus(static_cast<int>(cutscene_runner->Step(raw_pad)));
}

void RoomSession::CutsceneColours()
{
    Cutscene& c = *cutscene;
    SetDarkness(c.Shade(), c.shade_whole);
    if (c.blank_at >= 0 && c.frame >= c.blank_at)
    {
        blank_after_frame = true;
        c.blank_at = -1;
    }
    if (c.unblank_at >= 0 && c.frame >= c.unblank_at)
    {
        blanked = false;
        blank_after_frame = false;
        c.unblank_at = -1;
    }
    if (transition.Active())
    {
        if (const int sound = transition.Tick(random))
        {
            events.sounds.push_back(static_cast<uint8_t>(sound));
        }
    }
    if (load_beeps > 0 || load_music)
    {
        SoundLifeStockAlarm();
    }
}

bool RoomSession::OnCutsceneStatus(int status_value)
{
    using Status = cutscene::Runner::Status;
    const auto status = static_cast<Status>(status_value);
    if (!room)
    {
        // A load failed (Load said why): the cutscene and the frame are over
        ClearCutscene(true);
        return false;
    }
    CutsceneColours();
    if (status == Status::FRAME)
    {
        return true;
    }
    EndCutscene();
    return false;
}

void RoomSession::EndCutscene()
{
    // The runner returned (or faulted: what ran stays): the step over, the frame goes on in this tick
    const Cutscene ended = *cutscene;
    const bool abandoned = cutscene_runner->Abandoned() || !cutscene_runner->Error().empty();
    // (The box as the cutscene left it: the game closes nothing at a CSA's return)
    ClearCutscene(false);
    if (!steps.empty() && steps.front().kind == Step::Kind::CUTSCENE)
    {
        steps.pop_front();
    }
    step_frame = 0;
    pause = Pause::NONE;
    events.cutscene_ended = std::make_pair(ended.id, abandoned);
    if (!cutscene_runner->Error().empty())
    {
        if (const auto& log = entities.GetData().log)
        {
            log(RoomName() + ": " + Label(ended.id) + " stopped (" + cutscene_runner->Error() + "): its caller's script stops on its record");
        }
    }
    CutsceneEnded(ended.id, abandoned);
    if (ended.collapse)
    {
        // (CB13) The collapse's: its return is LoadPlayerSpecialAnimation's (the bsr's, or the bra's
        // rts to GameLoop), the frame on at :46. An abandon's four pops would unwind past GameLoop's
        // return (the game's crash: CSA_0032's end with health left, which the game never reaches)
        if (cutscene_runner->Abandoned() && !logged_duel_crash)
        {
            logged_duel_crash = true;
            if (const auto& log = entities.GetData().log)
            {
                log(RoomName() + ": " + Label(ended.id) + " abandons from the collapse, where the game's stack has no script to "
                    "return past (it crashes): the engine goes on at :46 (said once)");
            }
        }
        if (ended.frame > 0)
        {
            FinishFromSprites();
        }
        return;
    }
    SpriteList& bodies = player.GetSprites();
    PendingHit& hit = player.GetPendingHit();
    const auto cells = [&map = room->map](int x, int y) { return map.GetHeightmapCell(x, y); };
    if (ended.loaded_room)
    {
        // The caller's room is gone: the frame goes on at :38 in the new one (the abandon's return
        // to the game loop)
        behaviours.Resume(EntityBehaviours::ResumeMode::ABANDON, bodies, cells, random, hit, player.GetRules());
        AfterEntities();
        return;
    }
    if (!cutscene_runner->Error().empty())
    {
        // A fault: the caller stops on its record (as for a command the engine doesn't run), the
        // entities after it run
        // (one inside an enemy AI's tick ends that too)
        const std::size_t index = behaviours.GetSuspended() ? behaviours.GetSuspended()->index : ended.entity;
        const std::size_t place = behaviours.GetSuspended() ? behaviours.GetSuspended()->place : ended.entity;
        behaviours.Resume(EntityBehaviours::ResumeMode::ABANDON, bodies, cells, random, hit, player.GetRules());
        // (API 12: a Lua body's fault is the caller's FAULT, as a Lua record's)
        behaviours.GetEntity(index).state.stopped =
            cutscene_runner->LuaFault() ? BehaviourState::Stop::FAULT : BehaviourState::Stop::UNSUPPORTED;
        RunEntitiesFrom(place + 1);
        return;
    }
    if (abandoned)
    {
        // The record kept, the entities after it not run: :38 on
        behaviours.Resume(EntityBehaviours::ResumeMode::ABANDON, bodies, cells, random, hit, player.GetRules());
        AfterEntities();
        return;
    }
    // The normal return: the caller's script goes on past its record in this tick, then the
    // entities after it (a cutscene that took no frame ends in the frame it started: the same tick)
    const std::optional<std::size_t> stopped =
        behaviours.Resume(EntityBehaviours::ResumeMode::NORMAL, bodies, cells, random, hit, player.GetRules(), ended.frame == 0);
    if (stopped)
    {
        OnEntitiesStopped(*stopped);
        return;
    }
    // (AfterEntities takes the scripts' sounds of the rest of the pass)
    AfterEntities();
}

namespace
{
    // Whether a value names the word anywhere in it: a `self` operand, or a `self` key (set: {self:
    // {...}}, add: {self: {...}}, the usual way to write the caller)
    bool Mentions(const Value& v, const std::string& word)
    {
        if (v.IsStr())
        {
            return v.text == word;
        }
        for (const Value& item : v.items)
        {
            if (Mentions(item, word))
            {
                return true;
            }
        }
        for (const auto& field : v.fields)
        {
            if (field.first == word || Mentions(field.second, word))
            {
                return true;
            }
        }
        return false;
    }
} // namespace

std::string RoomSession::TalkCutsceneMissing(uint16_t id, bool sign, bool queued) const
{
    const std::string missing = CutsceneMissing(id);
    return missing.empty() ? TalkRuleMissing(id, sign, queued) : missing;
}

namespace
{
    // What a talk's action can't have, in the cutscene, its branches, and the helpers and cutscenes
    // it calls or jumps to. The action runs with no caller (a5 is whatever the talk left: design
    // "cutscene actions" 5.5): no `self`, no rotation of the caller, no handover; a sign's can't
    // abandon (_signTalk pushes nothing for the four pops). A room load is a talk's alone, and only
    // if its abandon follows (CSA_00D2's pops drop the talk's frames, so its rts lands at :32): a
    // return into _talkStart would turn an entity of the new room, as g_TalkingSprite would name
    // one. So the paths through it are walked, not its steps in order.
    class TalkRule
    {
    public:
        TalkRule(const Cs::CutsceneSet& set, bool sign, bool queued) : set(set), sign(sign), queued(queued) {}

        std::string Check(uint16_t id)
        {
            if (id >= set.cutscenes.size())
            {
                return {};
            }
            running.push_back(Cs::CutsceneName(id));
            Paths returns = NO_PATH;
            const Paths end = Walk(set.cutscenes[id].body, START, returns);
            if ((returns | end) & LOADED)
            {
                Refuse("a return to the talk after a room load");
            }
            return found.empty() ? std::string() : "it has " + found;
        }

    private:
        // The ways a step can be reached, each a bit: whether a room load has run on the way, and
        // whether an abandon has (the steps after one still run, their return the game loop's)
        using Paths = uint8_t;
        static constexpr Paths NO_PATH = 0, START = 1, LOADED = 2, ABANDONED = 4, LOADED_ABANDONED = 8;

        const Cs::CutsceneSet& set;
        const bool sign, queued;
        std::string found;                // The first one, or none
        std::vector<std::string> running; // The bodies being walked: one inside itself isn't walked again

        void Refuse(const std::string& what)
        {
            if (found.empty())
            {
                found = what;
            }
        }

        static std::string Target(const Value& operand)
        {
            if (operand.IsStr())
            {
                return operand.text;
            }
            const Value* name = operand.Find("helper");
            name = name ? name : operand.Find("cutscene");
            return name ? name->text : std::string();
        }

        const Value* Body(const std::string& target) const
        {
            if (const auto index = Cs::CutsceneIndex(target))
            {
                return *index >= 0 && *index < static_cast<int>(set.cutscenes.size()) ? &set.cutscenes[static_cast<std::size_t>(*index)].body : nullptr;
            }
            const Cs::Helper* helper = set.FindHelper(target);
            return helper ? &helper->body : nullptr;
        }

        // A step no talk's action can have, wherever it is
        void CheckStep(const Value& s, const std::string& op)
        {
            if (Mentions(s, "self"))
            {
                Refuse("`self` (a talk's action has no caller)");
            }
            else if (op == "rotate" && s.IsMap())
            {
                const Value* target = s.fields[0].second.Find("target");
                if (!target || !target->IsStr() || target->text != "player")
                {
                    Refuse("the caller's rotation (a talk's action has no caller)");
                }
            }
            else if (op == "handover")
            {
                Refuse("a handover (a talk's action has no caller)");
            }
            else if (op == "shop_event")
            {
                Refuse("a shop's event inside a talk");
            }
            else if (op == "respawn")
            {
                Refuse("a respawn (it validates its caller's place; a talk's action has no caller)");
            }
            else if (op == "load_room" && (sign || queued))
            {
                Refuse("a room load inside a talk");
            }
            else if (op == "abandon" && sign)
            {
                Refuse("an abandon of a sign's talk");
            }
        }

        // The paths past the list's end, of those that reach its start; those that return from its
        // body on the way are added to returns
        Paths Walk(const Value& list, Paths at, Paths& returns)
        {
            for (const Value& s : list.items)
            {
                if (!found.empty())
                {
                    return NO_PATH;
                }
                const std::string op = s.Op();
                if (op == "label")
                {
                    at |= START; // From its gotos, none of them after a load (refused below)
                }
                CheckStep(s, op);
                if ((at & (LOADED | LOADED_ABANDONED)) && Mentions(s, "talker"))
                {
                    Refuse("the talker after a room load inside a talk");
                }
                if (op == "if")
                {
                    const Value* then = s.Find("then");
                    const Value* otherwise = s.Find("else");
                    const Paths taken = then ? Walk(*then, at, returns) : at;
                    at = taken | (otherwise ? Walk(*otherwise, at, returns) : at);
                }
                else if ((op == "repeat" || op == "for_each_entity") && s.IsMap())
                {
                    if (const Value* body = s.fields[0].second.Find("do"))
                    {
                        // Its rounds, until they bring no new path; for_each_entity may have none
                        Paths before = at, after = NO_PATH;
                        for (Paths seen = NO_PATH; before != seen;)
                        {
                            seen = before;
                            after |= Walk(*body, before, returns);
                            before |= after;
                        }
                        at = op == "repeat" ? after : before;
                    }
                }
                else if ((op == "call" || op == "goto") && s.IsMap() && at != NO_PATH)
                {
                    const bool jump = op == "goto";
                    if (jump && (at & (LOADED | LOADED_ABANDONED)))
                    {
                        Refuse("a goto after a room load inside a talk (the check doesn't follow it)");
                    }
                    const std::string target = Target(s.fields[0].second);
                    const Value* body = Body(target);
                    Paths back = jump ? NO_PATH : at;
                    if (body && std::find(running.begin(), running.end(), target) == running.end())
                    {
                        running.push_back(target);
                        Paths returned = NO_PATH;
                        back = Walk(*body, at, returned);
                        back |= returned;
                        running.pop_back();
                    }
                    if (jump)
                    {
                        returns |= back; // The target's return is this body's
                        back = NO_PATH;
                    }
                    at = back;
                }
                else if (op == "load_room")
                {
                    at = static_cast<Paths>((at & (START | LOADED) ? LOADED : NO_PATH) |
                                            (at & (ABANDONED | LOADED_ABANDONED) ? LOADED_ABANDONED : NO_PATH));
                }
                else if (op == "abandon")
                {
                    at = static_cast<Paths>((at & (START | ABANDONED) ? ABANDONED : NO_PATH) |
                                            (at & (LOADED | LOADED_ABANDONED) ? LOADED_ABANDONED : NO_PATH));
                }
                else if (op == "return")
                {
                    returns |= at;
                    at = NO_PATH;
                }
            }
            return at;
        }
    };
} // namespace

std::string RoomSession::TalkRuleMissing(uint16_t id, bool sign, bool queued) const
{
    return cutscene_set ? TalkRule(*cutscene_set, sign, queued).Check(id) : std::string();
}

bool RoomSession::TalkCutsceneRunning() const
{
    return cutscene && cutscene->talk;
}

ActionScripts::Run RoomSession::TalkCutscene(uint16_t id, bool sign, std::function<void()> abandoned, std::string& why, bool queued)
{
    why = TalkCutsceneMissing(id, sign, queued);
    if (!why.empty())
    {
        return {};
    }
    auto started = std::make_shared<bool>(false);
    return [this, id, sign, started, abandoned, queued](const Joypad&, ActionSequence::Frame& frame) {
        using Status = cutscene::Runner::Status;
        Status status = Status::FRAME;
        // Its dialogue's strings in the talk's frame, after the talk's own (StepAction's order)
        struct Route
        {
            RoomSession* session;
            ~Route() { session->RouteCutsceneTexts(nullptr); }
        } route{this};
        RouteCutsceneTexts(&frame);
        // The talk's own sounds of this frame before the cutscene's, whichever list those go to
        FlushActionSounds();
        if (!*started)
        {
            // As StartCutscene, in the talk's frames (the ACTION step): ProcessDialogueScriptAction
            *started = true;
            MakeCutsceneRunner();
            cutscene_world->session = this;
            NewCutscene();
            cutscene->id = id;
            cutscene->talk = true;
            const std::optional<int> talker = actions.TalkingEntity();
            cutscene->entity = talker && *talker > 0 ? static_cast<std::size_t>(*talker - 1) : 0;
            cutscene->room_name = RoomName();
            cutscene->current_room = room_index;
            cutscene->shade_from = darkness;
            cutscene->shade_whole = whole_palette_fade;
            events.cutscene_started = id;
            if (const auto& log = entities.GetData().log)
            {
                log(RoomName() + (queued ? "'s cutscene.start starts " : "'s talk starts ") + Label(id));
            }
            CutsceneStarted(id, -1);
            status = cutscene_runner->Start(id);
            if (status != Status::UNSUPPORTED)
            {
                status = cutscene_runner->Step(raw_pad);
            }
        }
        else
        {
            NextCutsceneFrame();
            status = cutscene_runner->Step(raw_pad);
        }
        if (!room || !cutscene)
        {
            // A load failed (Load said why): the cutscene, the talk and the frame are over
            ClearCutscene(true);
            actions.Sequence().Clear();
            return false;
        }
        CutsceneColours();
        if (status == Status::FRAME)
        {
            return true;
        }
        // Its return: the talk goes on (_processPendingDialogue's rts), or after an abandon the frame
        // at :32, in the new room if it loaded one (its talk is gone, however it ends)
        const bool loaded = cutscene->loaded_room;
        const bool abandon = cutscene_runner->Abandoned() || loaded;
        const std::string error = cutscene_runner->Error();
        ClearCutscene(false);
        events.cutscene_ended = std::make_pair(id, abandon || !error.empty());
        CutsceneEnded(id, abandon || !error.empty());
        if (!error.empty())
        {
            if (const auto& log = entities.GetData().log)
            {
                log(RoomName() + ": " + Label(id) + " stopped (" + error + "): " +
                    (loaded ? "its room load has ended the talk, as an abandon does" : "the talk goes on"));
            }
        }
        if (sign && loaded)
        {
            // (Only a Lua body's cutscene.run gets here: the check refuses the steps')
            behaviours.LogOnce(RoomName() + ": " + Label(id) + " loaded a room from a sign's talk, where the game's stack has nothing "
                               "to pop (it crashes): the engine goes on at :32", "sign talk room load");
        }
        if (abandon && abandoned && (error.empty() || loaded))
        {
            abandoned();
            // g_Controller1State, which :32 reads, is the talk's last read of the pad
            // (UpdateControllerInputs: its texts' waits and polls), if one of them read it
            const dialogue::ScriptText* text = ScriptTextbox();
            if (const std::optional<dialogue::TextPad> read = text ? text->LastPad() : std::nullopt)
            {
                player.FramePad() = Joypad{read->up, read->down, read->left, read->right, read->a, read->b, read->c, read->start};
            }
        }
        return false;
    };
}

void RoomSession::NewCutscene()
{
    // The script textbox the cutscene's: the session steps it from here to the cutscene's end
    cutscene.reset(new Cutscene());
    HoldTextbox(true);
}

void RoomSession::ClearCutscene(bool cut)
{
    // A dialogue under way only when the cutscene is cut off (a load that failed, a drop): its hold
    // let go too
    const bool dropped = DropCutsceneDialogue();
    if (cutscene && cutscene->shop_wait)
    {
        // Cut off in a shop event's text: the action sequence was the cutscene's
        actions.Sequence().Clear();
    }
    cutscene.reset();
    camera_hold.reset(); // (the game loop scrolls to the player again)
    HoldTextbox(false);
    if (cut && dropped)
    {
        if (const auto& log = entities.GetData().log)
        {
            log(RoomName() + ": a cutscene dialogue was cut off with its cutscene");
        }
    }
}

void RoomSession::DropCutscene()
{
    // (The engine's only: a room entered from outside the game, the debug keys.) A cutscene cut
    // off leaves no box behind, as a fresh room shows it: the printer's queue, its string and its box
    // dropped at once (Abort), with no frames
    if (!cutscene)
    {
        return;
    }
    ClearCutscene(false);
    if (dialogue::ScriptText* text = ScriptTextbox())
    {
        text->Abort();
    }
}

void RoomSession::TakeFridayPose()
{
    // LoadFridayTiles (fridayanimation.asm): the tiles of SpriteGfx099's animation d2 / 4 and frame
    // d3 / 4 to VRAM, which her sprite shows from the VBlank on
    for (const friday::TileLoad& load : friday_frame.tiles)
    {
        FridayPose pose;
        pose.graphic = static_cast<uint8_t>(load.graphic);
        pose.pose.animation = static_cast<std::size_t>(load.count / 4);
        pose.pose.frame = static_cast<std::size_t>(load.frame / 4);
        friday_pose = pose;
    }
}

namespace
{
    // A VDP command of Friday's animation as a write to CRAM line 0: its entry, or none for another
    // command or line. A CRAM write command is CD 000011 (bits 31-30 and 7-4), its byte address in
    // bits 29-16 (CRAM's 128 bytes wrap); the engine shows line 0 alone (colour 0 the backdrop, 15
    // the room's black).
    std::optional<std::size_t> FridayCramEntry(uint32_t command)
    {
        constexpr uint32_t CRAM_WRITE_MASK = 0xC00000F0u;
        constexpr uint32_t CRAM_WRITE = 0xC0000000u;
        const uint32_t entry = ((command >> 16) & 0x7Fu) / 2u;
        if ((command & CRAM_WRITE_MASK) != CRAM_WRITE || entry >= 16)
        {
            return std::nullopt;
        }
        return entry;
    }
}

void RoomSession::ApplyFridayCram()
{
    // The spell's _flashWrite (fridayanimation.asm): its VDP commands write CRAM alone (g_Pal0Active
    // untouched, so RestorePalette0 doesn't see them), shown until the line's next upload (a fade's,
    // the poison's flash, RestorePalette0's), as Gola's: WriteCram. Another line's write said once.
    for (const friday::CramWrite& write : friday_frame.cram)
    {
        const std::optional<std::size_t> entry = FridayCramEntry(write.command);
        if (!entry)
        {
            behaviours.LogOnce(std::format("Friday's animation writes VDP command ${:08X}: the engine shows only CRAM line 0's writes",
                                           write.command),
                               std::format("friday cram {:08X}", write.command));
            continue;
        }
        const uint16_t was = palettes.WriteCram(*entry, write.colour);
        events.palette_changed = events.palette_changed || was != write.colour;
    }
}

void RoomSession::LookAheadFriday()
{
    friday_next_cram.clear();
    if (!state || !friday_rules)
    {
        return;
    }
    // Her state as the next frame's step finds it (her states only change in her own steps while
    // her spell runs: its callers wait for its end), so a copy, stepped
    friday::State next = state->transient.friday;
    for (const friday::CramWrite& write : friday::Step(next, *friday_rules, {blanked, window}).cram)
    {
        if (const std::optional<std::size_t> entry = FridayCramEntry(write.command))
        {
            friday_next_cram.emplace_back(*entry, write.colour);
        }
    }
}

void RoomSession::CutsceneDelete::operator()(CutsceneWorld* p) const { delete p; }
void RoomSession::CutsceneDelete::operator()(Cutscene* p) const { delete p; }
void RoomSession::CutsceneDelete::operator()(cutscene::Runner* p) const { delete p; }
