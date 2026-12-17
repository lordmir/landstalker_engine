#include "RoomEntities.h"

#include <utility>

namespace
{
    // FadeOutToDarkness (screeninit.asm) darkens the first 58 of the 64 colours of the four palette
    // lines (d5 = $39 in DarkenPalette's loop): the rest, line 3's colours 10-15 (the status bar's),
    // stay as they are until the screen is black
    constexpr int FADED_COLOURS = 58;
    constexpr int COLOURS_PER_LINE = 16;

    // _idleCycle's count (AnimPhase) flips the frame once it has passed this, going back to its
    // bits under it (spriteanimation.asm): code, the same in every release
    constexpr uint8_t IDLE_PHASE_MASK = 0x3F;

    // The colours a fade leaves on a palette line (bit n: colour n)
    uint16_t GetUndarkenedColours(int line)
    {
        uint16_t mask = 0;
        for (int colour = 0; colour < COLOURS_PER_LINE; ++colour)
        {
            if (line * COLOURS_PER_LINE + colour >= FADED_COLOURS)
            {
                mask |= static_cast<uint16_t>(1u << colour);
            }
        }
        return mask;
    }

    // The game's facing byte (RotationAndSize bits 6-7): bit 6 set facing south-east or north-west,
    // which mirrors a sprite; and towards the camera, south-east or south-west
    bool IsMirroredFacing(Facing facing)
    {
        return facing == Facing::SOUTH_EAST || facing == Facing::NORTH_WEST;
    }
    bool IsFacingCamera(Facing facing)
    {
        return facing == Facing::SOUTH_EAST || facing == Facing::SOUTH_WEST;
    }

    // Whether a room's flag tables hide entity index, for the story as flags has it
    // (CheckSpriteVisibleFlags, CheckOneTimeEventFlags: roomspriteflags.asm)
    bool IsHiddenByFlags(const RoomEntityFlags& tables, int index, const StoryFlags& flags)
    {
        for (const auto& entry : tables.visibility)
        {
            if (entry.entity == index && flags.IsSet(entry.flag) == entry.hide_on_flag_set)
            {
                return true;
            }
        }
        for (const auto& entry : tables.one_time_events)
        {
            if (entry.entity == index && flags.IsSet(entry.on_flag) == entry.on_flag_set &&
                flags.IsSet(entry.off_flag) == entry.off_flag_set)
            {
                return true;
            }
        }
        return false;
    }
}

RoomEntities::RoomEntities(Data data)
    : data(std::move(data))
{
}

void RoomEntities::Log(const std::string& message)
{
    if (data.log && logged.insert(message).second)
    {
        data.log(message);
    }
}

SpritePose RoomEntities::GetSpawnPose(const RoomEntity& placed, bool item, const SpriteSheet& sheet, uint8_t sprite) const
{
    const EntitySpawnRules& rules = *data.rules;
    const Facing facing = placed.position.facing;
    SpritePose pose;
    if (item)
    {
        // The item's own frame of the item sprite, mirrored by its facing whatever the sprite's
        // animation flags (InitialiseSprites' item path)
        const unsigned id = placed.type - rules.first_item_type;
        pose.animation = (id & rules.item_animation_mask) >> rules.item_animation_shift;
        pose.frame = id & rules.item_frame_mask;
        pose.hflip = IsMirroredFacing(facing);
        return pose;
    }
    // SetSpriteRotationAnimFlags: the animation facing away from the camera or towards it, unless
    // it keeps to one orientation (IF_NO_ROTATE: as the room says, or anything that can be picked
    // up and doesn't move, speed index 0), and mirrored by its facing unless its sprite never is
    const bool no_rotate = placed.no_rotate || (!placed.no_pickup && placed.speed == 0);
    const bool may_mirror = (sheet.animation_flags & SpriteSheet::ANIM_NO_ROTATE) == 0;
    pose.animation = IsFacingCamera(facing) && !no_rotate ? 1 : 0;
    if (sheet.animation_flags == rules.animation_offset_flags)
    {
        pose.animation += rules.animation_offset;
    }
    pose.frame = 0;
    pose.hflip = may_mirror && IsMirroredFacing(facing);
    // A sprite with a pose of its own (an ambush, a ghost rising...) takes it instead
    const auto special = rules.spawn_poses.find(sprite);
    if (special != rules.spawn_poses.end())
    {
        pose.animation = special->second.animation;
        pose.frame = special->second.frame;
        pose.hflip = special->second.flip_with_facing && may_mirror && IsMirroredFacing(facing);
    }
    return pose;
}

