#include "EngineWorld.h"

#include "EnemyStats.h"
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
    // Per-entity health, chest indexes, the player's previous action and status, the playback and
    // the attack bits come with the systems that keep them
    return parts.owner.GetSession().state ? world::GAME_STATE | world::MEMORY | world::LUA_STATE : 0u;
}

int EngineWorld::EntityCount() const
{
    // Every room entity that has a body (EntityBehaviours::Run's)
    const std::size_t bodies = parts.bodies.empty() ? 0 : parts.bodies.size() - 1;
    return static_cast<int>(std::min(parts.owner.GetEntities().size(), bodies));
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
    case Field::PREVIOUS_ACTION:
    case Field::HURT_TIMER:
    case Field::SPECIAL_ANIMATION:
    case Field::INVINCIBLE:
    case Field::HEALTH:
    case Field::CHEST_OPENED:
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
        return ReadBody(SpriteBody{}, field, 0);
    }
    const std::size_t index = Index(body);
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
    default:
        break;
    }
    throw std::invalid_argument(std::string(world::GetField(field).name) + " can't be written");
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
    case world::Story::PLAYBACK: throw world::Unsupported{world::PLAYBACK}; // controller playback isn't run yet
    case world::Story::STATUS: return State().status;
    case world::Story::PLAY_FRAMES: return State().play_frames;
    case world::Story::SWORD_CHARGE: return State().transient.sword_charge;
    case world::Story::ROOM_SERIAL: return parts.owner.GetSession().room_serial;
    case world::Story::ORIGINAL_ROOM: return State().original_room;
    case world::Story::MUSIC: return parts.owner.GetSession().music;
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
