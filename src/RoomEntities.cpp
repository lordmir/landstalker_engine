#include "RoomEntities.h"

#include "EnemyStats.h"
#include "SpriteFrame.h"
#include "state/GameRules.h"

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

namespace
{
    using sprite_frame::IsFacingCamera;
    using sprite_frame::IsMirroredFacing;

    // FadeOutToDarkness (screeninit.asm) darkens the first 58 of the 64 colours of the four palette
    // lines (d5 = $39 in DarkenPalette's loop): the rest, line 3's colours 10-15 (the status bar's),
    // stay as they are until the screen is black
    constexpr int FADED_COLOURS = 58;
    constexpr int COLOURS_PER_LINE = 16;

    // The AnimationIndex CheckPermanentSwitchFlags gives a switch already pressed (roomspriteflags.asm:
    // move.w #$4: animation 1, as SpritePose counts them); code, the same in every release
    constexpr uint16_t PRESSED_SWITCH_ANIMATION_INDEX = 0x0004;
    constexpr std::size_t ANIMATION_INDEX_STEP = 4; // AnimationIndex counts in longs
    // The body's flags as InitialiseSprites decodes a room entity's (loadroomsprites.asm:80-102,
    // :258, :385-427; entity.inc): InteractFlags, StateFlags and FallRate bits
    constexpr uint8_t IF_NO_ROTATE = SpriteBody::IF_NO_ROTATE;
    constexpr uint8_t IF_FRICTIONLESS = SpriteBody::IF_FRICTIONLESS;
    constexpr uint8_t IF_TALKABLE = 0x10;
    constexpr uint8_t SF_NOT_SOLID = 0x10;
    constexpr uint8_t FALL_RATE_NO_GRAVITY = 0x80;
    // The X cell byte InitialiseSprites parks an item it hides at (move.b #$7F,X(a1)), which the
    // game's sprite routines take as out of the room
    constexpr int ITEM_PARKED_CELL = 0x7F;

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

