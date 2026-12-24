#include "RoomEntities.h"

#include "EnemyStats.h"
#include "state/GameRules.h"

#include <optional>
#include <utility>
#include <vector>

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

    // The poses UpdateSpriteFrame picks (spriteanimation.asm), as SpritePose counts animations: the
    // idle pose's (_resetFrame: 0, or 2 for the second bank or a sprite with dedicated idle frames,
    // AnimationIndex $08), and the jump's (LoadJumpAnimFrame: 4, or 8 with full animations,
    // AnimationIndex $10 and $20), each the first of a pair, the second facing the camera
    constexpr std::size_t IDLE_ANIMATION = 0;
    constexpr std::size_t IDLE_ANIMATION_ALT = 2;
    constexpr std::size_t JUMP_ANIMATION = 4;
    constexpr std::size_t JUMP_ANIMATION_FULL = 8;
    // The walk cycles (LoadWalkAnimFrame, spriteanimation.asm:197-301): the first animation of the
    // pair (AnimationIndex / 4: _walk8's $0008; _walk4's $0018 and _walk2's $0008 in the other bank,
    // CF_ALT_ANIM_BANK), the frame mask (as AnimationFrame * 4 has it: 8, 4 or 2 frames), and the
    // step a sprite with no speed takes (twice a speed, for eight frames)
    constexpr std::size_t WALK_ANIMATION_FULL = 2;
    constexpr std::size_t WALK_ANIMATION_ALT = 6;
    constexpr std::size_t WALK_ANIMATION_TWO_ALT = 2;
    constexpr uint8_t WALK_FRAMES_FULL = 0x1C;
    constexpr uint8_t WALK_FRAMES_FOUR = 0x0C;
    constexpr uint8_t WALK_FRAMES_TWO = 0x04;
    constexpr uint8_t WALK_STEP_FULL = 4;
    constexpr uint8_t WALK_STEP = 2;
    // Its phase starts again here on a change of direction, and the frame steps on each time it
    // has passed this
    constexpr uint8_t WALK_PHASE_START = 0x08;
    constexpr uint8_t WALK_PHASE_MASK = 0x07;
    constexpr uint16_t ACT_WALK_MASK = SpriteBody::ACT_WALK_MASK;
    // QueuedAction's bits (actions.inc): falling or jumping (ACT_AIR_MASK)
    constexpr uint16_t ACT_AIR_MASK = SpriteBody::ACT_FALL | SpriteBody::ACT_JUMP;
    // PrevAction as ResetToInitParams leaves it (move.w #$FFFF): no action's
    constexpr uint16_t ACTION_NONE = 0xFFFF;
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
    // The facing turned round (eori.b #DIR_FLIP)
    Facing Round(Facing facing)
    {
        constexpr int FACINGS = 4;
        return static_cast<Facing>((static_cast<int>(facing) + FACINGS / 2) % FACINGS);
    }

    // The first or the second of a pair of animations, mirrored or not, for a facing (GetRotatedFrame
    // and GetRotatedAnimIdx, spriteanimation.asm): north-east the first, south-west the second;
    // south-east the second and north-west the first, mirrored
    void SetRotatedPose(SpritePose& pose, std::size_t first, Facing facing)
    {
        pose.animation = IsFacingCamera(facing) ? first + 1 : first;
        pose.hflip = IsMirroredFacing(facing);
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
        record.palette = static_cast<uint8_t>(placed.palette & 3);
        record.script = scripts[index];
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
                                                          record.height, record.graphic, record.interact, record.z, record.combat};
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
        }
        entity.size = sheet.size;
        entity.height = sheet.height;
        entity.pose = GetSpawnPose(placed, item, sheet, entity.sprite);
        entity.spawn_hflip = entity.pose.hflip;
        entity.idle_cycle = (sheet.animation_flags & SpriteSheet::ANIM_ONE_IDLE_FRAME) == 0;
        entity.animation_flags = sheet.animation_flags;
        CentreWideSprite(entity.position, sheet.size, rules.wide_min_size, rules.wide_offset);
        entity.high_priority = IsSpriteHighPriority(room.map, entity.position, sheet.size);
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
        // A hostile one's stats (GetEnemyStats, :455-459): CF_INVINCIBLE
        if (record.interact & SpriteBody::IF_HOSTILE)
        {
            SpriteBody stats;
            ApplyEnemyStats(stats, type->second, rules);
            record.combat = stats.combat_flags;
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
    // the cleared room's entities from it on are gone. (With FIX_SPRITE_HIDE the game writes $FFFF
    // over every later slot too, which ends the list at the same record. The two builds differ only
    // once a later write brings the list back past it: a HideSprite of the record named, which
    // CheckSacredTreeFlags could make, and the engine doesn't apply the locked doors, the switches or
    // the sacred trees yet: RoomEntityFlags.)
    const auto& multiple = room.entity_flags.multiple_entity_hides;
    if (!multiple.empty() && flags && flags->IsSet(multiple.front().flag) &&
        static_cast<std::size_t>(multiple.front().entity) < records.size())
    {
        records[static_cast<std::size_t>(multiple.front().entity)].ends_list = true;
    }
}

