#include "EngineWorld.h"

#include "ControllerPlayback.h"
#include "InputPlaybackRules.h"
#include "PlayerControl.h"
#include "EnemyStats.h"
#include "combat/EnemyAiKit.h"
#include "combat/PlayerDamage.h"
#include "combat/Status.h"
#include "friday/Friday.h"
#include "state/GameRules.h"
#include "state/GameState.h"

#include <algorithm>
#include <stdexcept>

EngineWorld::EngineWorld(EntityBehaviours::Context& context)
    : parts{context.owner, context.bodies, context.sounds, context.random, &context}
{
}

EngineWorld::EngineWorld(const Parts& parts_in)
    : parts(parts_in)
{
}

uint32_t EngineWorld::Available() const
{
    return SessionFeatures(parts.owner.GetSession());
}

uint32_t EngineWorld::SessionFeatures(const EntityBehaviours::Session& session)
{
    // Per-entity health comes with the system that keeps it; the playback with the player's
    // (ControllerPlayback); the attack bits are the sword's swing's (PlayerActions), always kept, as
    // is the previous action (PrevAction: the player's PlayerAnimation, an entity's FinishGameFrame);
    // a chest's index (its AIState, RoomEntities' spawn) is read against the state's chests opened,
    // so with a state; the player's hurt timer, special animation and damage bit ProcessPlayerDamage's
    // (RoomSession::SetPlayerDamage, with a state)
    // The enemy AI's fields and kit are the bodies' and the behaviours' own (ENEMY_AI), always kept
    // An entity's health and invincibility (CurrentHealth's high byte, $FF invincible) are the
    // enemy damage's (HEALTH: RoomSession::SetEnemyDamage, CB7)
    return (session.state ? world::GAME_STATE | world::MEMORY | world::LUA_STATE | world::CHEST_INDEX : 0u) |
           (session.playback ? world::PLAYBACK : 0u) | world::ATTACK_BITS | world::PREV_ACTION | world::ENEMY_AI |
           (session.player_damage ? world::PLAYER_STATUS | world::DAMAGE_BIT : 0u) | (session.enemy_damage ? world::HEALTH : 0u);
}

int EngineWorld::EntityCount() const
{
    // Every room entity that has a body (EntityBehaviours::Run's)
    const std::size_t bodies = parts.bodies.empty() ? 0 : parts.bodies.size() - 1;
    return static_cast<int>(std::min(parts.owner.GetEntities().size(), bodies));
}

int EngineWorld::ListLength() const
{
    // Those before the first body that ends the list (the bodies after it are kept: EntityCount)
    const std::size_t end = parts.bodies.empty() ? 0 : ListEnd(parts.bodies) - 1;
    return std::min(EntityCount(), static_cast<int>(end));
}

std::size_t EngineWorld::Index(int body) const
{
    if (body == world::PLAYER)
    {
        return 0;
    }
    if (body < 0 || body >= EntityCount())
    {
        throw std::out_of_range("no body " + std::to_string(body) + " in the room's " + std::to_string(EntityCount()));
    }
    return static_cast<std::size_t>(body) + 1;
}

GameState& EngineWorld::State() const
{
    if (!parts.owner.GetSession().state)
    {
        throw world::Unsupported{world::GAME_STATE};
    }
    return *parts.owner.GetSession().state;
}

namespace
{
    // (API 16) The byte of the player's appearance a field is, or none
    uint8_t PlayerLook::*LookByte(world::Field field)
    {
        switch (field)
        {
        case world::Field::ANIM_CTRL: return &PlayerLook::anim_ctrl;
        case world::Field::GRAPHIC: return &PlayerLook::graphic;
        case world::Field::SPRITE_TYPE: return &PlayerLook::sprite_type;
        case world::Field::ANIM_FLAGS: return &PlayerLook::anim_flags;
        default: return nullptr;
        }
    }
}

const PlayerLook& EngineWorld::Look() const
{
    const EntityBehaviours::Session& session = parts.owner.GetSession();
    if (session.player)
    {
        return session.player->GetLook();
    }
    return State().transient.look;
}

void EngineWorld::SetLook(const PlayerLook& look)
{
    // The player's (their body's graphic, sprite_type and anim_ctrl with it, and back with it) and the
    // state's, as a cutscene's writes (RoomCutscenes.cpp's SetPlayerLook)
    const EntityBehaviours::Session& session = parts.owner.GetSession();
    GameState& state = State();
    Journal().Undo(&state.transient.look, [&state, player = session.player, was = Look(), state_was = state.transient.look] {
        state.transient.look = state_was;
        if (player)
        {
            player->SetLook(was);
        }
    });
    state.transient.look = look;
    if (session.player)
    {
        session.player->SetLook(look);
    }
}

int64_t EngineWorld::ReadBody(const SpriteBody& body, world::Field field, uint16_t type)
{
    using world::Field;
    namespace f = body_fields;
    switch (field)
    {
    case Field::X: return f::X(body);
    case Field::Y: return f::Y(body);
    case Field::SUB_X: return f::SubX(body);
    case Field::SUB_Y: return f::SubY(body);
    case Field::FINE_X: return f::FineX(body);
    case Field::FINE_Y: return f::FineY(body);
    case Field::Z: return f::Z(body);
    case Field::Z_LOW: return f::ZLow(body);
    case Field::FLOOR: return f::Floor(body);
    case Field::ON_FLOOR: return f::OnFloor(body);
    case Field::FACING: return f::Facing(body);
    case Field::ACTION: return f::Action(body);
    case Field::FALL_JUMP_RATE: return f::FallJumpRate(body);
    case Field::STANDING_ON: return f::StandingOn(body);
    case Field::HOSTILE: return f::Hostile(body);
    case Field::PARKED: return f::Parked(body);
    case Field::GRAVITY: return f::Gravity(body);
    case Field::GROUND_TYPE: return f::GroundType(body);
    case Field::HITBOX_Z_END_LOW: return f::HitboxZEndLow(body);
    case Field::NOT_SOLID: return f::NotSolid(body);
    case Field::WALK_BACKWARDS: return f::WalkBackwards(body);
    case Field::TYPE: return type;
    case Field::SPEED: return body.speed;
    case Field::SIZE: return body.size;
    case Field::HEIGHT: return body.height;
    case Field::GRAPHIC: return body.graphic;
    case Field::HIDDEN: return (body.state_flags & SpriteBody::SF_HIDDEN) ? 1 : 0;
    case Field::CARRIED: return (body.state_flags & SpriteBody::SF_CARRIED) ? 1 : 0;
    case Field::LIFTABLE: return (body.interact & SpriteBody::IF_LIFTABLE) ? 1 : 0;
    case Field::NO_ROTATE: return (body.interact & SpriteBody::IF_NO_ROTATE) ? 1 : 0;
    case Field::FRICTIONLESS: return (body.interact & SpriteBody::IF_FRICTIONLESS) ? 1 : 0;
    case Field::NO_DRAW: return (body.interact & SpriteBody::IF_NO_DRAW) ? 1 : 0;
    case Field::PREVIOUS_ACTION: return body.prev_action;
    case Field::AI_STATE: return body.ai_state;
    case Field::AI_COUNTER: return body.ai_counter;
    case Field::ANIM_PHASE: return body.anim_phase;
    case Field::HURT: return (body.interact & SpriteBody::IF_HURT) ? 1 : 0;
    case Field::CENTRE_X: return body.centre_x;
    case Field::CENTRE_Y: return body.centre_y;
    // (API 11) CombatFlags' CF_INVINCIBLE (BEHAVIOUR_PARAM is the script's: EngineWorld::Read)
    case Field::INVULNERABLE: return (body.combat_flags & SpriteBody::CF_INVINCIBLE) ? 1 : 0;
    // (API 13, CB9) HitBoxZEnd, CombatFlags' CF_ALT_ANIM_BANK (FRAME_DIRTY is the entity's: Read)
    case Field::Z_END: return body.box.z_end;
    case Field::ALT_ANIM_BANK: return (body.combat_flags & SpriteBody::CF_ALT_ANIM_BANK) ? 1 : 0;
    // The condition handlers' reads of CurrentHealth's high byte (cmpi.b #$FF: the invincible
    // health GetEnemyStats gives); the feature is checked before (World::Available)
    case Field::INVINCIBLE: return (body.health >> 8) == 0xFF ? 1 : 0;
    case Field::HEALTH: return body.health >> 8;
    // (API 14, CB12A) FallRate's byte
    case Field::FALL_RATE: return body.fall_rate;
    case Field::LAYOUT_DIRTY: return body.layout_dirty ? 1 : 0; // RenderFlags' RF_LAYOUT_DIRTY
    case Field::SPRITE_TYPE: return body.sprite_type; // (API 16)
    case Field::HURT_TIMER:
    case Field::SPECIAL_ANIMATION:
    case Field::CHEST_OPENED:
    case Field::BEHAVIOUR_PARAM:
    case Field::ANIM_CTRL: // (CB12A) the entity's (Read: its AC_FRAME_DIRTY is the entity's)
    case Field::BEHAVIOUR_COMMAND:
    case Field::FRAME_DIRTY:
    case Field::ANIMATION:
    case Field::ANIMATION_FRAME:
    case Field::REPEAT_WORD:
    case Field::TILE_SOURCE: // (CB12B) the entity's (Read)
    case Field::HFLIP:
    case Field::ANIM_FLAGS: // (API 16) the player's look's, the entity's (Read)
    case Field::COUNT_:
        break;
    }
    throw world::Unsupported{world::GetField(field).needs};
}