SpritePaletteRef RoomEntities::GetPalette(const RoomEntity& placed, const EntityType& type, const RoomGraphics& room)
{
    // Lines 0 and 2 are the room's and the player's (InitSpritePalettes loads nothing into them).
    // On lines 1 and 3, an entity's palettes go to the slots of the line that EntityType gives
    // (GetSpritePalette); here each entity has the line to itself, rather than sharing it with the
    // room's other entities on it. The other colours are as InitSpritePalettes and InitPalettes
    // leave them: 0 transparent, 1 and 15 as every line has them (the room's line does too), and
    // the rest clear, but for line 3's 10-14, the status bar's. A high palette doesn't go on line 3,
    // where the status bar has those slots (_hiOnPal3).
    const int line = placed.palette & 3;
    if (line == 0)
    {
        return SpritePaletteRef::Room();
    }
    if (line == 2)
    {
        return SpritePaletteRef::Player();
    }
    Palette palette;
    palette.colours[1] = room.palette[1];
    palette.colours[COLOURS_PER_LINE - 1] = room.palette[COLOURS_PER_LINE - 1];
    if (line == 3)
    {
        for (int slot = EntityType::HIGH_PALETTE_FIRST_SLOT; slot < COLOURS_PER_LINE - 1; ++slot)
        {
            palette.colours[slot] = data.status_bar[slot];
        }
    }
    if (type.low_palette)
    {
        for (std::size_t i = 0; i < type.low_palette->size(); ++i)
        {
            palette.colours[EntityType::LOW_PALETTE_FIRST_SLOT + i] = (*type.low_palette)[i];
        }
    }
    if (type.high_palette && line == 1)
    {
        for (std::size_t i = 0; i < type.high_palette->size(); ++i)
        {
            palette.colours[EntityType::HIGH_PALETTE_FIRST_SLOT + i] = (*type.high_palette)[i];
        }
    }
    palette.undarkened = GetUndarkenedColours(line);
    // One palette for every entity in the same colours
    for (std::size_t key = 0; key < palettes.size(); ++key)
    {
        if (palettes[key] == palette)
        {
            return SpritePaletteRef::Own(static_cast<int>(key));
        }
    }
    palettes.push_back(palette);
    return SpritePaletteRef::Own(static_cast<int>(palettes.size() - 1));
}

void RoomEntities::Reset(const RoomGraphics& room, const StoryFlags& flags)
{
    Clear();
    if (!HasData())
    {
        return;
    }
    const EntityTypes& types = *data.types;
    const EntitySpawnRules& rules = *data.rules;
    const std::string room_name = room.info.name.empty() ? "room " + std::to_string(room.info.index) : room.info.name;
    entities.reserve(room.entities.size());
    for (std::size_t index = 0; index < room.entities.size(); ++index)
    {
        const RoomEntity& placed = room.entities[index];
        Entity& entity = entities.emplace_back();
        entity.type = placed.type;
        entity.position = placed.position;
        entity.hidden = placed.invisible;
        entity.hidden_by_flags = IsHiddenByFlags(room.entity_flags, static_cast<int>(index), flags);
        entity.speed = placed.speed >= 0 && static_cast<std::size_t>(placed.speed) < rules.speeds.size() ? rules.speeds[placed.speed] : 0;
        const std::string which = room_name + "'s entity " + std::to_string(index);

        const auto type = types.find(placed.type);
        if (type == types.end())
        {
            Log(which + " isn't shown: there's no entity type " + std::to_string(placed.type) + " in entities/entities.yaml");
            continue;
        }
        // Items are drawn with the item sprite, whatever their type's says (InitialiseSprites never
        // looks it up)
        const bool item = placed.type >= rules.first_item_type;
        entity.sprite = item ? rules.item_sprite : type->second.sprite;
        entity.sheet = data.sheets ? data.sheets(entity.sprite) : nullptr;
        if (!entity.sheet)
        {
            Log("Entities drawn with sprite " + std::to_string(entity.sprite) + " aren't shown: it can't be read");
            continue;
        }
        const SpriteSheet& sheet = *entity.sheet;
        entity.size = sheet.size;
        entity.height = sheet.height;
        entity.pose = GetSpawnPose(placed, item, sheet, entity.sprite);
        entity.idle_cycle = (sheet.animation_flags & SpriteSheet::ANIM_ONE_IDLE_FRAME) == 0;
        CentreWideSprite(entity.position, sheet.size, rules.wide_min_size, rules.wide_offset);
        entity.high_priority = IsSpriteHighPriority(room.map, entity.position, sheet.size);
        entity.palette = GetPalette(placed, type->second, room);
        const auto frame = ChooseSheetFrame(sheet, entity.pose);
        if (!frame || !frame->exact)
        {
            Log(which + " isn't shown: sprite " + std::to_string(entity.sprite) + " has no frame " +
                std::to_string(entity.pose.frame) + " in animation " + std::to_string(entity.pose.animation));
            continue;
        }
        entity.drawable = true;
    }
}

void RoomEntities::Clear()
{
    entities.clear();
    palettes.clear();
}

bool RoomEntities::OnTick()
{
    // _idleCycle, for each entity that has it, but those the flag tables hid (UpdateFrames skips
    // them: HideSprite parks them at X $7F): the count goes up by the speed (1 for none), rounded
    // down to a multiple of it (as a byte), and once it has passed $3F it goes back to its low 6 bits
    // and the frame flips between 0 and 1 (frame 3 goes to 0, as the game toggles its bit 2). A
    // speed of 1 so flips every 65 frames, 2 every 33, 4 every 17, 8 every 9.
    bool changed = false;
    for (Entity& entity : entities)
    {
        if (!entity.drawable || !entity.idle_cycle || entity.hidden_by_flags)
        {
            continue;
        }
        const uint8_t step = entity.speed != 0 ? entity.speed : 1;
        const uint8_t before = entity.phase;
        entity.phase = static_cast<uint8_t>((before + step) & static_cast<uint8_t>(-step));
        if (before > IDLE_PHASE_MASK)
        {
            entity.phase = static_cast<uint8_t>(before & IDLE_PHASE_MASK);
            entity.pose.frame = (entity.pose.frame + 1) & 1;
            changed = true;
        }
    }
    return changed;
}