void RoomEntities::Place(const RoomGraphics& room)
{
    // The walks of the sprite table stop at the end of the list (InitSpritePositions' bmi.s, and
    // every walk after it): the entities after it are out of the room
    entities.resize(EndOfList(records));
    for (std::size_t index = 0; index < entities.size(); ++index)
    {
        Entity& entity = entities[index];
        const SpawnRecord& record = records[index];
        entity.hidden_by_flags = record.hidden_by_flags;
        entity.hidden_by_items = record.hidden_by_items;
        entity.parked = record.parked != SpriteBody::Parked::NO && !record.hidden_by_flags;
        // A room action's retype: drawn as its record now says, its pose as it spawned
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

void RoomEntities::Clear()
{
    entities.clear();
    records.clear();
    palettes.clear();
    life_stock_without_flag = false;
    life_stock_alarms = 0;
}

bool RoomEntities::OnTick(const SpriteList& bodies)
{
    // UpdateSpriteFrame (spriteanimation.asm:32-133, :172-301, :366-415) for each entity but those
    // parked out of the room (UpdateFrames skips them at X $7F: the flag tables hid them, or a pit
    // took them), for what it did this frame and the last: no attacking, damage or pick-up poses
    // yet. A pose a command reset (frame_dirty) is reset here, and LoadSprites, after the update,
    // clears every sprite's mark (spriterender.asm:177-186, :340-344), parked or not, but a hidden
    // one's that it lists for RF_LAYOUT_DIRTY (see frame_dirty).
    const auto load_sprites = [&bodies](Entity& entity, std::size_t index)
    {
        const SpriteBody* body = index + 1 < bodies.size() ? &bodies[index + 1] : nullptr;
        if (!body || !body->layout_dirty || !(body->state_flags & SpriteBody::SF_HIDDEN))
        {
            entity.frame_dirty = false;
        }
    };
    bool changed = false;
    for (std::size_t index = 0; index < entities.size(); ++index)
    {
        Entity& entity = entities[index];
        if (!entity.drawable || entity.hidden_by_flags || entity.parked)
        {
            load_sprites(entity, index);
            continue;
        }
        const uint8_t flags = entity.animation_flags;
        const SpritePose before = entity.pose;
        const uint16_t previous = entity.previous_action;
        const uint16_t action = entity.action;
        entity.previous_action = action;
        // CheckAnimActionChanged: a different action from the last frame's marks the pose to reset
        // (its $FFFF fix-up only matters for the pick-up pose)
        const auto action_changed = [&]()
        {
            if (action == previous)
            {
                return false;
            }
            entity.frame_dirty = true;
            return true;
        };
        // _resetFrame: the idle pose, frame 0, for its facing unless its sprite never rotates
        const auto reset_frame = [&]()
        {
            entity.pose.frame = 0;
            std::size_t first = entity.alt_bank ? IDLE_ANIMATION_ALT : IDLE_ANIMATION;
            if (flags & SpriteSheet::ANIM_DEDICATED_IDLE_FRAMES)
            {
                first = IDLE_ANIMATION_ALT;
            }
            if (flags & SpriteSheet::ANIM_NO_ROTATE)
            {
                entity.pose.animation = first;
                entity.pose.hflip = false;
                return;
            }
            SetRotatedPose(entity.pose, first, entity.position.facing);
        };
        // LoadIdleAnimFrame: the idle cycle (_idleCycle): the count goes up by the speed (1 for
        // none), rounded down to a multiple of it (as a byte), and once it has passed $3F it goes
        // back to its low 6 bits and the frame flips between 0 and 1 (frame 3 goes to 0, as the game
        // toggles its bit 2). A speed of 1 so flips every 65 frames, 2 every 33, 4 every 17, 8
        // every 9. A sprite with one idle frame resets to it when its action changes, unless it
        // keeps to one orientation.
        const auto idle = [&]()
        {
            if (!(flags & SpriteSheet::ANIM_ONE_IDLE_FRAME))
            {
                const uint8_t step = entity.speed != 0 ? entity.speed : 1;
                const uint8_t phase = entity.phase;
                entity.phase = static_cast<uint8_t>((phase + step) & static_cast<uint8_t>(-step));
                if (phase > IDLE_PHASE_MASK)
                {
                    entity.phase = static_cast<uint8_t>(phase & IDLE_PHASE_MASK);
                    entity.pose.frame = (entity.pose.frame + 1) & 1;
                    entity.frame_dirty = true;
                }
                return;
            }
            if (!entity.no_rotate && action_changed())
            {
                reset_frame();
            }
        };
        if (entity.frame_dirty)
        {
            reset_frame();
        }
        else if (action == 0)
        {
            idle();
        }
        else if (entity.no_rotate)
        {
            // Keeps its pose, its idle cycle paused
        }
        else if (!(action & ACT_AIR_MASK) && (action & ACT_WALK_MASK))
        {
            Walk(entity, previous);
        }
        else if (action & ACT_AIR_MASK)
        {
            // LoadJumpAnimFrame: the jump pose, frame 0, for its facing, as it starts to fall or jump;
            // a sprite with no jump frames goes on as idle
            if (!(flags & SpriteSheet::ANIM_DEDICATED_JUMP_FRAMES))
            {
                idle();
            }
            else if (action_changed())
            {
                // (GetRotatedAnimIdx: walking backwards, its facing turned round)
                entity.pose.frame = 0;
                SetRotatedPose(entity.pose, (flags & SpriteSheet::ANIM_FULL_ANIMATIONS) ? JUMP_ANIMATION_FULL : JUMP_ANIMATION,
                               entity.walk_backwards ? Round(entity.position.facing) : entity.position.facing);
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
    const auto cells = [&map = room.map](int x, int y) { return map.GetHeightmapCell(x, y); };
    if (!entity.sheet || !data.rules)
    {
        // Its size is unknown: out of every test (it isn't drawn either)
        CalcSpriteHitbox(body, entity.position.x, entity.position.y, entity.position.sub_x, entity.position.sub_y, cells, rules);
        HideSprite(body);
        return body;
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
    body.facing = record.facing;
    body.speed = entity.speed;
    // RF_LAYOUT_DIRTY: a room action's retype set it
    body.layout_dirty = record.layout_dirty;
    // A hostile one's stats (GetEnemyStats, :455-459): its AttackStrength, and whether it is
    // permanent, by the type it spawned as (InitialiseSprites looks them up before CheckFlags). Its
    // CombatFlags are the record's, CF_INVINCIBLE as Spawn's GetEnemyStats set it: a room action's
    // facing on an ambush sprite has since cleared it (_initAmbush's move.b #$40,CombatFlags)
    if ((body.interact & SpriteBody::IF_HOSTILE) && data.types)
    {
        const auto type = data.types->find(entity.type);
        if (type != data.types->end())
        {
            ApplyEnemyStats(body, type->second, spawn);
            body.combat_flags = record.combat;
        }
    }
    // InitSpritePositions skips a sprite at X $7F (:559-560): a hidden one's box is never worked
    // out, left as ClearSpriteTable's zeros under HideSprite's $7F bytes (MoveSpriteOffscreen: its
    // SF_HIDDEN is the record's), its z as the room has it. An item the item rules hid has only its X
    // byte at $7F (move.b #$7F,X(a1), :162, :189): its Y byte the record's, no SF_HIDDEN, and likewise
    // no box. Anything else gets its box where it stands (InitSpritePositions, :551-598,
    // CalcSpriteHitbox).
    if (record.parked == SpriteBody::Parked::XY)
    {
        MoveSpriteOffscreen(body);
        return body;
    }
    if (record.parked == SpriteBody::Parked::X)
    {
        // Its Y byte $7F too (X:Y $7F7F written by bytes: a mod's Lua at spawn), parked by Y as well,
        // which FindSpritesUnderneath tests (cmpi.b #$7F, playermovement.asm:1166), its box none still
        body.parked = record.y == ITEM_PARKED_CELL ? SpriteBody::Parked::XY : SpriteBody::Parked::X;
        body.cell_x = ITEM_PARKED_CELL;
        body.cell_y = record.y;
        return body;
    }
    CalcSpriteHitbox(body, record.x, record.y, record.sub_x, record.sub_y, cells, rules);
    return body;
}

void RoomEntities::Walk(Entity& entity, uint16_t previous)
{
    // LoadWalkAnimFrame (spriteanimation.asm:197-301)
    const uint8_t flags = entity.animation_flags;
    std::size_t first = 0;
    uint8_t frames = 0;
    uint8_t step = 0;
    const bool turned = (previous & ACT_WALK_MASK) != (entity.action & ACT_WALK_MASK);
    if (flags & SpriteSheet::ANIM_FULL_ANIMATIONS)
    {
        // _walk8 (:228-243): eight frames, at twice its speed
        first = WALK_ANIMATION_FULL;
        frames = WALK_FRAMES_FULL;
        step = static_cast<uint8_t>(entity.speed * 2);
        if (step == 0)
        {
            step = WALK_STEP_FULL;
        }
    }
    else
    {
        // _walk2 (:294-301), _walk4 (:245-251), then _walkTick (:259-264)
        const bool two = flags & SpriteSheet::ANIM_TWO_WALK_FRAMES;
        frames = two ? WALK_FRAMES_TWO : WALK_FRAMES_FOUR;
        first = entity.alt_bank ? (two ? WALK_ANIMATION_TWO_ALT : WALK_ANIMATION_ALT) : 0;
        step = entity.speed != 0 ? entity.speed : WALK_STEP;
    }
    // A new direction starts the cycle's count over (_walkPhase, :253-257)
    if (turned)
    {
        entity.phase = WALK_PHASE_START;
    }
    // _walkAdv (:266-286): the count goes up by the step (down, walking backwards), rounded down to
    // a multiple of it (as a byte); once it has passed 7 it goes back to its low 3 bits and the
    // frame steps on (on, either way)
    const uint8_t phase = entity.phase;
    const uint8_t next = entity.walk_backwards ? static_cast<uint8_t>(phase - step) : static_cast<uint8_t>(phase + step);
    entity.phase = static_cast<uint8_t>(next & static_cast<uint8_t>(-step));
    if (phase > WALK_PHASE_MASK)
    {
        entity.phase = static_cast<uint8_t>(phase & WALK_PHASE_MASK);
        entity.pose.frame = static_cast<std::size_t>(((entity.pose.frame * 4 + 4) & frames) / 4);
        entity.frame_dirty = true;
    }
    // _walkFacing (:288-292): the pair for its facing (turned round, walking backwards), unless its
    // sprite never rotates
    if (flags & SpriteSheet::ANIM_NO_ROTATE)
    {
        entity.pose.animation = first;
        entity.pose.hflip = false;
        return;
    }
    SetRotatedPose(entity.pose, first, entity.walk_backwards ? Round(entity.position.facing) : entity.position.facing);
}

void RoomEntities::SetRotationPose(std::size_t index)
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
    const Facing facing = entity.position.facing;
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
    entity.previous_action = ACTION_NONE;
    entity.frame_dirty = false;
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