void EngineWorld::PastTheRoom(int body, const char* what) const
{
    if (!parts.context)
    {
        return; // outside a tick: the Lua API never names one
    }
    EntityBehaviours::Context& c = *parts.context;
    c.Log(c.program.Describe(c.state.ptr) + " " + what + " entity " + std::to_string(body) + ", past the room's " +
              std::to_string(EntityCount()) + " entities: " +
              (std::string(what) == "reads" ? "a cleared slot (zero fields, standing on nothing)" : "nothing changes") +
              " (first: " + c.Name() + ")",
          std::string("past the room ") + what + " " + std::to_string(c.state.ptr) + " " + std::to_string(body));
}

int64_t EngineWorld::Read(int body, world::Field field) const
{
    if (body >= 0 && body >= EntityCount())
    {
        // World::Read: a slot past the room's entities reads as a cleared slot. (The game's table
        // has 15: past a room's own, ClearSpriteTable's zeros, and its list's end marker.)
        PastTheRoom(body, "reads");
        if (field == world::Field::CHEST_OPENED)
        {
            return State().chests.IsSet(0) ? 1 : 0; // its ChestIndex 0's bit
        }
        if (field == world::Field::BEHAVIOUR_PARAM || field == world::Field::BEHAVIOUR_COMMAND)
        {
            return 0; // a cleared slot's BehavParam and BehavCmd
        }
        return ReadBody(SpriteBody{}, field, 0);
    }
    const std::size_t index = Index(body);
    const EntityBehaviours::Session& session = parts.owner.GetSession();
    if (body == world::PLAYER && session.player_damage && session.state &&
        (field == world::Field::HURT_TIMER || field == world::Field::SPECIAL_ANIMATION))
    {
        // g_PlayerHurtTimer, g_PlayerAnimation: the state's (ProcessPlayerDamage's)
        const GameState::Transient::Combat& combat = session.state->transient.combat;
        return field == world::Field::HURT_TIMER ? combat.hurt_timer : combat.special_animation;
    }
    if (uint8_t PlayerLook::*byte = LookByte(field); byte && body == world::PLAYER && (session.player || session.state))
    {
        // (API 16) The player's appearance (AnimCtrl with its AC_FRAME_DIRTY)
        return Look().*byte;
    }
    if (field == world::Field::ANIM_FLAGS && body != world::PLAYER)
    {
        // (API 16) AnimFlags: the entities' (RoomEntities::Entity::animation_flags)
        const EntityBehaviours::PoseHooks& hooks = parts.owner.GetPoseHooks();
        if (!hooks.anim_flags)
        {
            throw world::Unsupported{world::LUA_STATE};
        }
        return hooks.anim_flags(index - 1);
    }
    if (field == world::Field::CHEST_OPENED)
    {
        // CheckIfChestOpened (j_CheckIfChestOpened): the bit of g_ChestOpenFlags its ChestIndex
        // (AIState) names, whatever the sprite is
        return State().chests.IsSet(parts.bodies[index].ai_state) ? 1 : 0;
    }
    if ((world::GetField(field).needs & world::HEALTH) && !session.enemy_damage)
    {
        // CurrentHealth: an enemy's is the enemy damage's to keep (CB7)
        throw world::Unsupported{world::HEALTH};
    }
    if (field == world::Field::BEHAVIOUR_PARAM)
    {
        // (API 11) BehavParam: the byte after its script's command (BehaviourState::param), which
        // its commands count down in place
        return parts.owner.GetEntities()[index - 1].state.param;
    }
    if (field == world::Field::FRAME_DIRTY && body != world::PLAYER)
    {
        // (API 13, CB9) AnimCtrl's AC_FRAME_DIRTY as the AI reads it (Entity::ai_frame_dirty)
        return parts.owner.GetEntities()[index - 1].ai_frame_dirty ? 1 : 0;
    }
    if (field == world::Field::BEHAVIOUR_COMMAND)
    {
        // (API 11) BehavCmd: its script's current command (BehaviourState::cmd), 0 once it has stopped
        return parts.owner.GetEntities()[index - 1].state.cmd;
    }
    if (body != world::PLAYER && (field == world::Field::ANIMATION || field == world::Field::ANIMATION_FRAME ||
                                  field == world::Field::ANIM_CTRL || field == world::Field::REPEAT_WORD))
    {
        // (API 14, CB12A) AnimationIndex and AnimationFrame as the AI wrote them this frame, or as the
        // last frame's draw left them; AnimCtrl with its AC_FRAME_DIRTY as the AI reads it; RepeatPtr's
        // high word as the AI wrote it
        const EntityBehaviours::Entity& entity = parts.owner.GetEntities()[index - 1];
        if (field == world::Field::REPEAT_WORD)
        {
            return entity.ai_repeat_word;
        }
        if (field == world::Field::ANIM_CTRL)
        {
            return (parts.bodies[index].anim_ctrl & 0x7F) | (entity.ai_frame_dirty ? 0x80 : 0);
        }
        const EntityBehaviours::AiPose pose = AiPoseOf(index - 1);
        return field == world::Field::ANIMATION ? pose.animation : pose.frame;
    }
    if (body != world::PLAYER && (field == world::Field::TILE_SOURCE || field == world::Field::HFLIP))
    {
        // (API 14, CB12B) TileSource: its line and tiles (EntityBehaviours::AiTileSource), its
        // TS_HFLIP the pose's as the AI sees it
        const bool hflip = AiPoseOf(index - 1).hflip;
        if (field == world::Field::HFLIP)
        {
            return hflip ? 1 : 0;
        }
        return parts.owner.AiTileSource(index - 1) | (hflip ? 0x0800 : 0);
    }
    const uint16_t type = body == world::PLAYER ? 0 : parts.owner.GetEntities()[index - 1].type;
    return ReadBody(parts.bodies[index], field, type);
}

