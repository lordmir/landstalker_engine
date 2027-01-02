#include "SpawnWorld.h"

#include "EngineWorld.h"
#include "EntityTypes.h"
#include "state/GameState.h"

#include <algorithm>
#include <stdexcept>

namespace RoomAct {

namespace
{
    // The X and Y bytes the game has where the record says parked or ends_list
    constexpr int PARKED_BYTE = 0x7F;
    constexpr int END_BYTE = 0xFF;
    constexpr int END_MARK = 0x80; // the X byte's bit 7
    // StateFlags bit 4 (the archive's not_solid), FallRate bit 7 (no gravity)
    constexpr uint8_t SF_NOT_SOLID = 0x10;
    constexpr int FACING_SHIFT = 6;
    // RotationAndSize: the facing bits, and the size under them
    constexpr uint8_t SIZE_MASK = 0x3F;
    // Dialogue's low byte, SpriteType: what a retype writes of the type
    constexpr uint16_t SPRITE_TYPE_MASK = 0xFF;
}

SpawnWorld::SpawnWorld(const Parts& parts_in)
    : parts(parts_in)
{
}

uint32_t SpawnWorld::Available() const
{
    // The flags (all clear without a state) and items; the playback word if it is kept; for Lua,
    // the story world's declared values and the API's own
    const uint32_t story = parts.story ? parts.story->Available() & (world::MEMORY | world::LUA_STATE) : 0u;
    return world::GAME_STATE | (parts.playback ? world::PLAYBACK : 0u) | story;
}

world::World& SpawnWorld::Story() const
{
    if (!parts.story)
    {
        throw world::Unsupported{world::LUA_STATE};
    }
    return *parts.story;
}

int SpawnWorld::EntityCount() const
{
    return static_cast<int>(parts.records.size());
}

int SpawnWorld::ListLength() const
{
    return EntityCount();
}

SpawnRecord& SpawnWorld::Record(int slot)
{
    if (slot < 0 || slot >= EntityCount())
    {
        throw std::out_of_range("no entity " + std::to_string(slot) + " in " + parts.room_name + "'s " + std::to_string(EntityCount()));
    }
    return parts.records[static_cast<std::size_t>(slot)];
}

const SpawnRecord& SpawnWorld::Record(int slot) const
{
    if (slot < 0 || slot >= EntityCount())
    {
        throw std::out_of_range("no entity " + std::to_string(slot) + " in " + parts.room_name + "'s " + std::to_string(EntityCount()));
    }
    return parts.records[static_cast<std::size_t>(slot)];
}

SpawnRecord& SpawnWorld::Change(int slot)
{
    SpawnRecord& record = Record(slot);
    Undo undo;
    undo.kind = Undo::Kind::RECORD;
    undo.slot = static_cast<std::size_t>(slot);
    undo.record = record;
    journal.push_back(std::move(undo));
    return record;
}

int64_t SpawnWorld::Read(int body, world::Field field) const
{
    if (body == world::PLAYER)
    {
        if (field == world::Field::ANIM_CTRL || field == world::Field::ANIM_FLAGS)
        {
            // (API 16) Not their body's: the session's (PlayerLook)
            return Story().Read(body, field);
        }
        return EngineWorld::ReadBody(parts.player, field, 0);
    }
    if (body >= EntityCount() || body < 0)
    {
        // World::Read: a slot past the room's entities reads as a cleared slot
        return EngineWorld::ReadBody(SpriteBody{}, field, 0);
    }
    const SpawnRecord& r = Record(body);
    // Ending the list, its X byte has bit 7 set: $FF (EndList's $FFFF), or $80 (an item parked at
    // $7F, then centred: RoomEntities::Spawn), its Y the record's
    const int x = r.ends_list ? std::max(r.x, END_MARK) : r.parked != SpriteBody::Parked::NO ? PARKED_BYTE : r.x;
    const int y = !r.ends_list && r.parked == SpriteBody::Parked::XY ? PARKED_BYTE : r.y;
    using world::Field;
    switch (field)
    {
    case Field::X: return x;
    case Field::Y: return y;
    case Field::SUB_X: return r.sub_x;
    case Field::SUB_Y: return r.sub_y;
    case Field::FINE_X: return x * 16 + r.sub_x;
    case Field::FINE_Y: return y * 16 + r.sub_y;
    case Field::Z: return r.z;
    case Field::Z_LOW: return r.z & 0xFF;
    case Field::FACING: return r.facing >> FACING_SHIFT;
    // QueuedAction and PrevAction cleared (loadroomsprites.asm:412-418), SpriteUnderneath $FFFF (:430)
    case Field::ACTION: return 0;
    case Field::PREVIOUS_ACTION: return 0;
    case Field::STANDING_ON: return world::NOBODY;
    case Field::HOSTILE: return (r.interact & SpriteBody::IF_HOSTILE) ? 1 : 0;
    // CurrentHealth's high byte $FF: the same enemy stats' byte as CF_INVINCIBLE (:477-478)
    case Field::INVINCIBLE: return (r.combat & SpriteBody::CF_INVINCIBLE) ? 1 : 0;
    // X:Y $7F7F however written: parked by Y too (FindSpritesUnderneath tests the Y byte)
    case Field::PARKED:
        return r.parked == SpriteBody::Parked::XY || (r.parked == SpriteBody::Parked::X && r.y == PARKED_BYTE) ? world::PARKED_XY
               : r.parked == SpriteBody::Parked::X                                                          ? world::PARKED_X
                                                                                                            : world::PARKED_NO;
    case Field::GRAVITY: return (r.fall_rate & SpriteBody::FALL_RATE_NO_GRAVITY) ? 0 : 1;
    case Field::NOT_SOLID: return (r.state_flags & SF_NOT_SOLID) ? 1 : 0;
    case Field::TYPE: return r.type;
    case Field::SIZE: return r.size;
    case Field::HEIGHT: return r.height;
    case Field::GRAPHIC: return r.graphic;
    case Field::HIDDEN: return (r.state_flags & SpriteBody::SF_HIDDEN) ? 1 : 0;
    case Field::LIFTABLE: return (r.interact & SpriteBody::IF_LIFTABLE) ? 1 : 0;
    case Field::NO_ROTATE: return (r.interact & SpriteBody::IF_NO_ROTATE) ? 1 : 0;
    case Field::FRICTIONLESS: return (r.interact & SpriteBody::IF_FRICTIONLESS) ? 1 : 0;
    case Field::NO_DRAW: return (r.interact & SpriteBody::IF_NO_DRAW) ? 1 : 0;
    case Field::CARRIED: return (r.state_flags & SpriteBody::SF_CARRIED) ? 1 : 0;
    case Field::FLOOR:
    case Field::ON_FLOOR:
    case Field::GROUND_TYPE:
    case Field::HITBOX_Z_END_LOW:
    case Field::SPEED:
    case Field::ANIM_FLAGS:
        throw std::invalid_argument(std::string(world::GetField(field).name) +
                                    " isn't set until the room's entities are placed (InitSpritePositions: read it at room_load)");
    default:
        break;
    }
    throw world::Unsupported{world::GetField(field).needs};
}

void SpawnWorld::Write(int body, world::Field field, int64_t value)
{
    if (body == world::PLAYER)
    {
        throw world::Refused("player." + std::string(world::GetField(field).name) +
                             " isn't written as the room's entities spawn (write it at room_load)");
    }
    switch (field)
    {
    case world::Field::GRAVITY:
    {
        SpawnRecord& r = Change(body);
        r.fall_rate = value ? static_cast<uint8_t>(r.fall_rate & ~SpriteBody::FALL_RATE_NO_GRAVITY)
                            : static_cast<uint8_t>(r.fall_rate | SpriteBody::FALL_RATE_NO_GRAVITY);
        return;
    }
    case world::Field::NOT_SOLID:
    {
        SpawnRecord& r = Change(body);
        r.state_flags = value ? static_cast<uint8_t>(r.state_flags | SF_NOT_SOLID) : static_cast<uint8_t>(r.state_flags & ~SF_NOT_SOLID);
        return;
    }
    case world::Field::HIDDEN: SetHidden(body, value != 0); return;
    case world::Field::FACING: SetFacing(body, static_cast<int>(value)); return;
    default: break;
    }
    // InitSpritePositions and the behaviours' reset would overwrite or misplace it
    throw world::Refused("entity." + std::string(world::GetField(field).name) +
                         " can't be written as the room's entities spawn (write it at room_load)");
}

void SpawnWorld::Hide(int body)
{
    HideRecord(Change(body));
}

uint32_t SpawnWorld::FlagCount() const
{
    return parts.state ? static_cast<uint32_t>(parts.state->flags.Count()) : 0u;
}

bool SpawnWorld::Flag(uint32_t id) const
{
    return parts.state && id < parts.state->flags.Count() && parts.state->flags.IsSet(static_cast<uint16_t>(id));
}

void SpawnWorld::SetFlag(uint32_t id, bool set)
{
    if (!parts.state || id >= parts.state->flags.Count())
    {
        return; // No state: every flag clear, and kept so
    }
    Undo undo;
    undo.kind = Undo::Kind::FLAG;
    undo.flag = static_cast<uint16_t>(id);
    undo.was_set = parts.state->flags.IsSet(undo.flag);
    journal.push_back(std::move(undo));
    parts.state->flags.Set(static_cast<uint16_t>(id), set);
}

uint32_t SpawnWorld::ItemLimit() const
{
    return parts.state ? static_cast<uint32_t>(parts.state->inventory.Count()) : 0u;
}

int SpawnWorld::ItemCount(uint16_t item) const
{
    return parts.state && item < parts.state->inventory.Count() ? std::max(parts.state->inventory.Quantity(item), 0) : 0;
}

bool SpawnWorld::ItemCarried(uint16_t item) const
{
    return parts.state && item < parts.state->inventory.Count() && parts.state->inventory.HasCarried(item);
}

int64_t SpawnWorld::Read(world::Story story) const
{
    switch (story)
    {
    case world::Story::ROOM: return parts.room;
    case world::Story::ORIGINAL_ROOM:
    case world::Story::MUSIC:
        if (!parts.story)
        {
            throw world::Unsupported{world::LUA_STATE};
        }
        return story == world::Story::MUSIC ? parts.music : parts.original_room;
    case world::Story::PLAYBACK:
        if (!parts.playback)
        {
            throw world::Unsupported{world::PLAYBACK};
        }
        return *parts.playback;
    case world::Story::GOLD: return parts.state ? parts.state->gold : 0;
    case world::Story::HEALTH: return parts.state ? parts.state->health : 0;
    case world::Story::MAX_HEALTH: return parts.state ? parts.state->max_health : 0;
    default: break;
    }
    // The status, the frames played, the sword's charge and the room's serial: the session's
    return Story().Read(story);
}

std::optional<int64_t> SpawnWorld::Value(world::Lifetime lifetime, std::string_view key) const
{
    if (!parts.story)
    {
        throw world::Unsupported{world::MEMORY};
    }
    return parts.story->Value(lifetime, key);
}

void SpawnWorld::SetValue(world::Lifetime lifetime, std::string_view key, int64_t value)
{
    if (!parts.story)
    {
        throw world::Unsupported{world::MEMORY};
    }
    parts.story->SetValue(lifetime, key, value);
}

void SpawnWorld::Sound(uint8_t id)
{
    if (!parts.story)
    {
        throw std::invalid_argument("no sound plays as the room's entities spawn");
    }
    parts.story->Sound(id);
}

int SpawnWorld::Random(int range)
{
    if (!parts.story)
    {
        throw std::invalid_argument("no random number is drawn as the room's entities spawn");
    }
    return parts.story->Random(range);
}

void SpawnWorld::Write(world::Story story, int64_t value)
{
    if (story == world::Story::PLAYBACK)
    {
        WritePlayback(static_cast<uint16_t>(value), PlaybackWriter::LUA);
        return;
    }
    Story().Write(story, value);
}

uint32_t SpawnWorld::ChestCount() const
{
    return Story().ChestCount();
}

bool SpawnWorld::Chest(uint32_t id) const
{
    return Story().Chest(id);
}

void SpawnWorld::SetChest(uint32_t id, bool set)
{
    Story().SetChest(id, set);
}

uint32_t SpawnWorld::RoomCount() const
{
    return Story().RoomCount();
}

bool SpawnWorld::RoomVisited(uint32_t room) const
{
    return Story().RoomVisited(room);
}

void SpawnWorld::SetRoomVisited(uint32_t room, bool set)
{
    Story().SetRoomVisited(room, set);
}

void SpawnWorld::GiveItem(uint16_t item)
{
    Story().GiveItem(item);
}

bool SpawnWorld::TakeItem(uint16_t item)
{
    return Story().TakeItem(item);
}

std::optional<uint16_t> SpawnWorld::Equipped(int slot) const
{
    return Story().Equipped(slot);
}

std::string SpawnWorld::TypeName(int type) const
{
    return parts.story ? parts.story->TypeName(type) : std::string();
}

world::World::FridayView SpawnWorld::ReadFriday() const
{
    if (!parts.story)
    {
        throw world::Unsupported{world::GAME_STATE};
    }
    return parts.story->ReadFriday();
}

world::World::PlaybackView SpawnWorld::ReadPlayback() const
{
    if (!parts.story)
    {
        throw world::Unsupported{world::PLAYBACK};
    }
    PlaybackView view = parts.story->ReadPlayback();
    // A write here keeps the offset (and so the sequence and step): only its owner is this world's
    if (playback_writer != PlaybackWriter::NONE)
    {
        view.owner = playback_writer == PlaybackWriter::LUA ? "lua" : "room";
    }
    return view;
}

std::vector<std::vector<world::World::PlaybackStep>> SpawnWorld::PlaybackSequences() const
{
    if (!parts.story)
    {
        throw world::Unsupported{world::PLAYBACK};
    }
    return parts.story->PlaybackSequences();
}

void SpawnWorld::PlayInput(uint32_t)
{
    throw std::invalid_argument("game.play_input is called in a frame (room_load, frame, a condition), not as the room's entities spawn");
}

void SpawnWorld::LockPlayerInput()
{
    throw std::invalid_argument(
        "game.lock_player_input is called in a frame (room_load, frame, a condition), not as the room's entities spawn");
}

std::string SpawnWorld::Describe(int body) const
{
    if (body == world::PLAYER)
    {
        return "player";
    }
    std::string text = "Entity " + std::to_string(body);
    if (body >= 0 && body < EntityCount())
    {
        const std::string name = TypeName(Record(body).type);
        text += name.empty() ? " (type " + std::to_string(Record(body).type) + ")" : " (" + name + ")";
    }
    return text;
}

std::size_t SpawnWorld::Mark()
{
    marks.push_back(Marked{journal.size(), parts.story ? parts.story->Mark() : 0});
    return marks.size() - 1;
}

void SpawnWorld::RollBack(std::size_t mark)
{
    const Marked marked = marks.at(mark);
    marks.resize(mark);
    if (parts.story)
    {
        parts.story->RollBack(marked.story);
    }
    while (journal.size() > marked.journal)
    {
        Undo& undo = journal.back();
        switch (undo.kind)
        {
        case Undo::Kind::RECORD: parts.records[undo.slot] = std::move(undo.record); break;
        case Undo::Kind::FLAG: parts.state->flags.Set(undo.flag, undo.was_set); break;
        case Undo::Kind::PLAYBACK:
            *parts.playback = undo.playback;
            playback_writer = undo.writer;
            break;
        }
        journal.pop_back();
    }
}

void SpawnWorld::MoveTo(int slot, int x, int y)
{
    SpawnRecord& r = Change(slot);
    r.x = x;
    r.y = y;
    r.parked = SpriteBody::Parked::NO;
    r.ends_list = false;
}

void SpawnWorld::SetZ(int slot, uint16_t z)
{
    Change(slot).z = z;
}

void SpawnWorld::SetFacing(int slot, int facing)
{
    SpawnRecord& r = Change(slot);
    r.facing = static_cast<uint8_t>((facing & 3) << FACING_SHIFT);
    r.pose_refresh = true;
    // _initAmbush (loadroomsprites.asm:303-307): move.b #$10,AIState; move.b #$40,CombatFlags
    // (CF_ALT_ANIM_BANK alone, which RoomEntities also keeps as alt_bank)
    if (parts.rules)
    {
        const auto special = parts.rules->spawn_poses.find(r.graphic);
        if (special != parts.rules->spawn_poses.end() && !special->second.flip_with_facing)
        {
            r.ai_state = SpriteBody::AI_STATE_AMBUSH;
            r.combat = SpriteBody::CF_ALT_ANIM_BANK;
        }
    }
}

void SpawnWorld::SetHidden(int slot, bool hidden)
{
    SpawnRecord& r = Change(slot);
    r.state_flags = hidden ? static_cast<uint8_t>(r.state_flags | SpriteBody::SF_HIDDEN)
                           : static_cast<uint8_t>(r.state_flags & ~SpriteBody::SF_HIDDEN);
}

void SpawnWorld::ParkX(int slot)
{
    SpawnRecord& r = Change(slot);
    if (r.parked == SpriteBody::Parked::XY)
    {
        return; // X was $7F already
    }
    if (r.ends_list)
    {
        // Its X byte was bit 7 set: $7F now, which doesn't end the list; Y as it was
        r.ends_list = false;
    }
    // (Under a Y byte of $7F, X:Y $7F7F by bytes: parked by X, its Y $7F, which reads and places as
    // parked by Y too: Read, RoomEntities::GetBody)
    r.parked = SpriteBody::Parked::X;
}

void SpawnWorld::SetBehaviourWord(int slot, uint16_t word)
{
    SpawnRecord& r = Change(slot);
    r.script.param = static_cast<uint8_t>(word >> 8);
    r.script.cmd = static_cast<uint8_t>(word);
}

void SpawnWorld::EndList(int slot)
{
    SpawnRecord& r = Change(slot);
    r.ends_list = true;
    r.parked = SpriteBody::Parked::NO;
    r.x = END_BYTE;
    r.y = END_BYTE;
}

void SpawnWorld::Retype(int slot, const Cond::Retype& retype)
{
    SpawnRecord& r = Change(slot);
    r.type = static_cast<uint16_t>((r.type & ~SPRITE_TYPE_MASK) | (retype.type & SPRITE_TYPE_MASK));
    r.graphic = static_cast<uint8_t>(retype.graphic);
    r.palette = static_cast<uint8_t>(retype.palette & 3);
    r.height = static_cast<uint8_t>(retype.height);
    r.facing = static_cast<uint8_t>(retype.rotation_and_size & SpriteBody::FACING_MASK);
    r.size = static_cast<uint8_t>(retype.rotation_and_size & SIZE_MASK);
    r.layout_dirty = true;
}

void SpawnWorld::SetPlayback(uint16_t word)
{
    WritePlayback(word, PlaybackWriter::ROOM);
}

void SpawnWorld::WritePlayback(uint16_t word, PlaybackWriter by)
{
    if (!parts.playback)
    {
        throw world::Unsupported{world::PLAYBACK};
    }
    Undo undo;
    undo.kind = Undo::Kind::PLAYBACK;
    undo.playback = *parts.playback;
    undo.writer = playback_writer;
    journal.push_back(std::move(undo));
    *parts.playback = word;
    playback_writer = by;
}

void SpawnWorld::WriteSpawn(int body, world::SpawnField field, int64_t value)
{
    if (body == world::PLAYER)
    {
        throw std::invalid_argument("the player isn't written as the room's entities spawn");
    }
    const SpawnRecord& r = Record(body);
    switch (field)
    {
    case world::SpawnField::X:
        if (value == PARKED_BYTE)
        {
            ParkX(body); // move.b #$7F,(a0)
        }
        else if (value & END_MARK)
        {
            // An X byte with bit 7: the list ends here, Y as it was
            SpawnRecord& changed = Change(body);
            changed.y = static_cast<int>(Read(body, world::Field::Y));
            changed.x = static_cast<int>(value & 0xFF);
            changed.parked = SpriteBody::Parked::NO;
            changed.ends_list = true;
        }
        else
        {
            MoveTo(body, static_cast<int>(value), static_cast<int>(Read(body, world::Field::Y)));
        }
        return;
    case world::SpawnField::Y:
        if (r.ends_list || r.parked != SpriteBody::Parked::NO)
        {
            // Its X byte stays: still the end of the list, or parked by X ($7F7F's X alone now: a
            // Y byte of $7F written, X:Y $7F7F by bytes, its other fields kept, unlike HideSprite's)
            SpawnRecord& changed = Change(body);
            changed.y = static_cast<int>(value & 0xFF);
            if (changed.parked == SpriteBody::Parked::XY)
            {
                changed.parked = SpriteBody::Parked::X;
            }
        }
        else
        {
            // (A Y of $7F under an X that isn't, the game's parked by Y alone, has no record of its
            // own: a cell, as the game's InitSpritePositions places it. RoomSession logs it.)
            MoveTo(body, r.x, static_cast<int>(value & 0xFF));
        }
        return;
    case world::SpawnField::Z: SetZ(body, static_cast<uint16_t>(value)); return;
    case world::SpawnField::HIDDEN: SetHidden(body, value != 0); return;
    case world::SpawnField::PARKED_X: ParkX(body); return;
    case world::SpawnField::BEHAVIOUR_WORD: SetBehaviourWord(body, static_cast<uint16_t>(value)); return;
    case world::SpawnField::END_LIST: EndList(body); return;
    }
}

void SpawnWorld::Retype(int body, const world::SpawnRetype& retype)
{
    if (body == world::PLAYER)
    {
        throw std::invalid_argument("the player isn't retyped");
    }
    Retype(body, Cond::Retype{retype.type, retype.graphic, retype.palette, retype.height, retype.rotation_and_size});
}

uint16_t SpawnWorld::Playback() const
{
    if (!parts.playback)
    {
        throw world::Unsupported{world::PLAYBACK};
    }
    return *parts.playback;
}

} // namespace RoomAct