    // Whether a room's flag tables hide entity index, for the story as flags has it, all clear if
    // null (CheckSpriteVisibleFlags, CheckOneTimeEventFlags: roomspriteflags.asm). The assets
    // refuse a room whose flags are past the state's (AssetSource::GetRoom), so none throws here.
    bool IsHiddenByFlags(const RoomEntityFlags& tables, int index, const FlagSet* flags)
    {
        const auto is_set = [flags](uint16_t flag) { return flags && flags->IsSet(flag); };
        for (const auto& entry : tables.visibility)
        {
            if (entry.entity == index && is_set(entry.flag) == entry.hide_on_flag_set)
            {
                return true;
            }
        }
        for (const auto& entry : tables.one_time_events)
        {
            if (entry.entity == index && is_set(entry.on_flag) == entry.on_flag_set &&
                is_set(entry.off_flag) == entry.off_flag_set)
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
    // IF_NO_ROTATE: as the room says, or anything that can be picked up and doesn't move (speed
    // index 0)
    return GetRotationPose(sheet, sprite, facing, placed.no_rotate || (!placed.no_pickup && placed.speed == 0));
}

SpritePose RoomEntities::GetRotationPose(const SpriteSheet& sheet, uint8_t sprite, Facing facing, bool no_rotate) const
{
    // SetSpriteRotationAnimFlags: the animation facing away from the camera or towards it, unless
    // it keeps to one orientation, and mirrored by its facing unless its sprite never is
    const EntitySpawnRules& rules = *data.rules;
    SpritePose pose;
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
    palette.colours.words[1] = room.palette.words[1];
    palette.colours.words[COLOURS_PER_LINE - 1] = room.palette.words[COLOURS_PER_LINE - 1];
    if (line == 3)
    {
        for (int slot = EntityType::HIGH_PALETTE_FIRST_SLOT; slot < COLOURS_PER_LINE - 1; ++slot)
        {
            palette.colours.words[slot] = data.status_bar[slot];
        }
    }
    if (type.low_palette)
    {
        for (std::size_t i = 0; i < type.low_palette->size(); ++i)
        {
            palette.colours.words[EntityType::LOW_PALETTE_FIRST_SLOT + i] = (*type.low_palette)[i];
        }
    }
    if (type.high_palette && line == 1)
    {
        for (std::size_t i = 0; i < type.high_palette->size(); ++i)
        {
            palette.colours.words[EntityType::HIGH_PALETTE_FIRST_SLOT + i] = (*type.high_palette)[i];
        }
    }
    // Its type's own colours, on either line: they have no slot for the status bar's to take. (The
    // status bar's palette's own are the HUD's alone.)
    palette.colours.own = type.own;
    palette.undarkened = GetUndarkenedColours(line);
    return OwnPalette(palette);
}

SpritePaletteRef RoomEntities::OwnPalette(const Palette& palette)
{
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

std::optional<EntityBehaviours::SpawnLook> RoomEntities::LookUpSpawn(uint16_t type) const
{
    if (!data.types)
    {
        return std::nullopt;
    }
    const auto found = data.types->find(type);
    if (found == data.types->end())
    {
        return std::nullopt;
    }
    EntityBehaviours::SpawnLook look;
    look.graphic = found->second.sprite;
    const std::shared_ptr<const SpriteSheet> sheet = data.sheets ? data.sheets(look.graphic) : nullptr;
    if (sheet)
    {
        look.size = static_cast<uint8_t>(sheet->size);
        look.height = static_cast<uint8_t>(sheet->height);
    }
    return look;
}

void RoomEntities::Spawned(std::size_t index, uint16_t type, int line, const SpriteBody& body, const RoomGraphics& room)
{
    if (index > entities.size())
    {
        throw std::out_of_range("a spawn past the room's entities' end");
    }
    if (index == entities.size())
    {
        entities.emplace_back();
        records.emplace_back();
    }
    else
    {
        // Over a hidden one (FindFreeSpriteSlot's $7F7F with SF_HIDDEN): what it was, kept for
        // CheckRespawnGhost (the game's Init* fields, which the spawn doesn't write)
        if (displaced.size() <= index)
        {
            displaced.resize(index + 1);
        }
        if (!displaced[index])
        {
            displaced[index] = Slot{entities[index], records[index]};
        }
    }
    if (unglowed.size() < entities.size())
    {
        unglowed.resize(entities.size());
    }
    unglowed[index].reset();
    Entity& entity = entities[index];
    entity = Entity{};
    SpawnRecord& record = records[index];
    record = SpawnRecord{};
    record.type = type;
    record.palette = static_cast<uint8_t>(line & 3);
    record.graphic = body.graphic;
    record.size = body.size;
    record.height = body.height;
    record.facing = body.facing;
    record.interact = body.interact;
    entity.type = type;
    entity.sprite = body.graphic;
    // (Its tiles at the VRAM place its spawn fixes, not the slot's: a group's frame stays there)
    entity.own_tiles = true;
    entity.speed = body.speed;
    entity.position.x = body.centre_x >> 4;
    entity.position.sub_x = body.centre_x & 0x0F;
    entity.position.y = body.centre_y >> 4;
    entity.position.sub_y = body.centre_y & 0x0F;
    entity.position.z = body.box.z;
    entity.position.facing = static_cast<Facing>(body.facing >> 6);
    entity.no_rotate = body.interact & SpriteBody::IF_NO_ROTATE;
    entity.sheet = data.sheets ? data.sheets(entity.sprite) : nullptr;
    if (!entity.sheet || !data.types)
    {
        Log("A sprite enemy AI spawns (entity type " + std::to_string(type) + ") isn't shown: its sprite " +
            std::to_string(entity.sprite) + " can't be read");
        return;
    }
    const SpriteSheet& sheet = *entity.sheet;
    entity.drawable = true;
    entity.size = body.size;
    entity.height = body.height;
    entity.animation_flags = sheet.animation_flags;
    entity.idle_cycle = sprite_frame::HasIdleCycle(sheet.animation_flags);
    if (data.rules)
    {
        const auto special = data.rules->spawn_poses.find(entity.sprite);
        entity.alt_bank = special != data.rules->spawn_poses.end() && !special->second.flip_with_facing;
    }
    // SetSpriteRotationAnimFlags (InitSpawnedSprite's): the pose for its facing
    entity.pose = GetRotationPose(sheet, entity.sprite, entity.position.facing, entity.no_rotate);
    entity.spawn_hflip = entity.pose.hflip;
    entity.high_priority = IsSpriteHighPriority(room.map, entity.position, entity.size);
    // InitSpritePalettes' palette for its type in its TileSource's line (GetSpritePalette)
    RoomEntity placed;
    placed.palette = static_cast<uint8_t>(line & 3);
    const auto found = data.types->find(type);
    entity.palette = GetPalette(placed, found != data.types->end() ? found->second : EntityType{}, room);
    ApplyProjectilePalette(index);
    if (!ChooseSheetFrame(sheet, entity.pose))
    {
        Log("A sprite enemy AI spawns isn't shown: sprite " + std::to_string(entity.sprite) + " has no frame " +
            std::to_string(entity.pose.frame) + " in animation " + std::to_string(entity.pose.animation));
    }
}

void RoomEntities::Retyped(std::size_t index, uint8_t type, const SpriteBody& body, const RoomGraphics& room)
{
    if (index >= entities.size() || index >= records.size())
    {
        return;
    }
    Entity& entity = entities[index];
    SpawnRecord& record = records[index];
    entity.type = static_cast<uint16_t>((entity.type & 0x300) | type);
    record.type = static_cast<uint16_t>((record.type & 0x300) | type);
    record.graphic = body.graphic;
    record.size = body.size;
    record.height = body.height;
    entity.sprite = body.graphic;
    entity.sheet = data.sheets ? data.sheets(entity.sprite) : nullptr;
    const std::string which = (room.info.name.empty() ? "room " + std::to_string(room.info.index) : room.info.name) +
                              "'s entity " + std::to_string(index);
    if (!entity.sheet || !data.types || !data.rules)
    {
        entity.drawable = false;
        Log(which + " isn't shown: a cutscene retypes it to sprite " + std::to_string(entity.sprite) + ", which can't be read");
        return;
    }
    const SpriteSheet& sheet = *entity.sheet;
    entity.drawable = true;
    entity.size = body.size;
    entity.height = body.height;
    entity.animation_flags = sheet.animation_flags;
    entity.idle_cycle = sprite_frame::HasIdleCycle(sheet.animation_flags);
    entity.no_rotate = body.interact & SpriteBody::IF_NO_ROTATE;
    const auto special = data.rules->spawn_poses.find(entity.sprite);
    entity.alt_bank = special != data.rules->spawn_poses.end() && !special->second.flip_with_facing;
    entity.position.facing = static_cast<Facing>(body.facing >> 6);
    entity.pose = GetRotationPose(sheet, entity.sprite, entity.position.facing, entity.no_rotate);
    entity.spawn_hflip = entity.pose.hflip;
    entity.frame_dirty = true;
    RoomEntity placed;
    placed.palette = static_cast<uint8_t>(record.palette & 3);
    const auto found = data.types->find(record.type);
    entity.palette = GetPalette(placed, found != data.types->end() ? found->second : EntityType{}, room);
    if (index < unglowed.size())
    {
        unglowed[index].reset();
    }
    ApplyProjectilePalette(index);
    if (!ChooseSheetFrame(sheet, entity.pose))
    {
        Log(which + " isn't shown: sprite " + std::to_string(entity.sprite) + " has no frame " + std::to_string(entity.pose.frame) +
            " in animation " + std::to_string(entity.pose.animation));
    }
}

std::optional<RoomEntities::Slot> RoomEntities::GetSlot(std::size_t index) const
{
    if (index >= entities.size() || index >= records.size())
    {
        return std::nullopt;
    }
    return Slot{entities[index], records[index]};
}

void RoomEntities::Unspawn(std::size_t index, const std::optional<Slot>& was)
{
    if (!was)
    {
        if (index + 1 == entities.size() && index + 1 == records.size())
        {
            entities.pop_back();
            records.pop_back();
            if (unglowed.size() > entities.size())
            {
                unglowed.resize(entities.size());
            }
        }
        return;
    }
    if (index < entities.size() && index < records.size())
    {
        entities[index] = was->entity;
        records[index] = was->record;
        if (index < unglowed.size())
        {
            unglowed[index].reset();
        }
        // The spawn that kept what the slot was undone: nothing displaced any more
        if (index < displaced.size() && displaced[index] && displaced[index]->record.type == was->record.type &&
            displaced[index]->record.graphic == was->record.graphic && displaced[index]->entity.sprite == was->entity.sprite)
        {
            displaced[index].reset();
        }
        ApplyProjectilePalette(index);
    }
}

void RoomEntities::Respawned(std::size_t index)
{
    if (index >= displaced.size() || !displaced[index] || index >= entities.size() || index >= records.size())
    {
        return;
    }
    entities[index] = displaced[index]->entity;
    records[index] = displaced[index]->record;
    displaced[index].reset();
    if (index < unglowed.size())
    {
        unglowed[index].reset();
    }
    ApplyProjectilePalette(index);
}

void RoomEntities::ApplyProjectilePalette(std::size_t index)
{
    if (index >= entities.size() || index >= records.size())
    {
        return;
    }
    Entity& entity = entities[index];
    const int line = records[index].palette & 3;
    if ((line != 1 && line != 3) || entity.palette.source != SpritePaletteRef::Source::OWN)
    {
        return;
    }
    if (unglowed.size() < entities.size())
    {
        unglowed.resize(entities.size());
    }
    const SpritePaletteRef base = unglowed[index].value_or(entity.palette);
    if (!projectile_palette && !(line == 1 && line1_colours) && !(line == 3 && line3_low))
    {
        entity.palette = base;
        unglowed[index].reset();
        return;
    }
    // LoadProjectilePalette's CRAM writes: line 3's colours 8-9 ($C0700000), line 1's 13-14
    // ($C03A0000); (CB11) a cutscene's line 1 13-14 after them
    Palette glowing = palettes.at(static_cast<std::size_t>(base.key));
    if (projectile_palette)
    {
        const int first = line == 3 ? combat::SpawnRules::PROJECTILE_LINE_SLOT : combat::SpawnRules::PROJECTILE_ALT_LINE_SLOT;
        glowing.colours.words[static_cast<std::size_t>(first)] = (*projectile_palette)[0];
        glowing.colours.words[static_cast<std::size_t>(first + 1)] = (*projectile_palette)[1];
    }
    if (line == 1 && line1_colours)
    {
        glowing.colours.words[combat::SpawnRules::PROJECTILE_ALT_LINE_SLOT] = (*line1_colours)[0];
        glowing.colours.words[combat::SpawnRules::PROJECTILE_ALT_LINE_SLOT + 1] = (*line1_colours)[1];
    }
    // (CB12B) LoadPal3Low's: line 3's colours 2-5 ($C0640000)
    if (line == 3 && line3_low)
    {
        for (std::size_t i = 0; i < line3_low->size(); ++i)
        {
            glowing.colours.words[combat::SpawnRules::PAL3_LOW_SLOT + i] = (*line3_low)[i];
        }
    }
    unglowed[index] = base;
    entity.palette = OwnPalette(glowing);
}

void RoomEntities::SetProjectilePalette(const std::optional<std::array<uint16_t, 2>>& colours)
{
    projectile_palette = colours;
    for (std::size_t k = 0; k < entities.size(); ++k)
    {
        ApplyProjectilePalette(k);
    }
    // The burn's line (1): the first line-1 entity's colours (each has the line to itself here),
    // else any own palette's 1 and 15 (every line's), with the projectile's in 13-14
    burn_palette.reset();
    if (palettes.empty())
    {
        return;
    }
    std::optional<Palette> line;
    for (std::size_t k = 0; k < entities.size() && k < records.size() && !line; ++k)
    {
        const SpritePaletteRef ref = k < unglowed.size() && unglowed[k] ? *unglowed[k] : entities[k].palette;
        if ((records[k].palette & 3) == 1 && ref.source == SpritePaletteRef::Source::OWN)
        {
            line = palettes.at(static_cast<std::size_t>(ref.key));
            line->colours.own = {}; // That entity's type's: the overlay has its own image's
        }
    }
    if (!line)
    {
        line = Palette{};
        line->colours.words[1] = palettes.front().colours.words[1];
        line->colours.words[15] = palettes.front().colours.words[15];
        line->undarkened = palettes.front().undarkened;
    }
    if (projectile_palette)
    {
        line->colours.words[combat::SpawnRules::PROJECTILE_ALT_LINE_SLOT] = (*projectile_palette)[0];
        line->colours.words[combat::SpawnRules::PROJECTILE_ALT_LINE_SLOT + 1] = (*projectile_palette)[1];
    }
    if (line1_colours)
    {
        line->colours.words[combat::SpawnRules::PROJECTILE_ALT_LINE_SLOT] = (*line1_colours)[0];
        line->colours.words[combat::SpawnRules::PROJECTILE_ALT_LINE_SLOT + 1] = (*line1_colours)[1];
    }
    burn_palette = OwnPalette(*line);
}

void RoomEntities::SetLine1Colours(const std::optional<std::array<uint16_t, 2>>& colours)
{
    line1_colours = colours;
    SetProjectilePalette(projectile_palette);
}

void RoomEntities::SetLine3Low(const std::optional<std::array<uint16_t, 4>>& colours)
{
    line3_low = colours;
    SetProjectilePalette(projectile_palette);
}

int RoomEntities::GetLine(std::size_t index) const
{
    return index < records.size() ? records[index].palette & 3 : 0;
}

void RoomEntities::SetLine(std::size_t index, int line, const RoomGraphics& room)
{
    if (index >= entities.size() || index >= records.size() || (records[index].palette & 3) == (line & 3))
    {
        return;
    }
    records[index].palette = static_cast<uint8_t>(line & 3);
    Entity& entity = entities[index];
    if (!data.types)
    {
        return;
    }
    // InitSpritePalettes' palette for its type in its line (GetSpritePalette), as Spawned's
    RoomEntity placed;
    placed.palette = static_cast<uint8_t>(line & 3);
    const auto found = data.types->find(records[index].type);
    entity.palette = GetPalette(placed, found != data.types->end() ? found->second : EntityType{}, room);
    if (index < unglowed.size())
    {
        unglowed[index].reset();
    }
    ApplyProjectilePalette(index);
}

void RoomEntities::Spawn(const RoomGraphics& room, const GameState* state)
{
    Clear();
    if (!HasData())
    {
        return;
    }
    const EntityTypes& types = *data.types;
    const EntitySpawnRules& rules = *data.rules;
    const std::string room_name = room.info.name.empty() ? "room " + std::to_string(room.info.index) : room.info.name;
    // The items InitialiseSprites hides as it goes (loadroomsprites.asm:141-190), in room order:
    // every entity of an item type is an item (its id the type less first_item_type), whether or
    // not the engine can draw it. The flag tables' hides come after (CheckFlags), and win.
    std::vector<bool> parked_items(room.entities.size(), false);
    if (state)
    {
        std::vector<std::optional<uint16_t>> items;
        items.reserve(room.entities.size());
        for (const RoomEntity& placed : room.entities)
        {
            items.push_back(placed.type >= rules.first_item_type ? std::optional<uint16_t>(placed.type - rules.first_item_type)
                                                                 : std::nullopt);
        }
        const GameRules::ItemHideRules hide_rules{rules.life_stock_item, rules.life_stock_max_health, rules.item_limit_exempt_room};
        const GameRules::ItemHides hides = GameRules::LoadTimeItemHides(*state, hide_rules, room.info.index, items, room.info.lifestock_flag);
        parked_items = hides.parked_x;
        // The game keeps the item; only in its debug mode (the state's rules' debug_mode_enable not
        // negative) does it beep as it loads such a room: RoomSession plays those for a room the
        // game loads
        life_stock_without_flag = hides.life_stock_without_flag;
        life_stock_alarms = hides.life_stock_alarms;
        if (life_stock_without_flag)
        {
            Log(room_name + " places a Life Stock but has no sold flag (no lifestock_flag: LifestockSoldFlags has no "
                "entry for it): it stays" + (life_stock_alarms > 0 ? ", and the game (in its debug mode) beeps as the room loads"
                                                                     : std::string()));
        }
    }
    // Each loads its script as it spawns (LoadSpriteBehaviour, the phase stagger), before CheckFlags
    const std::vector<BehaviourState> scripts =
        EntityBehaviours::LoadSpawnScripts(*data.behaviours, data.rules.get(), room, [this](const std::string& message) { Log(message); });
    entities.reserve(room.entities.size());
    records.reserve(room.entities.size());
    for (std::size_t index = 0; index < room.entities.size(); ++index)
    {
        const RoomEntity& placed = room.entities[index];
        Entity& entity = entities.emplace_back();
        SpawnRecord& record = records.emplace_back();
        entity.type = placed.type;
        entity.position = placed.position;
        entity.hidden = placed.invisible;
        entity.hidden_by_items = parked_items[index];
        entity.parked = entity.hidden_by_items;
        entity.speed = placed.speed >= 0 && static_cast<std::size_t>(placed.speed) < rules.speeds.size() ? rules.speeds[placed.speed] : 0;
        record.type = placed.type;
        // An item's id (:136-140: move.b d0,GoldOrChestContents, the type less $C0)
        if (placed.type >= rules.first_item_type)
        {
            record.gold = static_cast<uint8_t>(placed.type - rules.first_item_type);
        }
        record.palette = static_cast<uint8_t>(placed.palette & 3);
        record.script = scripts[index];
        record.init_script = record.script;
        // Its record, and the Init* fields _saveInitState copies from it, last (:524-537): one that
        // can't be drawn keeps the place the room has it at and nothing else (GetBody parks it)
        const auto save_init = [&record, &entity, &placed]()
        {
            record.x = entity.position.x;
            record.y = entity.position.y;
            record.sub_x = static_cast<uint8_t>(entity.position.sub_x);
            record.sub_y = static_cast<uint8_t>(entity.position.sub_y);
            record.z = static_cast<uint16_t>(entity.position.z);
            if (entity.hidden_by_items)
            {
                // move.b #$7F,X(a1) (:162, :189), before _centreWide: Y as the room has it, centred
                record.parked = SpriteBody::Parked::X;
                record.hidden_by_items = true;
                // _centreWide's addq.b #1,(a1) on that $7F makes it $80, which ends the list
                // (no release's item sprite is wide)
                if (entity.position.x > placed.position.x)
                {
                    record.ends_list = true;
                }
            }
            record.init = EntityBehaviours::Entity::Spawn{record.parked == SpriteBody::Parked::X ? ITEM_PARKED_CELL : record.x,
                                                          record.y, record.sub_x, record.sub_y, record.facing, record.size,
                                                          record.height, record.graphic, record.interact, record.z, record.combat,
                                                          record.gold, record.type};
        };
        const std::string which = room_name + "'s entity " + std::to_string(index);

        const auto type = types.find(placed.type);
        if (type == types.end())
        {
            Log(which + " isn't shown: there's no entity type " + std::to_string(placed.type) + " in entities/entities.yaml");
            save_init();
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
            save_init();
            continue;
        }
        const SpriteSheet& sheet = *entity.sheet;
        entity.no_rotate = placed.no_rotate || (!placed.no_pickup && placed.speed == 0) || entity.sprite == rules.chest_sprite;
        if (!item)
        {
            const auto special = rules.spawn_poses.find(entity.sprite);
            entity.alt_bank = special != rules.spawn_poses.end() && !special->second.flip_with_facing;
            // _initAmbush's AIState and CombatFlags (:303-307), which _chkEnemyType keeps (:446-449)
            if (entity.alt_bank)
            {
                record.ai_state = SpriteBody::AI_STATE_AMBUSH;
                record.combat = SpriteBody::CF_ALT_ANIM_BANK;
            }
        }
        entity.size = sheet.size;
        entity.height = sheet.height;
        entity.pose = GetSpawnPose(placed, item, sheet, entity.sprite);
        // A chest (_chkChest, loadroomsprites.asm:251-271): its contents and index
        // (LookupChestContents: RoomEntity::chest_found and chest_index), and if its flag says it
        // was opened (CheckIfChestOpened), opened (_initChest: contents $FF, the opened frame,
        // size and height) unless the room is the refill room, whose bclr clears the flag instead
        // (RefilledChests: the caller's to write)
        if (!item && entity.sprite == rules.chest_sprite)
        {
            if (!placed.chest_index)
            {
                Log(which + " is a chest without a chest_index (its room isn't in the chest table): it holds nothing");
            }
            else
            {
                record.ai_state = *placed.chest_index;
                record.gold = placed.chest_found.value_or(0);
                if (!placed.chest_found)
                {
                    Log(which + "'s chest index " + std::to_string(*placed.chest_index) +
                        " is past the chest table: the game reads the bytes after it, here 0");
                }
                if (state && state->chests.IsSet(*placed.chest_index))
                {
                    if (data.actions && room.info.index == data.actions->chest.refill_room)
                    {
                        refilled_chests.push_back(*placed.chest_index);
                    }
                    else
                    {
                        record.gold = data.actions ? data.actions->chest.opened : 0xFF;
                        entity.pose.frame = rules.chest_opened_frame;
                        entity.size = rules.chest_opened_size;
                        entity.height = rules.chest_opened_height;
                    }
                }
            }
        }
        entity.spawn_hflip = entity.pose.hflip;
        entity.idle_cycle = sprite_frame::HasIdleCycle(sheet.animation_flags);
        entity.animation_flags = sheet.animation_flags;
        CentreWideSprite(entity.position, entity.size, rules.wide_min_size, rules.wide_offset);
        entity.high_priority = IsSpriteHighPriority(room.map, entity.position, entity.size);
        entity.palette = GetPalette(placed, type->second, room);
        // A pose its sheet lacks shows a stand-in, as any later pose's would (ChooseSheetFrame: the
        // drawing logs it); one with no frame to stand in for it isn't drawn, but animates
        if (!ChooseSheetFrame(sheet, entity.pose))
        {
            Log(which + " isn't shown: sprite " + std::to_string(entity.sprite) + " has no frame " +
                std::to_string(entity.pose.frame) + " in animation " + std::to_string(entity.pose.animation) +
                ", nor one to stand in for it");
        }
        entity.drawable = true;

        // Its sprite struct's fields (:52-125, :258, :385-427, :455-470)
        record.graphic = entity.sprite;
        record.size = static_cast<uint8_t>(entity.size);
        record.height = static_cast<uint8_t>(entity.height);
        record.facing = static_cast<uint8_t>(static_cast<int>(placed.position.facing) << 6);
        // InteractFlags (:80-102), a chest's IF_NO_ROTATE alone (:258)
        const bool liftable = !placed.no_pickup;
        if (entity.sprite == rules.chest_sprite)
        {
            record.interact = IF_NO_ROTATE;
        }
        else
        {
            record.interact = static_cast<uint8_t>((placed.hostile ? SpriteBody::IF_HOSTILE : 0) | (liftable ? SpriteBody::IF_LIFTABLE : 0) |
                                                   (placed.has_dialogue ? IF_TALKABLE : 0) | (placed.no_friction ? IF_FRICTIONLESS : 0) |
                                                   (placed.no_rotate || (liftable && placed.speed == 0) ? IF_NO_ROTATE : 0));
        }
        // StateFlags (:395-400), FallRate's no-gravity bit, and _chkStatic's for a sprite that doesn't
        // move and can't be picked up (:385-386, :420-427: BehavParam is still 0 there)
        record.state_flags = static_cast<uint8_t>((placed.invisible ? SpriteBody::SF_HIDDEN : 0) | (placed.not_solid ? SF_NOT_SOLID : 0));
        if (placed.no_gravity || (entity.speed == 0 && !(record.interact & SpriteBody::IF_LIFTABLE)))
        {
            record.fall_rate = FALL_RATE_NO_GRAVITY;
        }
        // A hostile one's stats (GetEnemyStats, :455-459): CF_INVINCIBLE, and its gold
        if (record.interact & SpriteBody::IF_HOSTILE)
        {
            SpriteBody stats;
            stats.combat_flags = record.combat;
            stats.gold = record.gold;
            ApplyEnemyStats(stats, type->second, rules);
            record.combat = stats.combat_flags;
            record.gold = stats.gold;
        }
        save_init();
    }
}

void RoomEntities::ApplyFlagTables(const RoomGraphics& room, const FlagSet* flags)
{
    // CheckRoomFlagsToHideSprites (roomspriteflags.asm:62-166): HideSpriteAtD0 on each entity the
    // visibility and one-time tables name, by index, past the end of the list too
    for (std::size_t index = 0; index < records.size(); ++index)
    {
        if (IsHiddenByFlags(room.entity_flags, static_cast<int>(index), flags))
        {
            HideRecord(records[index]);
        }
    }
    // CheckFlagsToHideMultipleSprites (:177-195): the room's first entry alone (FindNextRoomFlagMatch),
    // and with its flag set, $FFFF over the X:Y of the record it names, which ends the list there:
    // the cleared room's entities from it on are out of the room. With FIX_SPRITE_HIDE
    // (EntitySpawnRules::flag_hides_clear_later_slots) _hideLoop goes on over every later slot, to
    // the 16th, which ends the list at the same record. The two builds differ only once a later
    // write brings the list back past it: a cut tree's HideSprite over the record named (below), or
    // a spawn into the end slot.
    const bool clears_later = !data.rules || data.rules->flag_hides_clear_later_slots;
    const auto check_and_hide = [&](int entity) {
        const auto first = static_cast<std::size_t>(entity);
        for (std::size_t k = first; k < (clears_later ? records.size() : first + 1); ++k)
        {
            records[k].ends_list = true;
        }
    };
    bool pass_ended = false;
    const auto& multiple = room.entity_flags.multiple_entity_hides;
    if (!multiple.empty() && flags && flags->IsSet(multiple.front().flag) &&
        static_cast<std::size_t>(multiple.front().entity) < records.size())
    {
        check_and_hide(multiple.front().entity);
        pass_ended = true;
    }
    // CheckLockedDoorSpriteFlags (:170-173, then _checkAndHide): the same for the room's first
    // locked door (GameRules::FirstLockedDoor). Its flag set (the Key opened it: UnlockDoor), $FFFF
    // over the door's X:Y: the list ends at the door, and it and every later entity are out of the
    // room. A door past the records writes over a cleared slot after the list's end, which changes
    // nothing.
    if (const RoomEntityFlags::FlagEntity* door = GameRules::FirstLockedDoor(room.entity_flags);
        door && flags && flags->IsSet(door->flag) && door->entity >= 0 && static_cast<std::size_t>(door->entity) < records.size())
    {
        check_and_hide(door->entity);
        pass_ended = true;
    }
    // CheckPermanentSwitchFlags (roomspriteflags.asm:201-226): every entry of the room's whose flag
    // is set shows its switch pressed: facing SW, AnimationIndex 4 (its frame and flip as they
    // were), SF_HIDDEN cleared (a parked one stays parked), its script's word cleared (EB_NULL: it
    // runs nothing from now on) and RF_LAYOUT_DIRTY (the load's LoadSprites reloads its tiles)
    for (const auto& entry : room.entity_flags.permanent_switches)
    {
        if (!flags || !flags->IsSet(entry.flag) || entry.entity < 0 || static_cast<std::size_t>(entry.entity) >= records.size())
        {
            continue;
        }
        SpawnRecord& record = records[static_cast<std::size_t>(entry.entity)];
        record.facing = SpriteBody::FACING_SW;
        record.animation_index = PRESSED_SWITCH_ANIMATION_INDEX;
        record.state_flags &= static_cast<uint8_t>(~SpriteBody::SF_HIDDEN);
        record.script.cmd = 0;
        record.script.param = 0;
        record.layout_dirty = true;
    }
    // CheckSacredTreeFlags (:297-323): the room's nth entry, its flag set, HideSprites the nth sprite
    // drawn with the tree's graphic. FindTree (:327-342) counts from the first slot by SpriteGraphic
    // alone: a tree already hidden counts (its graphic stays), and so does one behind the list's end,
    // where it doesn't stop. The $7F7F over a slot that ended the list reopens it, to the next slot
    // that ends it: the later ones if _hideLoop cleared them, or else the room's own end. (With fewer
    // trees than set flags the game scans on past the sprite table, whatever the RAM there holds: no
    // room of any release has fewer, and here nothing is hidden.)
    if (flags && data.rules)
    {
        std::vector<std::size_t> trees;
        for (std::size_t index = 0; index < records.size(); ++index)
        {
            if (records[index].graphic == data.rules->tree_graphic)
            {
                trees.push_back(index);
            }
        }
        for (std::size_t tree = 0; tree < room.entity_flags.sacred_trees.size() && tree < trees.size(); ++tree)
        {
            if (flags->IsSet(room.entity_flags.sacred_trees[tree]))
            {
                HideRecord(records[trees[tree]]);
            }
        }
    }
    // Where _checkAndHide cleared every later slot, the entities after the end are gone for good:
    // Place drops them, unless a tree's HideSprite wrote over one of them behind the end. Without
    // FIX_SPRITE_HIDE (the Japanese release, the beta) the game keeps every later slot as it was,
    // behind the end, and a spawn into the end slot brings them back (FindFreeSpriteSlot takes it;
    // InitSpawnedSprite leaves the next slot's X:Y that isn't zero): Place keeps them (KeptAfterEnd)
    kept_after_end = pass_ended && (!clears_later ||
                                    std::any_of(records.begin() + static_cast<std::ptrdiff_t>(EndOfList(records)), records.end(),
                                                [](const SpawnRecord& record) { return !record.ends_list; }));
}

void RoomEntities::Place(const RoomGraphics& room)
{
    // The walks of the sprite table stop at the end of the list (InitSpritePositions' bmi.s, and
    // every walk after it): the entities after it are out of the room, gone where the load cleared
    // their slots, or kept behind the end where the game keeps them (KeptAfterEnd: their records
    // as the passes left them, the end's included, for a spawn into the end slot to bring back)
    load_end = EndOfList(records);
    entities.resize(kept_after_end ? records.size() : load_end);
    for (std::size_t index = 0; index < entities.size(); ++index)
    {
        Entity& entity = entities[index];
        const SpawnRecord& record = records[index];
        entity.hidden_by_flags = record.hidden_by_flags;
        entity.hidden_by_items = record.hidden_by_items;
        entity.parked = record.parked != SpriteBody::Parked::NO && !record.hidden_by_flags;
        // A room action's retype: drawn as its record now says, its pose as it spawned (a pressed
        // switch's RF_LAYOUT_DIRTY draws it as its record says too: its own sprite)
        if (record.layout_dirty)
        {
            Retype(index, room);
        }
        if (!entity.drawable)
        {
            continue;
        }
        entity.hidden = record.state_flags & SpriteBody::SF_HIDDEN;
        // Its facing as its record has it, posed for it where a room action set it
        // (SetSpriteRotationAnimFlags, parked or not); a retype's RotationAndSize doesn't pose it
        entity.position.facing = static_cast<Facing>(record.facing >> 6);
        if (record.pose_refresh)
        {
            SetRotationPose(index);
        }
        // A pressed switch's AnimationIndex (CheckPermanentSwitchFlags, after the room actions)
        if (record.animation_index)
        {
            entity.pose.animation = *record.animation_index / ANIMATION_INDEX_STEP;
        }
        // Where its record has it, unless parked (one hidden is drawn where it spawned, if at all)
        if (record.parked != SpriteBody::Parked::NO)
        {
            continue;
        }
        if (record.x != entity.position.x || record.y != entity.position.y || record.sub_x != entity.position.sub_x ||
            record.sub_y != entity.position.sub_y || record.z != entity.position.z)
        {
            entity.position.x = record.x;
            entity.position.y = record.y;
            entity.position.sub_x = record.sub_x;
            entity.position.sub_y = record.sub_y;
            entity.position.z = record.z;
            entity.high_priority = IsSpriteHighPriority(room.map, entity.position, entity.size);
        }
    }
    // InitRoomSpriteGfx's tile slots (_roomLoadSprite, spriterender.asm:256-275), in slot order:
    // one whose TileCopySource has bit 4 (tile_copy) takes the VRAM tiles of its copy_source's slot
    // (TileSource's low bits: that sprite's own slot, or the one it took in turn), the rest a slot of
    // their own. The slot's andi.w #$F800 comes first, so one that names itself takes tile 0 (here
    // its own slot: the tileset's tiles it overwrites there aren't kept), and one that names a later
    // sprite, or one past the end of the list, takes what that sprite's TileSource held from before
    // (none in any release: here its own slot).
    room_tile_owners.resize(entities.size());
    for (std::size_t index = 0; index < entities.size(); ++index)
    {
        room_tile_owners[index] = index;
        if (index < room.entities.size() && room.entities[index].tile_copy)
        {
            const auto source = static_cast<std::size_t>(room.entities[index].copy_source);
            if (source < index)
            {
                room_tile_owners[index] = room_tile_owners[source];
            }
        }
    }
    // (InitRoomSpriteGfx's dbmi: none behind the end)
    LoadAllSpriteTiles(load_end);
}

void RoomEntities::LoadAllSpriteTiles(std::size_t count, const RoomMap* map)
{
    // _roomLoadSprite gives the slots out again by index and TileCopySource (a swap's exchanged
    // TileSources undone: andi.w #$F800 keeps the line, flip and priority bits alone)
    tile_owners = room_tile_owners;
    // _loadAllSpriteFrames over the draw list InitRoomSpriteGfx makes in slot order: every sprite to
    // the end of the list, hidden or parked too, loads its frame into its slot, the last of a slot's
    // sprites the one it holds; each builds its own pieces from its own frame, and its entry through
    // _rebuild (BuildVdpSpriteEntry: its priority worked out again)
    loaded_tiles.assign(entities.size(), std::nullopt);
    for (std::size_t index = 0; index < entities.size() && index < count; ++index)
    {
        Entity& entity = entities[index];
        entity.tiles_reload = false;
        if (entity.drawable)
        {
            LoadSpriteTiles(index);
            if (map)
            {
                RebuildPriority(index, *map);
            }
        }
    }
}

void RoomEntities::StopCompressedRotating(SpriteList& bodies, std::size_t count) const
{
    for (std::size_t index = 0; index < entities.size() && index < count && index + 1 < bodies.size(); ++index)
    {
        const Entity& entity = entities[index];
        if (entity.drawable && entity.sheet && entity.built && entity.sheet->IsCompressed(*entity.built))
        {
            bodies[index + 1].interact |= IF_NO_ROTATE;
        }
    }
}

void RoomEntities::RebuildPriority(std::size_t index, const RoomMap& map)
{
    Entity& entity = entities.at(index);
    entity.high_priority = IsSpriteHighPriority(map, entity.position, entity.size);
}

void RoomEntities::SwapAppearance(std::size_t a, std::size_t b, SpriteList& bodies)
{
    if (a >= entities.size() || b >= entities.size() || a + 1 >= bodies.size() || b + 1 >= bodies.size())
    {
        throw std::out_of_range("an appearance swap past the room's entities");
    }
    if (a == b)
    {
        return;
    }
    using std::swap;
    // The piece buffers (the frame built, with the priority stored in its first piece) and the
    // struct's words: RotationAndSize:Height, TileSource (the line, the tile slot), AnimCtrl:
    // SpriteGraphic, AnimationIndex..AnimationFrame1, SpriteType, Pad6E:AnimFlags
    Entity& x = entities[a];
    Entity& y = entities[b];
    swap(x.built, y.built);
    swap(x.checked, y.checked);
    swap(x.high_priority, y.high_priority);
    swap(x.size, y.size);
    swap(x.height, y.height);
    swap(x.position.facing, y.position.facing);
    swap(x.palette, y.palette);
    swap(x.own_tiles, y.own_tiles);
    swap(x.drawable, y.drawable);
    swap(x.sprite, y.sprite);
    swap(x.sheet, y.sheet);
    swap(x.animates, y.animates);
    swap(x.frame_dirty, y.frame_dirty);
    swap(x.tiles_reload, y.tiles_reload);
    swap(x.pose, y.pose);
    swap(x.animation_flags, y.animation_flags);
    swap(x.idle_cycle, y.idle_cycle);
    const uint16_t type_a = x.type;
    x.type = static_cast<uint16_t>((x.type & 0x300) | (y.type & 0xFF));
    y.type = static_cast<uint16_t>((y.type & 0x300) | (type_a & 0xFF));
    if (tile_owners.size() < entities.size())
    {
        for (std::size_t k = tile_owners.size(); k < entities.size(); ++k)
        {
            tile_owners.push_back(k);
        }
    }
    swap(tile_owners[a], tile_owners[b]);
    if (unglowed.size() < entities.size())
    {
        unglowed.resize(entities.size());
    }
    swap(unglowed[a], unglowed[b]);
    if (a < records.size() && b < records.size())
    {
        SpawnRecord& p = records[a];
        SpawnRecord& q = records[b];
        swap(p.graphic, q.graphic);
        swap(p.size, q.size);
        swap(p.height, q.height);
        swap(p.palette, q.palette);
        const uint16_t record_type = p.type;
        p.type = static_cast<uint16_t>((p.type & 0x300) | (q.type & 0xFF));
        q.type = static_cast<uint16_t>((q.type & 0x300) | (record_type & 0xFF));
    }
    SpriteBody& s = bodies[a + 1];
    SpriteBody& t = bodies[b + 1];
    swap(s.size, t.size);
    swap(s.height, t.height);
    swap(s.facing, t.facing);
    swap(s.graphic, t.graphic);
    swap(s.sprite_type, t.sprite_type);
    swap(s.anim_ctrl, t.anim_ctrl);
}

namespace
{
    bool SamePose(const std::optional<SpritePose>& a, const SpritePose& b)
    {
        return a && a->animation == b.animation && a->frame == b.frame && a->hflip == b.hflip;
    }
}

void RoomEntities::LoadSpriteTiles(std::size_t index)
{
    Entity& entity = entities.at(index);
    entity.built = entity.pose;
    entity.checked = entity.pose;
    if (entity.own_tiles)
    {
        return;
    }
    const std::size_t owner = TileOwner(index);
    if (loaded_tiles.size() <= owner)
    {
        loaded_tiles.resize(owner + 1);
    }
    loaded_tiles[owner] = LoadedTiles{entity.sprite, entity.pose};
}

std::size_t RoomEntities::TileOwner(std::size_t index) const
{
    return index < tile_owners.size() ? tile_owners[index] : index;
}

bool RoomEntities::SharesTiles(std::size_t index) const
{
    const std::size_t owner = TileOwner(index);
    for (std::size_t other = 0; other < tile_owners.size(); ++other)
    {
        if (other != index && tile_owners[other] == owner)
        {
            return true;
        }
    }
    return false;
}

bool RoomEntities::TilesToReload(std::size_t index) const
{
    const Entity& entity = entities.at(index);
    // AC_FRAME_DIRTY as the frame's update left it (or as a command set it, outside the game loop);
    // and a pose the engine set without the game's mark (an enemy AI's) since LoadSprites last took
    // its mark: the game marks those (AC_FRAME_DIRTY), so its LoadSprites reloads them if it lists
    // them
    return entity.tiles_reload || entity.frame_dirty || !SamePose(entity.checked, entity.pose);
}

void RoomEntities::ReloadSpriteTiles(const std::vector<std::size_t>& reloaded, const std::vector<bool>& kept, std::size_t count)
{
    // _frameLoadSprite for each listed sprite that reloads, in the order LoadSpriteFrames walks the
    // sorted draw list: the last of a slot's the one it holds. LoadSprites leaves every AC_FRAME_DIRTY
    // clear but a hidden one's it lists (see frame_dirty), which isn't reloaded: one it doesn't list
    // (culled, hidden) loses its mark without a reload (_clrAnimBit), so the frame it has then isn't
    // loaded later, as it comes back in, unless it is marked again.
    for (const std::size_t index : reloaded)
    {
        if (index < entities.size() && entities[index].drawable)
        {
            LoadSpriteTiles(index);
        }
    }
    for (std::size_t index = 0; index < entities.size() && index < count; ++index)
    {
        Entity& entity = entities[index];
        entity.tiles_reload = false;
        if (index >= kept.size() || !kept[index])
        {
            entity.checked = entity.pose;
        }
    }
}

SpritePose RoomEntities::GetShownPose(std::size_t index, bool in_window) const
{
    const Entity& entity = entities.at(index);
    // Only a slot shared shows another's frame: every other sprite is drawn in its own pose (the
    // engine's frames show as they change, whatever the game's marks), and so is a spawn (its tiles
    // its own) and one shown in a bigger view than the game's, out of its window, whose pose isn't
    // the one it built (a walker culled); in the window one shows its slot's frame, which may not
    // be its own (a frame it changed to culled, which LoadSprites didn't load: Entity::checked)
    if (entity.own_tiles || (!in_window && !SamePose(entity.built, entity.pose)) || !SharesTiles(index))
    {
        return entity.pose;
    }
    const std::size_t owner = TileOwner(index);
    const LoadedTiles* loaded = owner < loaded_tiles.size() && loaded_tiles[owner] ? &*loaded_tiles[owner] : nullptr;
    // The slot's tiles in its pieces (the engine draws whole frames: the loaded one, the same
    // sprite's, in its own flip); another sprite's tiles there (a drop, a retype) aren't drawn so:
    // its own frame
    if (!loaded || loaded->sprite != entity.sprite)
    {
        return entity.pose;
    }
    SpritePose shown = loaded->pose;
    shown.hflip = entity.pose.hflip;
    return shown;
}

void RoomEntities::Retype(std::size_t index, const RoomGraphics& room)
{
    Entity& entity = entities.at(index);
    const SpawnRecord& record = records.at(index);
    const std::string which = (room.info.name.empty() ? "room " + std::to_string(room.info.index) : room.info.name) +
                              "'s entity " + std::to_string(index);
    // InitRoomSpriteGfx and LoadSprites draw it with its SpriteGraphic (RF_LAYOUT_DIRTY reloads its
    // tiles), InitSpritePalettes loads the palette its SpriteType has in the line its TileSource
    // selects (spritepaletteload.asm:21-50), InitSpritePositions takes its size and height: all
    // after CheckFlags. Its pose, AnimFlags, stats and script stay as it spawned.
    entity.sprite = record.graphic;
    entity.sheet = data.sheets ? data.sheets(entity.sprite) : nullptr;
    if (!entity.sheet)
    {
        entity.drawable = false;
        Log(which + " isn't shown: a room action draws it with sprite " + std::to_string(entity.sprite) + ", which can't be read");
        return;
    }
    entity.drawable = true;
    entity.size = record.size;
    entity.height = record.height;
    // Its palette line the record's (palette select 3); the palette looked up by its new type
    RoomEntity placed = index < room.entities.size() ? room.entities[index] : RoomEntity{};
    placed.palette = record.palette;
    const auto type = data.types->find(record.type);
    if (type == data.types->end())
    {
        // GetSpritePalette finds nothing for it in SpritePaletteLUT: none is loaded
        Log(which + " is drawn without its own colours: a room action makes it entity type " + std::to_string(record.type) +
            ", which isn't in entities/entities.yaml");
    }
    entity.palette = GetPalette(placed, type != data.types->end() ? type->second : EntityType{}, room);
    if (!ChooseSheetFrame(*entity.sheet, entity.pose))
    {
        Log(which + " isn't shown: sprite " + std::to_string(entity.sprite) + " has no frame " + std::to_string(entity.pose.frame) +
            " in animation " + std::to_string(entity.pose.animation) + ", nor one to stand in for it");
    }
}

void RoomEntities::BecomeLoot(std::size_t index, const SpriteBody& body)
{
    Entity& entity = entities.at(index);
    entity.sprite = body.graphic;
    entity.sheet = data.sheets ? data.sheets(entity.sprite) : nullptr;
    entity.size = body.size;
    entity.height = body.height;
    entity.palette = SpritePaletteRef::Player();
    entity.pose = SpritePose{};
    entity.no_rotate = true;
    entity.alt_bank = false;
    entity.walk_backwards = false;
    entity.no_draw = false;
    entity.frame_dirty = true;
    if (!entity.sheet)
    {
        entity.drawable = false;
        Log("A dropped item isn't shown: its sprite " + std::to_string(entity.sprite) + " can't be read");
        return;
    }
    entity.drawable = true;
    entity.animation_flags = entity.sheet->animation_flags;
    entity.idle_cycle = sprite_frame::HasIdleCycle(entity.animation_flags);
    if (!ChooseSheetFrame(*entity.sheet, entity.pose))
    {
        Log("A dropped item isn't shown: sprite " + std::to_string(entity.sprite) + " has no first frame");
    }
}

void RoomEntities::Clear()
{
    entities.clear();
    records.clear();
    palettes.clear();
    projectile_palette.reset();
    line1_colours.reset();
    line3_low.reset(); // (CB12B)
    unglowed.clear();
    displaced.clear();
    burn_palette.reset();
    refilled_chests.clear();
    life_stock_without_flag = false;
    life_stock_alarms = 0;
    kept_after_end = false;
    load_end = SIZE_MAX;
    tile_owners.clear();
    room_tile_owners.clear();
    loaded_tiles.clear();
}

bool RoomEntities::OnTick(SpriteList& bodies, const std::vector<uint16_t>* previous_actions)
{
    // UpdateSpriteFrame (sprite_frame::Update) for each entity but those parked out of the room
    // (UpdateFrames skips them at X $7F: the flag tables hid them, or a pit took them), for what it did
    // this frame and the last. A hurt one's flicker (IF_NO_DRAW) is its body's; the idle and walk
    // cycles' count (AnimPhase) is too, which enemy AI uses as well (Sync brings it, and it goes back
    // to the body). A pose a command reset (frame_dirty) is reset here, and LoadSprites, after the
    // update, clears every sprite's mark (spriterender.asm:177-186, :340-344), parked or not, but a
    // hidden one's that it lists for RF_LAYOUT_DIRTY (see frame_dirty).
    const uint8_t hurt_flicker_mask = data.actions ? data.actions->sprite.hurt_flicker_mask : SpriteBody::RF_HIT_EFFECT;
    const auto load_sprites = [&bodies](Entity& entity, std::size_t index)
    {
        const SpriteBody* body = index + 1 < bodies.size() ? &bodies[index + 1] : nullptr;
        if (!body || !body->layout_dirty || !(body->state_flags & SpriteBody::SF_HIDDEN))
        {
            // (Which LoadSprites reads first: ReloadSpriteTiles)
            entity.tiles_reload = entity.tiles_reload || entity.frame_dirty;
            entity.frame_dirty = false;
        }
    };
    bool changed = false;
    for (std::size_t index = 0; index < entities.size(); ++index)
    {
        // To the list's end (UpdateFrames' bmi, spriteanimation.asm:9; LoadSprites' too): the
        // entities after it keep their poses and marks
        if (index + 1 < bodies.size() && PastListEnd(bodies, index + 1))
        {
            break;
        }
        Entity& entity = entities[index];
        if (!entity.drawable || entity.hidden_by_flags || entity.parked)
        {
            load_sprites(entity, index);
            continue;
        }
        SpriteBody* body = index + 1 < bodies.size() ? &bodies[index + 1] : nullptr;
        const SpritePose before = entity.pose;
        sprite_frame::AnimatedSprite sprite;
        sprite.pose = entity.pose;
        sprite.phase = entity.phase;
        // (CB9) Its PrevAction (UpdateSpriteFrame's d2) is the body's as the frame left it: an enemy AI
        // writes it (a mushroom's rise, a mimic's leap, a ghost's respawn: $FFFF)
        sprite.previous = previous_actions && index + 1 < previous_actions->size() ? (*previous_actions)[index + 1]
                                                                                    : entity.previous_action;
        sprite.frame_dirty = entity.frame_dirty;
        sprite.action = entity.action;
        sprite.speed = entity.speed;
        sprite.flags = entity.animation_flags;
        sprite.facing = entity.position.facing;
        sprite.animates = entity.animates; // (CB12A)
        sprite.no_rotate = entity.no_rotate;
        sprite.alt_bank = entity.alt_bank;
        sprite.walk_backwards = entity.walk_backwards;
        if (body)
        {
            sprite.hurt = body->interact & SpriteBody::IF_HURT;
            sprite.no_draw = body->interact & SpriteBody::IF_NO_DRAW;
            sprite.render_flags = body->hit_effect;
        }
        const bool was_no_draw = sprite.no_draw;
        sprite_frame::Update(sprite, hurt_flicker_mask);
        entity.pose = sprite.pose;
        entity.phase = sprite.phase;
        entity.previous_action = sprite.previous;
        entity.frame_dirty = sprite.frame_dirty;
        if (body)
        {
            if (sprite.no_draw != was_no_draw)
            {
                body->interact ^= SpriteBody::IF_NO_DRAW;
                entity.no_draw = sprite.no_draw;
            }
            if (sprite.animates)
            {
                body->anim_phase = sprite.phase;
            }
            if (sprite.previous != sprite.action)
            {
                body->prev_action = sprite.previous; // The pick-up pose cleared it
            }
        }
        // LoadSprites, after the update, clears the mark (spriterender.asm:177-186, :340-344)
        load_sprites(entity, index);
        changed = changed || entity.pose.animation != before.animation || entity.pose.frame != before.frame ||
                  entity.pose.hflip != before.hflip;
    }
    return changed;
}

SpriteBody RoomEntities::GetBody(std::size_t index, const RoomGraphics& room, const CollisionRules& rules) const
{
    const Entity& entity = entities.at(index);
    const SpawnRecord& record = records.at(index);
    SpriteBody body;
    body.box.z = record.z;
    // (CB10) SpriteType: the Dialogue word's low byte, the type as CheckFlags' retypes left it
    body.sprite_type = static_cast<uint8_t>(record.type & 0xFF);
    const auto cells = [&map = room.map](int x, int y) { return map.GetHeightmapCell(x, y); };
    // Behind the load's end of the list (LoadEnd: a release that keeps the slots after a flag pass's
    // end): InitSpritePositions stopped before it (loadroomsprites.asm:555-557), so CalcSpriteHitbox
    // never ran: CentreX, CentreY, the box, HitBoxZEnd and GroundHeight are ClearSpriteTable's zeros
    // under the record's X, Y and Z (its SubX and SubY, which the body keeps only in its centre's low
    // bits, read 0 here); a record that ends the list ends it here too ($FFFF over its X:Y, the rest of
    // its bytes as they were)
    const bool behind = index >= load_end;
    const auto ended = [&record, behind](SpriteBody& b) {
        b.list_end = behind && record.ends_list;
        return b;
    };
    if (!entity.sheet || !data.rules)
    {
        // Its size is unknown: out of every test (it isn't drawn either)
        if (!behind)
        {
            CalcSpriteHitbox(body, entity.position.x, entity.position.y, entity.position.sub_x, entity.position.sub_y, cells, rules);
        }
        HideSprite(body);
        return ended(body);
    }
    const EntitySpawnRules& spawn = *data.rules;
    // The record's fields (Spawn), its facing and speed (RotationAndSize, Speed: :52-70, :121-125)
    body.graphic = record.graphic;
    body.size = record.size;
    body.height = record.height;
    body.interact = record.interact;
    body.state_flags = record.state_flags;
    body.fall_rate = record.fall_rate;
    body.combat_flags = record.combat;
    body.gold = record.gold;
    body.ai_state = record.ai_state;
    body.facing = record.facing;
    body.speed = entity.speed;
    // RF_LAYOUT_DIRTY: a room action's retype set it
    body.layout_dirty = record.layout_dirty;
    // A hostile one's stats (GetEnemyStats, :455-459): its health, defence, gold, AttackStrength,
    // drop, and whether it is permanent, by the type it spawned as (InitialiseSprites looks them up
    // before CheckFlags). Its CombatFlags are the record's, CF_INVINCIBLE as Spawn's GetEnemyStats
    // set it: a room action's facing on an ambush sprite has since cleared it (_initAmbush's
    // move.b #$40,CombatFlags: CF_ALT_ANIM_BANK alone)
    if ((body.interact & SpriteBody::IF_HOSTILE) && data.types)
    {
        const auto type = data.types->find(entity.type);
        if (type != data.types->end())
        {
            ApplyEnemyStats(body, type->second, spawn);
            body.combat_flags = record.combat;
        }
    }
    // MaxHealth, for every sprite, from its CurrentHealth as InitialiseSprites left it
    // (_saveInitState, :537): 0 for one that isn't hostile
    body.max_health = body.health;
    // InitSpritePositions skips a sprite at X $7F (:559-560): a hidden one's box is never worked
    // out, left as ClearSpriteTable's zeros under HideSprite's $7F bytes (MoveSpriteOffscreen: its
    // SF_HIDDEN is the record's), its z as the room has it. An item the item rules hid has only its X
    // byte at $7F (move.b #$7F,X(a1), :162, :189): its Y byte the record's, no SF_HIDDEN, and likewise
    // no box. Anything else gets its box where it stands (InitSpritePositions, :551-598,
    // CalcSpriteHitbox).
    if (record.parked == SpriteBody::Parked::XY)
    {
        MoveSpriteOffscreen(body);
        return ended(body);
    }
    if (record.parked == SpriteBody::Parked::X)
    {
        // Its Y byte $7F too (X:Y $7F7F written by bytes: a mod's Lua at spawn), parked by Y as well,
        // which FindSpritesUnderneath tests (cmpi.b #$7F, playermovement.asm:1166), its box none still
        body.parked = record.y == ITEM_PARKED_CELL ? SpriteBody::Parked::XY : SpriteBody::Parked::X;
        body.cell_x = ITEM_PARKED_CELL;
        body.cell_y = record.y;
        return ended(body);
    }
    if (behind)
    {
        body.cell_x = record.x;
        body.cell_y = record.y;
        return ended(body);
    }
    CalcSpriteHitbox(body, record.x, record.y, record.sub_x, record.sub_y, cells, rules);
    return body;
}

void RoomEntities::SetPose(std::size_t index, const SpritePose& pose, std::optional<uint8_t> facing)
{
    Entity& entity = entities.at(index);
    entity.pose = pose;
    if (facing)
    {
        entity.position.facing = static_cast<Facing>(*facing >> 6);
    }
    // The LoadSprites after it shows it (reloads its tiles) and clears AC_FRAME_DIRTY: the next
    // update doesn't reset it
    entity.frame_dirty = false;
    entity.tiles_reload = true;
    if (entity.sheet && !ChooseSheetFrame(*entity.sheet, entity.pose))
    {
        Log("Entity " + std::to_string(index) + " has no frame " + std::to_string(pose.frame) + " in animation " +
            std::to_string(pose.animation) + " to show");
    }
}

void RoomEntities::SetRotationPose(std::size_t index, std::optional<Facing> pose_facing)
{
    Entity& entity = entities.at(index);
    if (!entity.sheet || !data.rules)
    {
        return;
    }
    // SetSpriteRotationAnimFlags (loadroomsprites.asm:283-326). A sprite given an ambush pose (the
    // spawn rules' poses that don't flip with facing: the mimic's and the mushroom's) takes it again,
    // its flip as it was (_initAmbush, :299-312: its CombatFlags are EntityBehaviours'). The ghost's
    // pose isn't this function's (InitSpritePositions sets it at spawn alone).
    const EntitySpawnRules& rules = *data.rules;
    const auto special = rules.spawn_poses.find(entity.sprite);
    if (special != rules.spawn_poses.end() && !special->second.flip_with_facing)
    {
        entity.pose.animation = special->second.animation;
        entity.pose.frame = special->second.frame;
        return;
    }
    // Away from the camera or towards it unless it keeps to one orientation, the animation offset,
    // frame 0, and mirrored by its facing unless its sprite keeps to one orientation (AF_SINGLE_ORIENT:
    // its flip left as it was) (:284-296, :316-324)
    const uint8_t flags = entity.animation_flags;
    const Facing facing = pose_facing.value_or(entity.position.facing);
    entity.pose.animation = IsFacingCamera(facing) && !entity.no_rotate ? 1 : 0;
    if (flags == rules.animation_offset_flags)
    {
        entity.pose.animation += rules.animation_offset;
    }
    entity.pose.frame = 0;
    if (!(flags & SpriteSheet::ANIM_NO_ROTATE))
    {
        entity.pose.hflip = IsMirroredFacing(facing);
    }
}

std::pair<SpritePose, bool> RoomEntities::RotationPoseFor(std::size_t index, Facing way, bool no_rotate, const SpritePose& from) const
{
    const Entity& entity = entities.at(index);
    if (!entity.sheet || !data.rules)
    {
        return {from, false};
    }
    return RotationPose(*data.rules, entity.sprite, entity.animation_flags, way, no_rotate, from);
}

std::pair<SpritePose, bool> RoomEntities::RotationPose(const EntitySpawnRules& rules, uint8_t graphic, uint8_t flags, Facing way,
                                                       bool no_rotate, const SpritePose& from)
{
    SpritePose pose = from;
    // As SetRotationPose: the ambush pose (its flip as it was), else away from the camera or towards
    // it unless IF_NO_ROTATE, the animation offset, frame 0, mirrored by the way unless the sprite
    // keeps to one orientation
    const auto special = rules.spawn_poses.find(graphic);
    if (special != rules.spawn_poses.end() && !special->second.flip_with_facing)
    {
        pose.animation = special->second.animation;
        pose.frame = special->second.frame;
        return {pose, true};
    }
    pose.animation = IsFacingCamera(way) && !no_rotate ? 1 : 0;
    if (flags == rules.animation_offset_flags)
    {
        pose.animation += rules.animation_offset;
    }
    pose.frame = 0;
    if (!(flags & SpriteSheet::ANIM_NO_ROTATE))
    {
        pose.hflip = IsMirroredFacing(way);
    }
    return {pose, false};
}

void RoomEntities::SetAiPose(std::size_t index, const SpritePose& pose)
{
    Entity& entity = entities.at(index);
    entity.pose = pose;
    if (entity.sheet && !ChooseSheetFrame(*entity.sheet, entity.pose))
    {
        Log("Entity " + std::to_string(index) + " has no frame " + std::to_string(pose.frame) + " in animation " +
            std::to_string(pose.animation) + " to show");
    }
}

void RoomEntities::FlipAsSpawned(std::size_t index)
{
    Entity& entity = entities.at(index);
    entity.pose.hflip = entity.pose.hflip || entity.spawn_hflip;
}

void RoomEntities::RestartAnimation(std::size_t index)
{
    Entity& entity = entities.at(index);
    entity.pose.animation = 0;
    entity.pose.frame = 0;
    entity.previous_action = sprite_frame::ACTION_NONE;
    entity.frame_dirty = false;
}

void RoomEntities::SetAnimationFlags(std::size_t index, uint8_t flags)
{
    Entity& entity = entities.at(index);
    entity.animation_flags = flags;
    entity.idle_cycle = sprite_frame::HasIdleCycle(flags);
}

void RoomEntities::Sync(std::size_t index, const SpriteBody& body, const RoomMap& map, bool reset_pose)
{
    Entity& entity = entities.at(index);
    entity.parked = body.parked != SpriteBody::Parked::NO;
    entity.action = body.action;
    entity.speed = body.speed;
    entity.no_rotate = body.interact & SpriteBody::IF_NO_ROTATE;
    entity.position.facing = static_cast<Facing>(body.facing >> 6);
    entity.frame_dirty = entity.frame_dirty || reset_pose;
    entity.no_draw = body.interact & SpriteBody::IF_NO_DRAW;
    entity.walk_backwards = body.combat_flags & SpriteBody::CF_WALK_BACKWARDS;
    entity.animates = (body.anim_ctrl & 0x7F) != 0; // (CB12A) AnimCtrl's low bits
    // (CB9) CF_ALT_ANIM_BANK as the body has it: an ambusher's AI sets and clears it (a mushroom's
    // disguise, a mimic's), and UpdateSpriteFrame reads it each frame (:100, :167, :224, :303)
    entity.alt_bank = body.combat_flags & SpriteBody::CF_ALT_ANIM_BANK;
    // AnimPhase: the body's (enemy AI's writes to it this frame), which OnTick steps on
    entity.phase = body.anim_phase;
    // RefreshSpriteFacing posed it at once (SetSpriteRotationAnimFlags), which UpdateFrames' reset
    // (frame_dirty) stands for, but UpdateFrames skips a parked sprite (a turn, then DespawnEntity)
    if (reset_pose && (entity.parked || entity.hidden_by_flags))
    {
        SetRotationPose(index);
    }
    if (entity.parked || !entity.sheet)
    {
        return;
    }
    // Shown or not (StateFlags' SF_HIDDEN, which ResetToInitParams sets and clears)
    entity.hidden = body.state_flags & SpriteBody::SF_HIDDEN;
    // Where it is: its centre, and z (X and Y are only drawn from the centre: ProjectSpriteToScreen)
    EntityPosition position = entity.position;
    position.x = body.centre_x >> 4;
    position.sub_x = body.centre_x & 0x0F;
    position.y = body.centre_y >> 4;
    position.sub_y = body.centre_y & 0x0F;
    position.z = body.box.z;
    if (position.x != entity.position.x || position.y != entity.position.y || position.sub_x != entity.position.sub_x ||
        position.sub_y != entity.position.sub_y || position.z != entity.position.z)
    {
        entity.position = position;
        entity.high_priority = IsSpriteHighPriority(map, entity.position, entity.size);
    }
}