void EngineWorld::Write(int body, world::Field field, int64_t value)
{
    if (body >= 0 && body >= EntityCount())
    {
        PastTheRoom(body, "writes");
        return;
    }
    const std::size_t index = Index(body);
    if (body == world::PLAYER && WritePlayer(field, value))
    {
        return;
    }
    Journal().Body(parts.bodies, index);
    SpriteBody& target = parts.bodies[index];
    const auto bit = [](uint8_t& byte, uint8_t mask, int64_t set) {
        byte = set ? static_cast<uint8_t>(byte | mask) : static_cast<uint8_t>(byte & ~mask);
    };
    switch (field)
    {
    case world::Field::HOSTILE:
    {
        // EB_MakeHostile / EB_MakeNonHostile's (BehaviourCommands.cpp): InteractFlags and the
        // entity's InitInteractFlags, and becoming hostile its type's enemy stats
        EntityBehaviours::Entity& entity = parts.owner.GetEntity(index - 1);
        Journal().Byte(entity.spawn.interact);
        const EntityBehaviours::Data& data = parts.owner.GetData();
        SetHostile(target, entity.spawn.interact, data.types.get(), entity.type, data.rules.get(), value != 0);
        return;
    }
    case world::Field::FACING:
        // As EB_FlashSpin turns one (RotationAndSize's top bits), its pose for the facing drawn and
        // RF_LAYOUT_DIRTY set (spritebehaviours.asm:2310, and RefreshSpriteFacing's :484-485): the
        // frame's LoadSprites lists it even culled or hidden (the body's own, journaled above)
        target.facing = static_cast<uint8_t>((target.facing & ~SpriteBody::FACING_MASK) | ((value & 3) << 6));
        if (index > 0)
        {
            EntityBehaviours::Entity& entity = parts.owner.GetEntity(index - 1);
            Journal().Bool(entity.state.rotation_pose);
            entity.state.rotation_pose = true;
            target.layout_dirty = true;
        }
        return;
    case world::Field::SPEED:
        target.speed = static_cast<uint8_t>(value);
        return;
    case world::Field::LIFTABLE:
        bit(target.interact, SpriteBody::IF_LIFTABLE, value);
        return;
    case world::Field::NO_ROTATE:
        bit(target.interact, SpriteBody::IF_NO_ROTATE, value);
        return;
    case world::Field::FRICTIONLESS:
        bit(target.interact, SpriteBody::IF_FRICTIONLESS, value);
        return;
    case world::Field::NO_DRAW:
        bit(target.interact, SpriteBody::IF_NO_DRAW, value);
        return;
    case world::Field::GRAVITY:
        // EB_EnableGravity / EB_DisableGravity's bit (spritebehaviours.asm:1744-1750)
        target.fall_rate = value ? static_cast<uint8_t>(target.fall_rate & ~SpriteBody::FALL_RATE_NO_GRAVITY)
                                 : static_cast<uint8_t>(target.fall_rate | SpriteBody::FALL_RATE_NO_GRAVITY);
        return;
    case world::Field::NOT_SOLID:
        target.state_flags = value ? static_cast<uint8_t>(target.state_flags | body_fields::STATE_NOT_SOLID)
                                   : static_cast<uint8_t>(target.state_flags & ~body_fields::STATE_NOT_SOLID);
        return;
    case world::Field::WALK_BACKWARDS:
        target.combat_flags = value ? static_cast<uint8_t>(target.combat_flags | SpriteBody::CF_WALK_BACKWARDS)
                                    : static_cast<uint8_t>(target.combat_flags & ~SpriteBody::CF_WALK_BACKWARDS);
        return;
    // (API 10) The enemy AI's: QueuedAction (move.w #ACT_ATTACK1,QueuedAction(a5)), AIState,
    // AICounter, AnimPhase, and InteractFlags' IF_HURT (bclr #IF_HURT)
    case world::Field::ACTION:
        target.action = static_cast<uint16_t>(value);
        return;
    case world::Field::AI_STATE:
        target.ai_state = static_cast<uint8_t>(value);
        return;
    case world::Field::AI_COUNTER:
        target.ai_counter = static_cast<uint8_t>(value);
        return;
    case world::Field::ANIM_PHASE:
        target.anim_phase = static_cast<uint8_t>(value);
        return;
    case world::Field::HURT:
        bit(target.interact, SpriteBody::IF_HURT, value);
        return;
    // (API 11) CombatFlags' CF_INVINCIBLE (bset / bclr #CF_INVINCIBLE,CombatFlags(a5))
    case world::Field::INVULNERABLE:
        bit(target.combat_flags, SpriteBody::CF_INVINCIBLE, value);
        return;
    // (API 11) PrevAction (move.w #$FFFF,PrevAction(a5): the pose reset next frame; a stance's forced
    // frame), which UpdateFrames reads before it takes the frame's action (RoomEntities::OnTick)
    case world::Field::PREVIOUS_ACTION:
        target.prev_action = static_cast<uint16_t>(value);
        return;
    // (API 13, CB9) An ambusher's and a mimic's: Z and HitBoxZEnd (move.w ...,Z(a5) /
    // HitBoxZEnd(a5)), and CombatFlags' CF_ALT_ANIM_BANK (bset / bclr #CF_ALT_ANIM_BANK). The
    // player's are the player's own (WritePlayer)
    case world::Field::Z:
        if (body == world::PLAYER)
        {
            break;
        }
        target.box.z = static_cast<uint16_t>(value);
        return;
    case world::Field::Z_END:
        if (body == world::PLAYER)
        {
            break;
        }
        target.box.z_end = static_cast<uint16_t>(value);
        return;
    case world::Field::ALT_ANIM_BANK:
        bit(target.combat_flags, SpriteBody::CF_ALT_ANIM_BANK, value);
        return;
    // (API 14, CB12A) The bosses': FallRate's byte (Zak's bset #8: bit 0); AnimCtrl (Mir's clr.b and
    // move.b #$01: its low bits the body's, its AC_FRAME_DIRTY the entity's mark, the pose reset at
    // the frame's update or not); AnimationIndex and AnimationFrame (Mir's cast pose, the frame's
    // draw taking them: TakeAiPose); RepeatPtr's high word (Zak's commit height)
    case world::Field::FALL_RATE:
        target.fall_rate = static_cast<uint8_t>(value);
        return;
    case world::Field::LAYOUT_DIRTY:
        target.layout_dirty = value != 0;
        return;
    case world::Field::ANIM_CTRL:
    {
        target.anim_ctrl = static_cast<uint8_t>(value & 0x7F);
        EntityBehaviours::Entity& entity = parts.owner.GetEntity(index - 1);
        Journal().Bool(entity.ai_frame_dirty);
        Journal().Bool(entity.state.refresh_pose);
        entity.ai_frame_dirty = (value & 0x80) != 0;
        entity.state.refresh_pose = (value & 0x80) != 0;
        return;
    }
    // (API 16) AnimFlags, as a cutscene's set: {anim_flags} writes them (RoomEntities::SetAnimationFlags:
    // the idle cycle with them)
    case world::Field::ANIM_FLAGS:
    {
        const EntityBehaviours::PoseHooks& hooks = parts.owner.GetPoseHooks();
        if (!hooks.anim_flags || !hooks.set_anim_flags)
        {
            throw world::Unsupported{world::LUA_STATE};
        }
        // (Keyed by the entity's type, which no other undo is)
        Journal().Undo(&parts.owner.GetEntity(index - 1).type, [set = hooks.set_anim_flags, entity = index - 1, was = hooks.anim_flags(index - 1)] {
            set(entity, was);
        });
        hooks.set_anim_flags(index - 1, static_cast<uint8_t>(value));
        return;
    }
    case world::Field::ANIMATION:
    case world::Field::ANIMATION_FRAME:
    {
        EntityBehaviours::AiPose pose = AiPoseOf(index - 1);
        (field == world::Field::ANIMATION ? pose.animation : pose.frame) = static_cast<uint16_t>(value);
        SetAiPose(index - 1, pose);
        return;
    }
    case world::Field::REPEAT_WORD:
        Journal().U16(parts.owner.GetEntity(index - 1).ai_repeat_word);
        parts.owner.GetEntity(index - 1).ai_repeat_word = static_cast<uint16_t>(value);
        return;
    // (API 14, CB12B) TileSource (its line to the room's lists, its TS_HFLIP the pose's) and TS_HFLIP
    // alone (Gola's swoop)
    case world::Field::TILE_SOURCE:
    case world::Field::HFLIP:
    {
        EntityBehaviours::AiPose pose = AiPoseOf(index - 1);
        if (field == world::Field::TILE_SOURCE)
        {
            parts.owner.AiSetTileSource(index - 1, static_cast<uint16_t>(value));
            pose.hflip = (value & 0x0800) != 0;
        }
        else
        {
            pose.hflip = value != 0;
        }
        SetAiPose(index - 1, pose);
        return;
    }
    default:
        break;
    }
    throw std::invalid_argument(std::string(world::GetField(field).name) + " can't be written");
}

bool EngineWorld::WritePlayer(world::Field field, int64_t value)
{
    // (API 13, CB9) The drains' writes with the player's struct in a5 (lea Player_X,a5): the hurt
    // timer (g_PlayerHurtTimer, move.b #$01), and their tails' IF_HURT and IF_NO_DRAW (the state's:
    // ProcessPlayerDamage's, which the frame's SyncPlayerCombat gives the player), AnimPhase (the
    // player's animation's count) and AIState (no player code reads it: the body's byte)
    const EntityBehaviours::Session& session = parts.owner.GetSession();
    if (uint8_t PlayerLook::*byte = LookByte(field))
    {
        // (API 16) Their appearance, a byte at a time, as the cutscenes write it
        if (!session.state)
        {
            throw world::Unsupported{world::LUA_STATE};
        }
        PlayerLook look = Look();
        look.*byte = static_cast<uint8_t>(value);
        SetLook(look);
        return true;
    }
    const bool combat = session.player_damage && session.state;
    switch (field)
    {
    case world::Field::HURT_TIMER:
    case world::Field::HURT:
    case world::Field::NO_DRAW:
    {
        if (!combat)
        {
            throw world::Unsupported{world::PLAYER_STATUS};
        }
        GameState::Transient::Combat& c = session.state->transient.combat;
        Journal().Undo(&c, [&c, was = c] { c = was; });
        if (field == world::Field::HURT_TIMER)
        {
            c.hurt_timer = static_cast<uint8_t>(value);
            return true;
        }
        Journal().Body(parts.bodies, 0);
        const uint8_t mask = field == world::Field::HURT ? SpriteBody::IF_HURT : SpriteBody::IF_NO_DRAW;
        (field == world::Field::HURT ? c.hurt : c.no_draw) = value != 0;
        parts.bodies[0].interact = value ? static_cast<uint8_t>(parts.bodies[0].interact | mask)
                                         : static_cast<uint8_t>(parts.bodies[0].interact & ~mask);
        return true;
    }
    case world::Field::ANIM_PHASE:
        Journal().Body(parts.bodies, 0);
        parts.bodies[0].anim_phase = static_cast<uint8_t>(value);
        if (PlayerControl* player = session.player)
        {
            Journal().Undo(player, player->SaveAnimPhase());
            player->SetAnimPhase(static_cast<uint8_t>(value));
        }
        return true;
    case world::Field::AI_STATE:
        Journal().Body(parts.bodies, 0);
        parts.bodies[0].ai_state = static_cast<uint8_t>(value);
        return true;
    default:
        return false;
    }
}

void EngineWorld::Hide(int body)
{
    if (body >= 0 && body >= EntityCount())
    {
        PastTheRoom(body, "hides");
        return;
    }
    const std::size_t index = Index(body);
    if (index == 0)
    {
        throw std::invalid_argument("the player can't be hidden");
    }
    Journal().Body(parts.bodies, index);
    HideSprite(parts.bodies[index]);
}

uint32_t EngineWorld::FlagCount() const
{
    return static_cast<uint32_t>(State().flags.Count());
}

bool EngineWorld::Flag(uint32_t id) const
{
    return State().flags.IsSet(static_cast<uint16_t>(id));
}

void EngineWorld::SetFlag(uint32_t id, bool set)
{
    FlagSet& flags = State().flags;
    Journal().Flag(flags, static_cast<uint16_t>(id));
    flags.Set(static_cast<uint16_t>(id), set);
}

uint32_t EngineWorld::ItemLimit() const
{
    return static_cast<uint32_t>(State().inventory.Count());
}

int EngineWorld::ItemCount(uint16_t item) const
{
    return std::max(State().inventory.Quantity(item), 0);
}

bool EngineWorld::ItemCarried(uint16_t item) const
{
    return State().inventory.HasCarried(item);
}

int64_t EngineWorld::Read(world::Story story) const
{
    switch (story)
    {
    case world::Story::GOLD: return State().gold;
    case world::Story::HEALTH: return State().health;
    case world::Story::MAX_HEALTH: return State().max_health;
    case world::Story::PLAYBACK:
        // g_ControllerPlayback (buttons << 8 | timer)
        if (!parts.owner.GetSession().playback)
        {
            throw world::Unsupported{world::PLAYBACK};
        }
        return parts.owner.GetSession().playback->Word();
    case world::Story::STATUS: return State().status;
    case world::Story::PLAY_FRAMES: return State().play_frames;
    case world::Story::SWORD_CHARGE: return State().transient.sword_charge;
    case world::Story::ROOM_SERIAL: return parts.owner.GetSession().room_serial;
    case world::Story::ORIGINAL_ROOM: return State().original_room;
    case world::Story::MUSIC: return parts.owner.GetSession().music;
    case world::Story::DEFENCE:
        if (!parts.owner.GetSession().player_damage)
        {
            throw world::Unsupported{world::PLAYER_STATUS};
        }
        return parts.owner.GetSession().defence;
    case world::Story::PARALYSIS_TIMER:
    case world::Story::POISON_HITS_LEFT:
        if (!parts.owner.GetSession().status_rules)
        {
            throw world::Unsupported{world::PLAYER_STATUS};
        }
        return story == world::Story::PARALYSIS_TIMER ? State().transient.combat.paralysis_timer : State().transient.combat.poison_hits_left;
    case world::Story::ROOM: break;
    }
    return parts.owner.GetSession().room;
}

std::optional<int64_t> EngineWorld::Value(world::Lifetime lifetime, std::string_view key) const
{
    if (!parts.owner.GetSession().state)
    {
        throw world::Unsupported{world::MEMORY};
    }
    const GameState::Values& values = DeclaredValues(State(), lifetime);
    const auto found = values.find(key);
    return found == values.end() ? std::nullopt : std::optional<int64_t>(found->second);
}

void EngineWorld::SetValue(world::Lifetime lifetime, std::string_view key, int64_t value)
{
    if (!parts.owner.GetSession().state)
    {
        throw world::Unsupported{world::MEMORY};
    }
    GameState& state = State();
    Journal().Value(state, lifetime, key);
    DeclaredValues(state, lifetime).insert_or_assign(std::string(key), value);
}

void EngineWorld::Sound(uint8_t id)
{
    parts.sounds.push_back(id);
}

int EngineWorld::Random(int range)
{
    return parts.random.Next(range);
}

std::string EngineWorld::Describe(int body) const
{
    if (body == world::PLAYER)
    {
        return "player";
    }
    std::string text = "Entity " + std::to_string(body);
    if (body >= 0 && body < EntityCount())
    {
        const uint16_t type = parts.owner.GetEntities()[static_cast<std::size_t>(body)].type;
        const auto& types = parts.owner.GetData().types;
        const auto found = types ? types->find(type) : EntityTypes::const_iterator{};
        text += types && found != types->end() ? " (" + found->second.name + ")" : " (type " + std::to_string(type) + ")";
    }
    return text;
}

std::size_t EngineWorld::Mark()
{
    marks.push_back(Journal().Here(parts.sounds, parts.random));
    return marks.size() - 1;
}

void EngineWorld::RollBack(std::size_t mark)
{
    Journal().RollBack(marks.at(mark), parts.bodies, parts.sounds, parts.random);
    marks.resize(mark);
}

void EngineWorld::Write(world::Story story, int64_t value)
{
    if (story == world::Story::PLAYBACK)
    {
        // The cutscenes' raw word (move.w #$FE, clr.w): the offset kept
        ControllerPlayback& playback = Playback();
        Journal().Playback(playback);
        playback.SetWord(static_cast<uint16_t>(value), ControllerPlayback::Owner{ControllerPlayback::Owner::Kind::LUA});
        return;
    }
    GameState& state = State();
    Journal().Story(state);
    switch (story)
    {
    case world::Story::GOLD:
        state.gold = static_cast<uint16_t>(value);
        return;
    case world::Story::HEALTH:
        state.health = static_cast<uint16_t>(value);
        return;
    case world::Story::MAX_HEALTH:
        state.max_health = static_cast<uint16_t>(value);
        return;
    case world::Story::STATUS:
        state.status = static_cast<uint8_t>(value);
        return;
    default:
        break;
    }
    throw std::invalid_argument("that part of the story can't be written");
}

ControllerPlayback& EngineWorld::Playback() const
{
    ControllerPlayback* playback = parts.owner.GetSession().playback;
    if (!playback)
    {
        throw world::Unsupported{world::PLAYBACK};
    }
    return *playback;
}

world::World::FridayView EngineWorld::ReadFriday() const
{
    const GameState::Transient::Friday& friday = State().transient.friday;
    return {friday.current, friday.next, friday.framecount, friday.x, friday.y, friday::StateName(friday.current)};
}

world::World::PlaybackView EngineWorld::ReadPlayback() const
{
    using Kind = ControllerPlayback::Owner::Kind;
    const ControllerPlayback& playback = Playback();
    PlaybackView view;
    view.offset = playback.Offset();
    view.sequence = playback.Sequence() ? static_cast<int64_t>(*playback.Sequence()) : -1;
    view.step = static_cast<int64_t>(playback.Step());
    const ControllerPlayback::Owner& owner = playback.GetOwner();
    switch (owner.kind)
    {
    case Kind::NONE: view.owner = "none"; break;
    case Kind::DOOR: view.owner = "door"; break;
    case Kind::ICE: view.owner = "ice"; break;
    case Kind::BEHAVIOUR: view.owner = "behaviour:" + std::to_string(owner.slot); break;
    case Kind::CSA: view.owner = "cutscene"; break;
    case Kind::RECOIL: view.owner = "recoil"; break;
    case Kind::DEATH: view.owner = "death"; break;
    case Kind::STUN: view.owner = "stun"; break;
    case Kind::ROOM: view.owner = "room"; break;
    case Kind::LUA: view.owner = "lua"; break;
    case Kind::SCENARIO: view.owner = "scenario"; break;
    case Kind::DEBUG: view.owner = "debug"; break;
    case Kind::GUARD: view.owner = "guard"; break;
    }
    return view;
}

std::vector<std::vector<world::World::PlaybackStep>> EngineWorld::PlaybackSequences() const
{
    const InputPlaybackRules* rules = Playback().GetRules();
    std::vector<std::vector<PlaybackStep>> sequences;
    if (rules)
    {
        for (const InputPlaybackRules::Sequence& sequence : rules->sequences)
        {
            std::vector<PlaybackStep>& steps = sequences.emplace_back();
            for (const InputPlaybackRules::Step& step : sequence.steps)
            {
                steps.push_back(PlaybackStep{step.buttons, step.timer});
            }
        }
    }
    return sequences;
}

void EngineWorld::PlayInput(uint32_t sequence)
{
    // EB_PlaybackInput's PlaybackInput, by Lua: from the next frame's ProcessControlScript
    ControllerPlayback& playback = Playback();
    Journal().Playback(playback);
    playback.Start(sequence, ControllerPlayback::Owner{ControllerPlayback::Owner::Kind::LUA});
}

void EngineWorld::LockPlayerInput()
{
    // EB_LockPlayerInput's: PlaybackInput of the lock's sequence (uses.lock: its hold, the offset
    // just past its step), and clr.w Player_Action (the player's and its body's)
    ControllerPlayback& playback = Playback();
    if (!playback.GetRules())
    {
        throw world::Unsupported{world::PLAYBACK};
    }
    Journal().Playback(playback);
    playback.Start(playback.GetRules()->lock, ControllerPlayback::Owner{ControllerPlayback::Owner::Kind::LUA});
    if (PlayerControl* player = parts.owner.GetSession().player)
    {
        Journal().U16(player->Action());
        player->Action() = 0;
    }
    if (!parts.bodies.empty())
    {
        Journal().Body(parts.bodies, 0);
        parts.bodies[0].action = 0;
    }
}

void EngineWorld::QueueHit(uint16_t strength, std::optional<uint8_t> direction)
{
    // As the game's sources write it: move.b #code,(g_PlayerPendingHit); move.w strength,
    // (Player_AttackStrength). The hit, the player's (with ProcessPlayerDamage running)
    const EntityBehaviours::Session& session = parts.owner.GetSession();
    if (!session.player_damage || !session.hit)
    {
        throw world::Unsupported{world::PLAYER_STATUS};
    }
    PendingHit& hit = *session.hit;
    Journal().Undo(&hit, [&hit, was = hit] { hit = was; });
    hit.pending = true;
    hit.code = direction ? static_cast<uint8_t>(0x40 | (*direction & 3)) : uint8_t{0x80};
    hit.strength = strength;
    hit.attacker = -1;
}

bool EngineWorld::PlayerInRange(int body, uint16_t x, uint16_t y, uint16_t ahead, uint16_t behind, uint16_t side) const
{
    // CheckPlayerInRange (enemyaicommon.asm:183-271): the slot's facing, the player's centre
    const std::size_t index = Index(body);
    const SpriteBody& player = parts.bodies.at(0);
    return enemy_ai::PlayerInRange(parts.bodies[index].facing, x, y, ahead, behind, side, player.centre_x, player.centre_y);
}

bool EngineWorld::TryHitPlayer(int body, uint16_t reach, uint16_t behind, uint16_t side)
{
    // TryHitPlayer (enemyaicommon.asm:48-56): the attack box against the player's hitbox; a hit
    // queues g_PlayerPendingHit ($40 | facing) and Player_AttackStrength (its AttackStrength), as a
    // hostile's step into the player does (PendingHit: ProcessPlayerDamage takes it, with the damage
    // on; without, it is dropped as a step's is), journalled
    RefuseWhileObserving("try_hit_player");
    const std::size_t index = Index(body);
    const SpriteBody& self = parts.bodies[index];
    const SpriteBody& player = parts.bodies.at(0);
    const enemy_ai::AttackBox attack{self.facing, self.centre_x, self.centre_y, self.box.z, self.box.z_end};
    const enemy_ai::PlayerBox target{player.box.x_start, player.box.x_end, player.box.y_start,
                                     player.box.y_end,   player.box.z,     player.box.z_end};
    const std::optional<uint8_t> code = enemy_ai::AttackHits(attack, target, reach, behind, side);
    if (!code)
    {
        return false;
    }
    PendingHit* hit = parts.context ? &parts.context->hit : parts.owner.GetSession().hit;
    if (!hit)
    {
        throw world::Unsupported{world::PLAYER_STATUS};
    }
    Journal().Undo(hit, [hit, was = *hit] { *hit = was; });
    hit->pending = true;
    hit->code = *code;
    hit->strength = self.attack_strength;
    hit->attacker = static_cast<int>(index);
    return true;
}

void EngineWorld::LoadBehaviour(int body, uint16_t index)
{
    // move.w #n,BehaviourLUTIndex(a5); bsr j_j_LoadSpriteBehaviour
    RefuseWhileObserving("load_behaviour");
    if (body == world::PLAYER)
    {
        // (API 13, CB9) A drain's tail with the player's struct in a5: the player's BehaviourLUTPtr,
        // BehavCmd and BehavParam, which no player code reads (the engine keeps none for them)
        parts.owner.LogOnce("A drain loads behaviour " + std::to_string(index) +
                                " into the player's struct (its tail with a5 = Player_X): the player has no script, nothing changes",
                            "player load behaviour");
        return;
    }
    if (body < 0 || body >= EntityCount())
    {
        throw std::invalid_argument("load_behaviour is an entity's");
    }
    parts.owner.AiLoadBehaviour(static_cast<std::size_t>(body), index);
}

bool EngineWorld::PositionValid(int body) const
{
    // jsr j_ValidateSpritePosition: the carry clear
    if (body == world::PLAYER || body < 0 || body >= EntityCount())
    {
        throw std::invalid_argument("position_valid is an entity's");
    }
    return parts.owner.AiPositionValid(static_cast<std::size_t>(body));
}

void EngineWorld::MoveOffscreen(int body)
{
    // bsr MoveSpriteOffscreen (enemyaicommon.asm:9-16)
    RefuseWhileObserving("move_offscreen");
    if (body == world::PLAYER || body < 0 || body >= EntityCount())
    {
        throw std::invalid_argument("move_offscreen is an entity's");
    }
    const std::size_t index = Index(body);
    Journal().Body(parts.bodies, index);
    MoveSpriteOffscreen(parts.bodies[index]);
}

uint16_t EngineWorld::RemoveHealth(uint16_t amount)
{
    // RemoveHealth on the player (playerstats.asm:105-116: sub.w d0,CurrentHealth(a5); bcc; clr.w),
    // the state's health; with the player's damage off none is taken (as ProcessPlayerDamage takes
    // none then)
    const EntityBehaviours::Session& session = parts.owner.GetSession();
    if (!session.player_damage || !session.state)
    {
        throw world::Unsupported{world::PLAYER_STATUS};
    }
    GameState& state = *session.state;
    if (session.player_damage_off)
    {
        parts.owner.LogOnce("An enemy drains the player's health, which isn't taken: the player's damage is off",
                            "remove health off");
        return state.health;
    }
    Journal().Undo(&state.health, [&health = state.health, was = state.health] { health = was; });
    GameRules::RemoveHealth(state, amount);
    return state.health;
}

namespace
{
    std::size_t AiEntity(int body, int count, const char* method)
    {
        if (body == world::PLAYER || body < 0 || body >= count)
        {
            throw std::invalid_argument(std::string(method) + " is an entity's");
        }
        return static_cast<std::size_t>(body);
    }
}

bool EngineWorld::SpawnProjectile(int body, uint8_t kind, uint16_t strength)
{
    // jsr SpawnSmallProjectile (projectilespawn.asm): the carry clear
    RefuseWhileObserving("spawn_projectile");
    return parts.owner.AiSpawnProjectile(AiEntity(body, EntityCount(), "spawn_projectile"), kind, strength);
}

bool EngineWorld::TeleportBesidePlayer(int body, uint16_t height)
{
    // bsr TeleportBesidePlayer (enemyteleport.asm): the carry set
    RefuseWhileObserving("teleport_beside_player");
    return parts.owner.AiTeleportBesidePlayer(AiEntity(body, EntityCount(), "teleport_beside_player"), height);
}

void EngineWorld::SetPosition(int body, uint16_t x, uint16_t y)
{
    // move.b X/SubX, Y/SubY (a word cell * 16 + sub): the cell bytes as CalcSpriteHitbox reads
    // them (ext.w: signed), the sub-cell in the centre's low bits (the engine's SubX, SubY) until
    // the hitbox is worked out again. The X byte says what the slot is from here on (a re-tuned
    // teleport past the map's edge ends the sprite list there; a write over an end reopens it)
    const std::size_t index = Index(static_cast<int>(AiEntity(body, EntityCount(), "set_position")));
    Journal().Body(parts.bodies, index);
    SpriteBody& target = parts.bodies[index];
    SetPlaceByX(target, static_cast<uint8_t>(x >> 4));
    target.cell_x = static_cast<int8_t>((x >> 4) & 0xFF);
    target.cell_y = static_cast<int8_t>((y >> 4) & 0xFF);
    target.centre_x = static_cast<uint16_t>((target.centre_x & ~0x0F) | (x & 0x0F));
    target.centre_y = static_cast<uint16_t>((target.centre_y & ~0x0F) | (y & 0x0F));
}

void EngineWorld::CalcHitbox(int body)
{
    // jsr j_j_CalcSpriteHitbox
    parts.owner.AiCalcHitbox(AiEntity(body, EntityCount(), "calc_hitbox"));
}

void EngineWorld::SetFacingBits(int body, uint8_t facing)
{
    // andi.b #$3F,RotationAndSize(a5); or.b d0,RotationAndSize(a5): no pose (RotateFacingCW's)
    const std::size_t index = Index(static_cast<int>(AiEntity(body, EntityCount(), "set_facing")));
    Journal().Body(parts.bodies, index);
    SpriteBody& target = parts.bodies[index];
    target.facing = static_cast<uint8_t>((target.facing & ~SpriteBody::FACING_MASK) | ((facing & 3) << 6));
}

EntityBehaviours::AiPose EngineWorld::AiPoseOf(std::size_t entity) const
{
    // (CB12A) The AI's pose this frame, else the one the last frame's draw left (RoomSession's hook)
    const EntityBehaviours::Entity& e = parts.owner.GetEntities().at(entity);
    if (e.ai_pose)
    {
        return *e.ai_pose;
    }
    const EntityBehaviours::PoseHooks& hooks = parts.owner.GetPoseHooks();
    if (!hooks.pose)
    {
        throw world::Unsupported{world::ENEMY_AI};
    }
    return hooks.pose(entity);
}

void EngineWorld::SetAiPose(std::size_t entity, const EntityBehaviours::AiPose& pose)
{
    EntityBehaviours::Entity& e = parts.owner.GetEntity(entity);
    Journal().Undo(&e.ai_pose, [&e, was = e.ai_pose] { e.ai_pose = was; });
    e.ai_pose = pose;
}

void EngineWorld::RotationPose(int body, uint8_t way)
{
    // (CB12A) jsr j_SetSpriteRotationAnimFlags with a1 = a5 and d1 the way: the pose (the frame's draw
    // takes it), IF_NO_ROTATE as the AI has it now; the ambush pose sets AIState $10 and CombatFlags
    // $40 too (_initAmbush)
    const std::size_t index = Index(static_cast<int>(AiEntity(body, EntityCount(), "rotation_pose")));
    const EntityBehaviours::PoseHooks& hooks = parts.owner.GetPoseHooks();
    if (!hooks.rotation)
    {
        throw world::Unsupported{world::ENEMY_AI};
    }
    SpriteBody& target = parts.bodies[index];
    const auto [pose, ambush] =
        hooks.rotation(index - 1, static_cast<uint8_t>(way & 3), (target.interact & SpriteBody::IF_NO_ROTATE) != 0, AiPoseOf(index - 1));
    SetAiPose(index - 1, pose);
    if (ambush)
    {
        Journal().Body(parts.bodies, index);
        target.ai_state = 0x10;
        target.combat_flags = SpriteBody::CF_ALT_ANIM_BANK;
    }
}

void EngineWorld::SwapAppearance(int a, int b)
{
    // (API 16) jsr SwapSpriteAppearance with d0 and d1 the two slots
    const std::size_t first = AiEntity(a, EntityCount(), "swap_appearance");
    const std::size_t second = AiEntity(b, EntityCount(), "swap_appearance");
    const EntityBehaviours::PoseHooks& hooks = parts.owner.GetPoseHooks();
    if (!hooks.swap)
    {
        throw world::Unsupported{world::LUA_STATE};
    }
    if (first == second)
    {
        return;
    }
    // Its undo is the same exchange; what this call writes from here on is journaled afresh, since
    // what it wrote before has moved
    Journal().Fence();
    hooks.swap(first, second);
    Journal().Undo(&hooks.swap, [swap = hooks.swap, first, second] { swap(first, second); });
}

int EngineWorld::SpawnSprite(int body, const SpriteSpawn& spawn)
{
    // (CB12B) _spawnFireball (ifrit.asm, gola.asm): the slot, or the carry
    RefuseWhileObserving("spawn_sprite");
    const std::optional<std::size_t> slot = parts.owner.AiSpawnSprite(AiEntity(body, EntityCount(), "spawn_sprite"), spawn);
    return slot ? static_cast<int>(*slot) : world::NOBODY;
}

int EngineWorld::LastSpawned() const
{
    const std::optional<std::size_t> slot = parts.owner.GetLastSpawned();
    return slot ? static_cast<int>(*slot) : world::NOBODY;
}

void EngineWorld::ScreenShake()
{
    // (CB12B) bsr ScreenShake: its VBlanks' g_RNG steps (addq.w #1 each) now, its frames the
    // session's (the run stops after this entity)
    RefuseWhileObserving("screen_shake");
    parts.random.Add(static_cast<uint16_t>(parts.owner.AiScreenShake()));
}

void EngineWorld::EnemyPlayInput(int body, uint32_t sequence)
{
    // (CB12B) move.b #n,d0; jsr j_PlaybackInput: the stun, from the next frame's ProcessControlScript
    RefuseWhileObserving("play_input");
    const std::size_t entity = AiEntity(body, EntityCount(), "play_input");
    ControllerPlayback& playback = Playback();
    if (sequence >= playback.Count())
    {
        throw world::Refused("PlaybackInput " + std::to_string(sequence) + " is past the playback's sequences");
    }
    Journal().Playback(playback);
    ControllerPlayback::Owner owner{ControllerPlayback::Owner::Kind::STUN};
    owner.slot = static_cast<int>(entity);
    playback.Start(sequence, owner);
}

void EngineWorld::TileSwap(uint16_t swap)
{
    // (CB12B) jsr j_DoTileSwap with d0 = swap: LoadTileSwap's subi.b #8,d0 matched against the
    // entries' byte $E (the trigger << 3): d0 (n + 1) * 8 is trigger n; any other byte matches none
    // (the game hangs there: AiTileSwap refuses it)
    RefuseWhileObserving("tile_swap");
    const auto key = static_cast<uint8_t>(swap - 8);
    if ((key & 7) != 0)
    {
        throw world::Refused("DoTileSwap " + std::to_string(swap) + " names no tile swap (d0 is (trigger + 1) * 8; the game hangs)");
    }
    parts.owner.AiTileSwap(static_cast<uint8_t>(key >> 3));
}

void EngineWorld::WriteCram(uint8_t entry, uint16_t colour)
{
    // (CB12B) The VDP's CRAM, the palettes in RAM as they are
    RefuseWhileObserving("write_cram");
    parts.owner.AiWriteCram(entry, colour);
}

void EngineWorld::LoadPal3Low()
{
    // (CB12B) bsr LoadPal3Low
    RefuseWhileObserving("load_pal3_low");
    parts.owner.AiLoadPal3Low();
}

void EngineWorld::LoadSwordEffect(uint16_t vram, uint8_t item)
{
    // jsr j_LoadMagicSwordEffect with a2 = vram: the tiles there, which the overlays draw
    // ($9880 the burn's, $F180 the sword's hit effect's). (EB fix-up) VRAM is the room's, not the
    // entity's: refused in an observe-only hook, as the CRAM writes are
    RefuseWhileObserving("load_sword_effect");
    const combat::SpawnRules* rules = parts.owner.GetSpawnRules();
    if (!rules)
    {
        throw world::Unsupported{world::ENEMY_AI};
    }
    if (!parts.owner.GetSession().state)
    {
        parts.owner.LogOnce("An enemy loads a sword's effect tiles, which nothing keeps without a game state", "sword effect no state");
        return;
    }
    using Tiles = GameState::Transient::Combat::EffectTiles;
    const Tiles tiles = item == rules->magic_item ? Tiles::MAGIC : item == rules->thunder_item ? Tiles::THUNDER : Tiles::ICE;
    GameState& state = State();
    Journal().Combat(state);
    constexpr uint16_t BURN_TILES = 0x9880;
    constexpr uint16_t HIT_EFFECT_TILES = 0xF180;
    if (vram == BURN_TILES)
    {
        state.transient.combat.effect_tiles.x9880 = tiles;
    }
    else if (vram == HIT_EFFECT_TILES)
    {
        state.transient.combat.effect_tiles.f180 = tiles;
    }
    else
    {
        parts.owner.LogOnce("An enemy loads a sword's effect tiles to VRAM " + std::to_string(vram) +
                                ", which no overlay draws: nothing shows them",
                            "sword effect vram " + std::to_string(vram));
    }
}

void EngineWorld::LoadProjectilePalette(uint8_t entry)
{
    // jsr LoadProjectilePalette (projectilepal1.asm): (EB fix-up) the room's colours, refused in an
    // observe-only hook
    RefuseWhileObserving("load_projectile_palette");
    if (!parts.owner.GetSpawnRules())
    {
        throw world::Unsupported{world::ENEMY_AI};
    }
    parts.owner.AiProjectilePalette(entry);
}

void EngineWorld::OnTick(int body)
{
    AiTick(body, false);
}

bool EngineWorld::OnTickHeld(int body)
{
    return AiTick(body, true);
}

bool EngineWorld::AiTick(int body, bool may_hold)
{
    // bsr j_j_OnTick: the slot's script ticks now (inside the AI's tick)
    RefuseWhileObserving("on_tick");
    if (body == world::PLAYER || body < 0 || body >= EntityCount())
    {
        throw std::invalid_argument("on_tick is an entity's");
    }
    return parts.owner.AiOnTick(static_cast<std::size_t>(body), may_hold);
}

void EngineWorld::ObserveOnly(const char* hook_in)
{
    observing = hook_in;
}

void EngineWorld::RefuseWhileObserving(const char* method) const
{
    if (observing)
    {
        throw world::Refused(std::string("e:") + method + " isn't available in the " + observing +
                             " hook: it observes only (what a script tick does, a tile swap or a cutscene, isn't undone)");
    }
}

bool EngineWorld::Inflict(uint8_t bit)
{
    // AddStatusEffect (playerstats.asm:9-44) on the state, each write journalled. (The session
    // gives the status rules only with the damage rules, RoomSession::LuaSession: without them
    // Lua's inflict is unsupported, as RoomSession::InflictStatus refuses)
    const EntityBehaviours::Session& session = parts.owner.GetSession();
    if (!session.state || !session.status_rules)
    {
        throw world::Unsupported{world::PLAYER_STATUS};
    }
    GameState& state = *session.state;
    GameState::Transient::Combat& combat = state.transient.combat;
    combat::StatusRam ram;
    ram.status = state.status;
    ram.poison_steps = combat.poison_steps;
    ram.poison_hits_left = combat.poison_hits_left;
    ram.paralysis_timer = combat.paralysis_timer;
    ram.paralysis_checks = combat.paralysis_checks;
    ram.ring = state.equipped[GameState::RING].value_or(0);
    std::vector<uint8_t> sounds;
    if (!combat::AddStatusEffect(bit, ram, *session.status_rules, sounds))
    {
        return false;
    }
    Journal().Undo(&combat, [&combat, was = combat] { combat = was; });
    Journal().Undo(&state.status, [&status = state.status, was = state.status] { status = was; });
    state.status = ram.status;
    combat.poison_steps = ram.poison_steps;
    combat.poison_hits_left = ram.poison_hits_left;
    combat.paralysis_timer = ram.paralysis_timer;
    combat.paralysis_checks = ram.paralysis_checks;
    for (const uint8_t sound : sounds)
    {
        Sound(sound);
    }
    return true;
}

void EngineWorld::Faint()
{
    // PlayerDeath (combat.asm:846-855) on the state and the player, each write journalled
    const EntityBehaviours::Session& session = parts.owner.GetSession();
    if (!session.player_damage || !session.hit || !session.state || !session.damage_rules)
    {
        throw world::Unsupported{world::PLAYER_STATUS};
    }
    GameState& state = *session.state;
    GameState::Transient::Combat& combat = state.transient.combat;
    PendingHit& hit = *session.hit;
    Journal().Undo(&combat, [&combat, was = combat] { combat = was; });
    Journal().Undo(&state.status, [&status = state.status, was = state.status] { status = was; });
    Journal().Undo(&hit, [&hit, was = hit] { hit = was; });
    combat::PlayerDamageRam ram;
    ram.special_animation = combat.special_animation;
    ram.hurt_timer = combat.hurt_timer;
    ram.pending_code = hit.pending ? hit.code : uint8_t{0};
    ram.status = state.status;
    combat::PlayerDamageOutcome outcome;
    combat::PlayerDeath(ram, *session.damage_rules, outcome);
    combat.special_animation = ram.special_animation;
    combat.hurt_timer = ram.hurt_timer;
    combat.pending_hit.code = 0;
    hit.pending = false;
    hit.code = 0;
    state.status = ram.status;
    if (session.playback && outcome.playback)
    {
        Journal().Playback(*session.playback);
        session.playback->Start(*outcome.playback, ControllerPlayback::Owner{ControllerPlayback::Owner::Kind::DEATH});
    }
    if (session.player)
    {
        Journal().Undo(session.player, session.player->SaveMovementStatus());
        session.player->ClearMovementStatus();
    }
    for (const uint8_t sound : outcome.sounds)
    {
        Sound(sound);
    }
}

uint32_t EngineWorld::ChestCount() const
{
    return static_cast<uint32_t>(State().chests.Count());
}

bool EngineWorld::Chest(uint32_t id) const
{
    return State().chests.IsSet(static_cast<uint16_t>(id));
}

void EngineWorld::SetChest(uint32_t id, bool set)
{
    FlagSet& chests = State().chests;
    Journal().Flag(chests, static_cast<uint16_t>(id));
    chests.Set(static_cast<uint16_t>(id), set);
}

uint32_t EngineWorld::RoomCount() const
{
    return static_cast<uint32_t>(State().rooms_visited.Count());
}

bool EngineWorld::RoomVisited(uint32_t room) const
{
    return State().rooms_visited.IsSet(static_cast<uint16_t>(room));
}

void EngineWorld::SetRoomVisited(uint32_t room, bool set)
{
    FlagSet& rooms = State().rooms_visited;
    Journal().Flag(rooms, static_cast<uint16_t>(room));
    rooms.Set(static_cast<uint16_t>(room), set);
}

void EngineWorld::GiveItem(uint16_t item)
{
    GameState& state = State();
    Journal().Story(state);
    // As GetItem gives it, but no room's sold flag: a script isn't a shop
    GameRules::GiveItem(state, item, std::nullopt);
}

bool EngineWorld::TakeItem(uint16_t item)
{
    GameState& state = State();
    Journal().Story(state);
    return state.inventory.Consume(item);
}

void EngineWorld::SetItemCount(uint16_t item, int count)
{
    GameState& state = State();
    Journal().Story(state);
    state.inventory.SetQuantity(item, count);
}

std::optional<uint16_t> EngineWorld::Equipped(int slot) const
{
    return State().equipped.at(static_cast<std::size_t>(slot));
}

std::string EngineWorld::TypeName(int type) const
{
    const auto& types = parts.owner.GetData().types;
    if (!types)
    {
        return {};
    }
    const auto found = types->find(static_cast<uint16_t>(type));
    return found != types->end() ? found->second.name : std::string();
}
