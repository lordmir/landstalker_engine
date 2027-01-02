#include "Player.h"

#include "SpriteFrame.h"
#include "combat/Status.h"

#include <algorithm>
#include <stdexcept>

namespace
{
    constexpr int SUBCELLS = 16;     // Positions per cell along x and y
    constexpr int LEVEL_HEIGHT = 16; // z per heightmap level

    // A heightmap cell stops the player if its level, with the impassable bit, is above theirs
    // (CheckWallNE etc., collision.asm): so no floor higher than they are, however little, and
    // nothing impassable, which includes everything outside the heightmap
    constexpr uint16_t WALL_MASK = 0x4F00;
    // The floor type the player doesn't slide off: a shop counter (FLOOR_COUNTER, floors.inc)
    constexpr uint8_t FLOOR_TYPE_MASK = 0x3F;
    constexpr uint8_t FLOOR_COUNTER = 0x0E;

    // JumpRate: a frame count in bits 0-4
    constexpr uint8_t RATE_COUNT_MASK = 0x1F;
    // The player's MovedDirFlags: every step sets its direction's bit and nothing clears them
    // (playermovement.asm:380, :512, :638, :803), so from the first step on GetDropDistance always
    // looks at the heightmap again (design §7.1). An accepted deviation: after power-on the game's
    // bits are 0 (InitPlayerForRoom leaves $6D alone) until the player's first step, and until then
    // GetDropDistance uses the cached FloorHeight. The two only differ if the floor under a player
    // who has never walked changes, which nothing does without behaviours or scripts (the reference
    // model's harness, tests/scenario/ModelDriver.h, seeds the same $0F).
    constexpr uint8_t MOVED_ALL_DIRECTIONS = 0x0F;
    // GetHighestFloorUnder's threshold for any floor at all
    constexpr uint16_t ANY_FLOOR = 0xFFFF;

    bool StopsPlayer(uint16_t cell, int z)
    {
        return ((cell & WALL_MASK) >> 8) > (z >> 4);
    }

    // The floor types that lead to other rooms (floors.inc), as ProcessFloorType tells them apart
    constexpr uint8_t FLOOR_DOOR_NE = 0x01;          // A doorway in the north-east wall
    constexpr uint8_t FLOOR_DOOR_SE = 0x02;          // An opening towards the camera, south-east...
    constexpr uint8_t FLOOR_DOOR_SW = 0x03;          // ...and south-west
    constexpr uint8_t FLOOR_DOOR_NW = 0x04;          // A doorway in the north-west wall
    constexpr uint8_t FLOOR_STAIRS = 0x05;
    constexpr uint8_t FLOOR_DOOR = 0x06;             // Two cells past a south-east or south-west opening
    constexpr uint8_t FLOOR_PIT = 0x07;              // A hole down into the room below
    constexpr uint8_t FLOOR_WARP_PAD = 0x08;
    constexpr uint8_t FLOOR_EXIT_NW = 0x09;          // An edge of the room with no door
    constexpr uint8_t FLOOR_LADDER_NW = 0x0B;        // At the foot of a ladder up the wall north-west...
    constexpr uint8_t FLOOR_LADDER_NE = 0x0C;        // ...or north-east
    constexpr uint8_t FLOOR_EXIT_NE = 0x0D;
    constexpr uint8_t FLOOR_ELEVATOR = 0x0F;         // Where a platform can carry them to the room above
    constexpr uint8_t FLOOR_LOCKED_DOOR_SE = 0x26;   // As FLOOR_DOOR_SE (a Locked Door sprite in its way)
    constexpr uint8_t FLOOR_LOCKED_DOOR_SW = 0x27;
    // And two that move or heal the player
    constexpr uint8_t FLOOR_NOLE_STAIRCASE = 0x28;   // The spiral staircase in King Nole's palace
    constexpr uint8_t FLOOR_GODDESS_STATUE = 0x2E;
    // HandleNoleStaircase only looks at SubY's high bits (andi.b #$FE)
    constexpr uint8_t STAIRCASE_SUB_Y_MASK = 0xFE;

    // The joypad's bits, as the game's held buttons have them (CTRLBF_*, controls.inc)
    constexpr uint8_t BUTTON_UP = 0x01;
    constexpr uint8_t BUTTON_DOWN = 0x02;
    constexpr uint8_t BUTTON_LEFT = 0x04;
    constexpr uint8_t BUTTON_RIGHT = 0x08;
    constexpr uint8_t BUTTON_B = 0x10;
    constexpr uint8_t BUTTON_C = 0x20;
    constexpr uint8_t BUTTON_A = 0x40;
    constexpr uint8_t BUTTON_START = 0x80;

    // TileSource's TS_HFLIP (its high byte's bit 3)
    constexpr uint16_t TILE_HFLIP = 0x0800;

    // Who starts a door's walk
    const ControllerPlayback::Owner DOOR_OWNER{ControllerPlayback::Owner::Kind::DOOR};
    // Who starts an ice floor's slide
    const ControllerPlayback::Owner ICE_OWNER{ControllerPlayback::Owner::Kind::ICE};
}

Player::Player(const PhysicsRules& physics, const InputPlaybackRules& playback_rules)
    : arrival_hflip((physics.player_tile_source & TILE_HFLIP) != 0)
    , rules(MakeCollisionRules(physics))
    , staircase_up(physics.staircase_up)
    , staircase_down(physics.staircase_down)
    , sprites(1)
    , playback(std::make_shared<const InputPlaybackRules>(playback_rules))
    , door_walks(playback_rules.doors)
    , door_warp_timer(playback_rules.door_warp_timer)
    , damage_floors{physics.spikes_damage, physics.swamp_damage, physics.lava_damage}
    , ice_floors(physics.ice)
{
    SetLook({});
}

void Player::Enter(const RoomGraphics& room)
{
    Enter(room, FindPlayerStart(room));
}

void Player::Enter(const RoomGraphics& room, const EntityPosition& start)
{
    position = start;
    SetRoom(room);
    // Standing, as rooms are chosen here, with nothing played for them (a new game or a load:
    // InitLoadGameState clears g_ControllerPlayback, not g_InputPlaybackAddr). (A door keeps the
    // animation going, and what's played: see Arrive.) A held jump button stays held.
    const bool jump_latch = state.jump_latch;
    state = State{};
    playback.Reset();
    state.speed = WALK_SPEED;
    state.jump_latch = jump_latch;
    // As if they'd arrived here: a warp pad under them doesn't send them on until they step off it
    state.ground = GetCell();
    state.previous_ground = state.ground;
    ResetBody();
    state.floor = GetFloorUnder(position.z);
    animation.Reset(position.facing);
}

void Player::AddRoomSprite(const SpriteBody& sprite, std::optional<uint8_t> overlap_parking_sprite)
{
    sprites.push_back(sprite);
    // InitSpritePositions (loadroomsprites.asm:559-586) validates each visible sprite.
    // On collision a1 names the collider, while the stack still holds the new sprite.
    // If it hit the player, lift their feet onto its top before checking the next sprite.
    // Another sprite in the way that spawned drawn with overlap_parking_sprite (_chkGhost:
    // InitSpriteGraphic(a1), which nothing has changed since it spawned) has the new sprite moved
    // off screen (MoveSpriteOffscreen(a5)). (A floor in the way leaves a1 0, and the test reads ROM
    // $4B, $C8 or $C2, the game's ghost in no release: so never.)
    const int index = static_cast<int>(sprites.size()) - 1;
    if (sprite.parked != SpriteBody::Parked::NO || (sprite.state_flags & SpriteBody::SF_HIDDEN))
    {
        return;
    }
    const int collider = CheckForCollision(sprites, index, sprite.box);
    if (collider == 0)
    {
        position.z = static_cast<uint16_t>(sprite.box.z_end + 1);
        state.head = (position.z & 0xFF00) | ((position.z + rules.player_height - 1) & 0xFF);
        SyncBody();
    }
    else if (collider > 0 && overlap_parking_sprite && sprites[static_cast<std::size_t>(collider)].graphic == *overlap_parking_sprite)
    {
        MoveSpriteOffscreen(sprites.back());
    }
}

void Player::ResetBody()
{
    // Its box from where they are (CalcSpriteHitbox, a word add), the room's sprites to come. As a
    // room loads, SetPlayerArrivalZ's head is a byte add (_zApply, mapload.asm:239-240), but
    // InitSpritePositions works the player's box out again before anything reads it
    // (loadroomsprites.asm:563): a word add, here too (tests/reference/ArrivalRom.cpp, S-PA1 to 11)
    sprites.resize(1);
    InitPlayerBody(Body(), rules);
    state.head = static_cast<uint16_t>(position.z + rules.player_height - 1);
    SyncBody();
}

SpriteBody& Player::Body()
{
    return sprites.front();
}

HeightmapCells Player::Cells() const
{
    return [this](int x, int y) { return map->GetHeightmapCell(x, y); };
}

void Player::SyncBody()
{
    SpriteBody& body = Body();
    body.box.z = static_cast<uint16_t>(position.z);
    CalcSpriteHitbox(body, position.x, position.y, position.sub_x, position.sub_y, Cells(), rules);
    body.box.z_end = state.head;
    body.ground = state.ground;
    body.action = state.action;
    body.prev_action = animation.GetPreviousAction();
    body.fall_rate = state.fall_rate;
    body.jump_rate = state.jump_rate;
    body.floor_height = static_cast<uint8_t>(state.floor);
    body.moved_dir_flags = MOVED_ALL_DIRECTIONS;
    // Player_RotationAndSize's facing bits (RotationAndSize >> 6), which a condition or a script reads
    body.facing = static_cast<uint8_t>(static_cast<int>(position.facing) << 6);
}

void Player::SetHead(uint16_t head)
{
    state.head = head;
    Body().box.z_end = head;
}

void Player::SetAction(uint16_t action)
{
    state.action = action;
    Body().action = action;
}

void Player::SetPreviousAction(uint16_t action)
{
    animation.SetPreviousAction(action);
    Body().prev_action = action;
}

void Player::SetRates(uint8_t fall_rate, uint8_t jump_rate)
{
    state.fall_rate = fall_rate;
    state.jump_rate = jump_rate;
    Body().fall_rate = fall_rate;
    Body().jump_rate = jump_rate;
}

void Player::SetGround(uint16_t ground)
{
    state.ground = ground;
    Body().ground = ground;
}

void Player::SetFloor(uint8_t floor)
{
    state.floor = floor;
    Body().floor_height = floor;
}

void Player::ReadBody()
{
    const SpriteBody& body = Body();
    position.z = body.box.z;
    state.head = body.box.z_end;
    state.fall_rate = body.fall_rate;
    state.jump_rate = body.jump_rate;
    state.floor = body.floor_height;
}

void Player::SetRoom(const RoomGraphics& room)
{
    map = room.map;
    warps = BuildWarpTable(room.warps);
    doors = room.doors;
    room_index = room.info.index;
    min_z = room.info.min_level * LEVEL_HEIGHT;
    max_z = room.info.max_level * LEVEL_HEIGHT;
    fall_destination = room.info.fall_destination;
    climb_destination = room.info.climb_destination;
}

uint16_t Player::GetCell() const
{
    return map->GetHeightmapCell(position.x, position.y);
}

void Player::Leave()
{
    map.reset();
    // Only their own body is left, so it stands on nothing (the room's sprites are gone)
    sprites.resize(1);
    Body().underneath = -1;
}

bool Player::IsInRoom() const
{
    return map.has_value();
}

std::optional<Facing> Player::GetWalkDirection(const Joypad& pad) const
{
    // The joypad's diagonals walk along the room's axes, the way they look on screen: up-right is
    // north-east, and so on. A single direction keeps to the axis the player faces, so it can only
    // turn them round: up or right goes north-east when facing along the y axis (north-east or
    // south-west), and so on. Anything else (opposite directions, three or four at once) does
    // nothing, not even turning.
    // The joypad bits, as the game's table of moves is indexed (CTRLBF_*, controls.inc)
    constexpr int UP = 1;
    constexpr int DOWN = 2;
    constexpr int LEFT = 4;
    constexpr int RIGHT = 8;
    const int bits = (pad.up ? UP : 0) | (pad.down ? DOWN : 0) | (pad.left ? LEFT : 0) | (pad.right ? RIGHT : 0);
    // (After a door, the other axis: see State::flip)
    const bool y_axis = (position.facing == Facing::NORTH_EAST || position.facing == Facing::SOUTH_WEST) != state.flip;
    switch (bits)
    {
    case UP | RIGHT: return Facing::NORTH_EAST;
    case DOWN | RIGHT: return Facing::SOUTH_EAST;
    case DOWN | LEFT: return Facing::SOUTH_WEST;
    case UP | LEFT: return Facing::NORTH_WEST;
    case UP: return y_axis ? Facing::NORTH_EAST : Facing::NORTH_WEST;
    case RIGHT: return y_axis ? Facing::NORTH_EAST : Facing::SOUTH_EAST;
    case DOWN: return y_axis ? Facing::SOUTH_WEST : Facing::SOUTH_EAST;
    case LEFT: return y_axis ? Facing::SOUTH_WEST : Facing::NORTH_WEST;
    default: return std::nullopt;
    }
}

bool Player::IsStandingOnFloor() const
{
    return position.z == RoomMap::GetCellHeight(state.ground) * LEVEL_HEIGHT;
}

void Player::ClearAction()
{
    state.action = 0;
    Body().action = 0;
}

void Player::SetLook(const PlayerLook& appearance)
{
    look = appearance;
    SpriteBody& body = Body();
    body.graphic = look.graphic;
    body.sprite_type = look.sprite_type;
    body.anim_ctrl = static_cast<uint8_t>(look.anim_ctrl & ~PlayerLook::FRAME_DIRTY);
}

void Player::SetCombatFlags(bool hurt_flag, bool no_rotate, bool no_draw, uint8_t hit_effect)
{
    SpriteBody& body = Body();
    body.hit_effect = hit_effect;
    const auto bit = [&body](uint8_t mask, bool set) {
        body.interact = set ? static_cast<uint8_t>(body.interact | mask) : static_cast<uint8_t>(body.interact & ~mask);
    };
    bit(SpriteBody::IF_HURT, hurt_flag);
    bit(SpriteBody::IF_NO_ROTATE, no_rotate);
    bit(SpriteBody::IF_NO_DRAW, no_draw);
}

void Player::SetFacing(Facing facing)
{
    position.facing = facing;
    SpriteBody& body = Body();
    body.facing = static_cast<uint8_t>((body.facing & ~SpriteBody::FACING_MASK) | (static_cast<uint8_t>(facing) << 6));
}

void Player::SetPosition(const EntityPosition& place)
{
    position = place;
    if (map)
    {
        SyncBody();
    }
}

void Player::RefreshGround()
{
    if (map)
    {
        state.ground = GetCell();
        Body().ground = state.ground;
    }
}

void Player::AddAction(uint16_t bits)
{
    state.action = static_cast<uint16_t>(state.action | bits);
    Body().action = state.action;
}

void Player::Rotate(uint8_t facing)
{
    // EB_RotatePlayer: the facing bits of Player_RotationAndSize (andi.b #~DIR_MASK; or.b), then
    // AC_FRAME_DIRTY, SetPlayerIdlePose. (Its LoadSprites draws the pose at once: the session's
    // EntityBehaviours::Session::load_sprites.)
    position.facing = static_cast<Facing>(facing & 3);
    look.anim_ctrl |= PlayerLook::FRAME_DIRTY;
    animation.SetIdlePose(position.facing);
}

std::function<void()> Player::SaveRotation()
{
    return [this, facing = position.facing, pose = animation, was = look]() {
        position.facing = facing;
        animation = pose;
        look = was;
    };
}

uint8_t Player::GetControls() const
{
    return PadBits(frame_pad);
}

uint8_t Player::PadBits(const Joypad& pad)
{
    return static_cast<uint8_t>((pad.up ? BUTTON_UP : 0) | (pad.down ? BUTTON_DOWN : 0) | (pad.left ? BUTTON_LEFT : 0) |
                                (pad.right ? BUTTON_RIGHT : 0) | (pad.b ? BUTTON_B : 0) | (pad.c ? BUTTON_C : 0) |
                                (pad.a ? BUTTON_A : 0) | (pad.start ? BUTTON_START : 0));
}

FloorEvent Player::MakeEvent(FloorEvent::Kind kind) const
{
    FloorEvent event;
    event.kind = kind;
    event.room = room_index;
    if (const WarpEntry* entry = FindWarp(warps, position.x, position.y))
    {
        event.room = entry->room;
        event.arrival = EntityPosition{entry->target_x, entry->target_y, 8, 8, position.z, position.facing};
    }
    return event;
}

FloorEvent Player::EnterDoor(std::optional<std::vector<std::pair<int, int>>> opened_door)
{
    state.previous_ground = state.ground;
    state.flip = true;
    FloorEvent event = MakeEvent(FloorEvent::Kind::DOOR);
    event.opened_door = std::move(opened_door);
    return event;
}

std::optional<FloorEvent> Player::RidingFloorEvent()
{
    // A pit only once they stand on it: walking in at its level, on the frame after they land in it,
    // or arriving on it (so never over a jump, nor on its rim with the hitbox over higher floor); with
    // nowhere to fall to, it's just floor. Up into the room above, standing on a sprite
    // (Player_SpriteUnderneath) that has carried them above the room's top. Up a ladder past the
    // room's top (z's low byte against it, unsigned, as the game compares them), on into the room
    // above, if there is one, with no sound, whether they're climbing or not (a jump never gets that
    // high): the climb goes on there. Otherwise the bottom of a shaft: a pit beside the ladder, in
    // the cell past it along x or along y (whichever wall the ladder's on, and whatever else is in
    // that cell), makes this cell a pit (_ladderChkPit), at the ladder cell's own level.
    SyncBody();
    const RidingFloor floor = GetRidingFloor(sprites, Cells(), static_cast<uint8_t>(max_z), fall_destination.has_value(),
                                             climb_destination.has_value());
    FloorEvent event;
    switch (floor.kind)
    {
    case RidingFloor::Kind::PIT:
        // Into the room below (which RoomSession takes to the story's variant of it:
        // CheckForRoomTransition, floortypes.asm:295-297). The game plays the fall's sound unless
        // they're standing on a sprite, then fades out (see RoomSession).
        event.kind = FloorEvent::Kind::FALL;
        event.room = *fall_destination;
        event.riding = !floor.fall_sound;
        return event;
    case RidingFloor::Kind::ELEVATOR:
        event.kind = FloorEvent::Kind::ELEVATOR;
        event.room = *climb_destination;
        return event;
    case RidingFloor::Kind::CLIMB:
        event.kind = FloorEvent::Kind::CLIMB;
        event.room = *climb_destination;
        return event;
    case RidingFloor::Kind::NONE:
        break;
    }
    return std::nullopt;
}

std::optional<FloorEvent> Player::BeginTick()
{
    reached_statue = false;
    if (!map)
    {
        return std::nullopt;
    }
    // The floor type of the cell they're in, whatever their height (but stairs and warp pads only
    // work for a player standing on them); and where in the cell they are, which decides when a
    // doorway takes them (unsigned compares, so 0-6 is under 7)
    const auto warp_unless_from_pad = [this]() -> std::optional<FloorEvent>
    {
        // _warpIfNewFloor: not if they came off a warp pad
        if ((state.previous_ground & FLOOR_TYPE_MASK) == FLOOR_WARP_PAD)
        {
            return std::nullopt;
        }
        return EnterDoor();
    };
    // The doors walk them through with the sequences the table's uses name (uses.doors), unless the
    // playback is the lock (W $00FE, the whole word: cmpi.w #$FE,(g_ControllerPlayback).l), which
    // each tests in its own way (floortypes.asm:64-190): any other playback they replace
    const bool locked = playback.Locked();
    // The damage floors (HandleLava, HandleFloorSpikes, HandleFloorSwamp, floortypes.asm:372-392),
    // the dispatch's entries for their types (physics.yaml's): unless the boots worn block it
    // (cmpi.b #ITM_...,(g_EquippedBoots); beq), standing on the floor itself (_chkStandingOnFloor)
    // with no hurt timer running, a contact hit of the floor's strength (move.b #$80,
    // (g_PlayerPendingHit); move.w d1,(Player_AttackStrength)), which ProcessPlayerDamage takes at :42
    const uint8_t floor_type = static_cast<uint8_t>(state.ground & FLOOR_TYPE_MASK);
    for (const PhysicsRules::FloorDamage& damage : damage_floors)
    {
        if (damage.floor != floor_type)
        {
            continue;
        }
        if (!BootsBlock(damage.blocked_by) && IsStandingOnFloor() && !hurt)
        {
            hit.pending = true;
            hit.code = 0x80;
            hit.strength = damage.strength;
            hit.attacker = -1;
        }
        return std::nullopt;
    }
    // The ice floors (HandleIceNE, SE, SW and NW, floortypes.asm:458-500): unless the boots worn
    // block it, or anything is being played (tst.w (g_ControllerPlayback): the lock too), the way's
    // slide starts (PlaybackInput), played from this frame's ReadControls on. Whatever their height
    // (no _chkStandingOnFloor) and the hurt timer.
    for (std::size_t way = 0; way < ice_floors.size(); ++way)
    {
        if (ice_floors[way].floor != floor_type)
        {
            continue;
        }
        if (!BootsBlock(ice_floors[way].blocked_by) && !playback.Active())
        {
            const InputPlaybackRules::Ways& slides = playback.GetRules()->ice;
            playback.Start(std::array{slides.ne, slides.se, slides.sw, slides.nw}[way], ICE_OWNER);
        }
        return std::nullopt;
    }
    switch (state.ground & FLOOR_TYPE_MASK)
    {
    case FLOOR_DOOR_NE:
        // When the hitbox's leading edge reaches the cell behind (so never, if that's a wall): any
        // door graphic opens, they'll be walked on through the doorway in the next room (not under
        // the lock, which goes through with them: :73-74), and off they go
        if (position.sub_y >= 7)
        {
            return std::nullopt;
        }
        {
            auto opened = FindDoorBlocks(*map, doors, position.x, position.y, true);
            if (!locked)
            {
                playback.Start(door_walks.ne, DOOR_OWNER);
            }
            return EnterDoor(std::move(opened));
        }
    case FLOOR_DOOR_NW:
        // Likewise, but the lock isn't tested: the walk replaces it (:115-125)
        if (position.sub_x >= 7)
        {
            return std::nullopt;
        }
        {
            auto opened = FindDoorBlocks(*map, doors, position.x, position.y, false);
            playback.Start(door_walks.nw, DOOR_OWNER);
            return EnterDoor(std::move(opened));
        }
    case FLOOR_DOOR_SE:
    case FLOOR_LOCKED_DOOR_SE:
        // Past the cell's centre, facing out: walk them on out, which starts afresh every frame
        // until they've left the cell (the FLOOR_DOOR cell then takes them). The cell is latched
        // first; under the lock nothing else happens, the turn round included (:86-91)
        if (position.sub_x <= 9 || position.facing != Facing::SOUTH_EAST)
        {
            return std::nullopt;
        }
        state.previous_ground = state.ground;
        if (locked)
        {
            return std::nullopt;
        }
        playback.Start(door_walks.se, DOOR_OWNER);
        state.flip = true;
        return std::nullopt;
    case FLOOR_DOOR_SW:
    case FLOOR_LOCKED_DOOR_SW:
        // Under the lock, only the walk is left out: the latch and the turn round happen (:103-110)
        if (position.sub_y <= 9 || position.facing != Facing::SOUTH_WEST)
        {
            return std::nullopt;
        }
        if (!locked)
        {
            playback.Start(door_walks.sw, DOOR_OWNER);
        }
        state.previous_ground = state.ground;
        state.flip = true;
        return std::nullopt;
    case FLOOR_DOOR:
        // Under the lock, straight through the door (_doorEnter), unless they came from this floor
        // or a north-east door (_chkCameFromDoor, :175-183, :186-187); otherwise only on the frame a
        // playback's timer byte is uses.door_warp_timer (any playback's, whatever its buttons:
        // :188-190), as _warpIfNewFloor has it
        if (locked)
        {
            const uint8_t came_from = state.previous_ground & FLOOR_TYPE_MASK;
            if (came_from == FLOOR_DOOR || came_from == FLOOR_DOOR_NE)
            {
                return std::nullopt;
            }
            return EnterDoor();
        }
        if (playback.Timer() != door_warp_timer)
        {
            return std::nullopt;
        }
        return warp_unless_from_pad();
    case FLOOR_EXIT_NW:
        if (position.sub_x >= 8)
        {
            return std::nullopt;
        }
        return warp_unless_from_pad();
    case FLOOR_EXIT_NE:
        if (position.sub_y >= 8)
        {
            return std::nullopt;
        }
        return warp_unless_from_pad();
    case FLOOR_STAIRS:
        // As soon as they stand on it. (Stairs lead to the cell past the other room's stairs, so
        // there's no going straight back.)
        if (!IsStandingOnFloor())
        {
            return std::nullopt;
        }
        return MakeEvent(FloorEvent::Kind::STAIRS);
    case FLOOR_WARP_PAD:
        // As soon as they stand on it, unless they came from a pad (or arrived on this one)
        if ((state.previous_ground & FLOOR_TYPE_MASK) == FLOOR_WARP_PAD || !IsStandingOnFloor())
        {
            return std::nullopt;
        }
        state.previous_ground = state.ground;
        return MakeEvent(FloorEvent::Kind::WARP_PAD);
    case FLOOR_PIT:
    case FLOOR_LADDER_NW:
    case FLOOR_LADDER_NE:
    case FLOOR_ELEVATOR:
        return RidingFloorEvent();
    case FLOOR_NOLE_STAIRCASE:
        RideStaircase();
        return std::nullopt;
    case FLOOR_GODDESS_STATUE:
        // Not from another of its cells, as they came to it or since they were last here (the cell
        // left: g_PrevGroundHeight), and standing on it (not jumping over it): the cell they're in
        // becomes the one they came from, so it works once a visit, whatever their health
        // (HandleGoddessStatue, floortypes.asm:504-512)
        if ((state.previous_ground & FLOOR_TYPE_MASK) == FLOOR_GODDESS_STATUE || !IsStandingOnFloor())
        {
            return std::nullopt;
        }
        state.previous_ground = state.ground;
        reached_statue = true;
        return std::nullopt;
    default:
        return std::nullopt;
    }
}

void Player::RideStaircase()
{
    // HandleNoleStaircase (floortypes.asm:400-454): facing south-west (up) or north-east (down) at
    // the move's sub-position, they move by it at once, their head with them; the cell's height
    // byte becomes the move's level, its type kept (so they're on the staircase's floor still), and
    // the floor under them the move's. The game also moves what follows from where they are, by as
    // much: their hitbox, heightmap pointer and flattened position (worked out from where they are
    // here), and the camera (which keeps to the player here).
    const bool up = position.facing == Facing::SOUTH_WEST;
    if (!up && position.facing != Facing::NORTH_EAST)
    {
        return;
    }
    const PhysicsRules::StaircaseMove& move = up ? staircase_up : staircase_down;
    if ((position.sub_y & STAIRCASE_SUB_Y_MASK) != move.sub_y)
    {
        return;
    }
    // X and Y are bytes (addi.b, subi.b), Z and the head words
    const int sign = up ? 1 : -1;
    position.x = static_cast<uint8_t>(position.x + sign * move.x);
    position.y = static_cast<uint8_t>(position.y - sign * move.y);
    position.z = static_cast<uint16_t>(position.z + sign * move.z);
    state.head = static_cast<uint16_t>(state.head + sign * move.z);
    state.ground = static_cast<uint16_t>(move.level << 8 | (state.ground & 0xFF));
    state.floor = move.floor;
    SyncBody();
}

uint8_t Player::GetFloorType() const
{
    return static_cast<uint8_t>(state.ground & FLOOR_TYPE_MASK);
}

bool Player::BootsBlock(const std::optional<uint8_t>& item) const
{
    return item && static_cast<uint8_t>(boots_worn) == *item;
}

Joypad Player::ReadButtons(const Joypad& pad)
{
    // Buttons played for them replace the whole joypad, so they can't jump or do anything else
    // meanwhile. The last frame of a sequence is the joypad's again (ControllerPlayback::Read),
    // through _liveInput: none while g_PlayerAnimation isn't 0 (_animLock's clr.b, SetInputLocked),
    // else START alone while paralysed (andi.b #CTRLBF_START, SetStatusInput): combat::LiveInput
    const std::optional<uint8_t> played = playback.Read();
    // (UpdateControllerInputs runs unless _animLock skips it)
    pad_read = !played && !input_locked;
    if (!played)
    {
        const uint8_t live = static_cast<uint8_t>((pad.up ? BUTTON_UP : 0) | (pad.down ? BUTTON_DOWN : 0) | (pad.left ? BUTTON_LEFT : 0) |
                                                  (pad.right ? BUTTON_RIGHT : 0) | (pad.b ? BUTTON_B : 0) | (pad.c ? BUTTON_C : 0) |
                                                  (pad.a ? BUTTON_A : 0) | (pad.start ? BUTTON_START : 0));
        const uint8_t kept = combat::LiveInput(live, input_locked, status_paralysed);
        if (kept == live)
        {
            return pad;
        }
        Joypad masked;
        masked.up = kept & BUTTON_UP;
        masked.down = kept & BUTTON_DOWN;
        masked.left = kept & BUTTON_LEFT;
        masked.right = kept & BUTTON_RIGHT;
        masked.b = kept & BUTTON_B;
        masked.c = kept & BUTTON_C;
        masked.a = kept & BUTTON_A;
        masked.start = kept & BUTTON_START;
        return masked;
    }
    const uint8_t buttons = *played;
    Joypad held;
    held.up = buttons & BUTTON_UP;
    held.down = buttons & BUTTON_DOWN;
    held.left = buttons & BUTTON_LEFT;
    held.right = buttons & BUTTON_RIGHT;
    held.b = buttons & BUTTON_B;
    held.c = buttons & BUTTON_C;
    held.a = buttons & BUTTON_A;
    held.start = buttons & BUTTON_START;
    return held;
}

void Player::EndTick(const Joypad& pad)
{
    RunControls(pad);
    RunMovement();
    FollowSupportZ();
    FollowSupportXY();
    Animate();
}

void Player::RunControls(const Joypad& pad)
{
    ReadControls(pad);
    JumpOrFall();
}

const Joypad& Player::ReadControls(const Joypad& pad)
{
    pad_read = false;
    if (!map)
    {
        frame_pad = {};
        return frame_pad;
    }
    // In the game's order (GameLoop, gameloop.asm): what the player did is cleared each frame (but
    // climbing, which lasts until they let go of the ladder), and the buttons are read (or held for
    // them). Their pending hit stays: only what takes it clears it (see GetPendingHit).
    state.action &= PlayerAnimation::CLIMB;
    state.jumped = false;
    state.landed = false;
    state.climbed = false;
    frame_pad = ReadButtons(pad);
    return frame_pad;
}

void Player::ClearControls()
{
    frame_pad = {};
}

void Player::JumpOrFall()
{
    if (!map)
    {
        return;
    }
    JumpAndFall(frame_pad);
    SyncBody();
}

void Player::RunMovement()
{
    if (!map)
    {
        return;
    }
    // Overlapping a sprite as the walk begins (HandleDirectionalInput, playermovement.asm:81-85),
    // then a step at their usual speed
    SyncBody();
    state.collided = CheckForCollision(sprites, 0, Body().box) >= 0;
    state.speed = WALK_SPEED;
    // Confused, the table's directions (HandleDirectionalInput: not while buttons are played)
    Joypad walk_pad = frame_pad;
    if (status_confusion && !playback.Active())
    {
        const int bits = (frame_pad.up ? BUTTON_UP : 0) | (frame_pad.down ? BUTTON_DOWN : 0) | (frame_pad.left ? BUTTON_LEFT : 0) |
                         (frame_pad.right ? BUTTON_RIGHT : 0);
        const uint8_t confused = combat::ConfuseDirections(static_cast<uint8_t>(bits), *status_confusion);
        walk_pad.up = (confused & BUTTON_UP) != 0;
        walk_pad.down = (confused & BUTTON_DOWN) != 0;
        walk_pad.left = (confused & BUTTON_LEFT) != 0;
        walk_pad.right = (confused & BUTTON_RIGHT) != 0;
    }
    if (const auto direction = GetWalkDirection(walk_pad))
    {
        // Walking by themselves ends what a door did to the joypad's single directions (not while
        // anything is played, a pause or the lock included: playermovement.asm:216-218 etc.)
        if (!playback.Active())
        {
            state.flip = false;
        }
        Walk(*direction, WALK_SPEED);
    }
    SyncBody();
}

void Player::FollowSupportZ()
{
    if (!map)
    {
        return;
    }
    // It sets no fall: riding down isn't falling, for the animation or the landing's sound
    SyncBody();
    MoveWithPlatformZ(sprites, Cells());
    ReadBody();
}

void Player::FollowSupportXY()
{
    if (!map)
    {
        return;
    }
    SyncBody();
    // MoveWithPlatform (playermovement.asm:7-35): standing on a sprite with speed (:8-15), the way
    // it walked (its walk bits, north-east first: :18-30)
    const SpriteBody& body = Body();
    if (body.underneath < 0)
    {
        return;
    }
    const SpriteBody& support = sprites.at(static_cast<std::size_t>(body.underneath));
    constexpr uint8_t STEP_MASK = 0x0F;
    const int speed = support.speed & STEP_MASK;
    if (speed == 0)
    {
        return;
    }
    std::optional<Facing> direction;
    if (support.action & SpriteBody::ACT_WALK_NE)
    {
        direction = Facing::NORTH_EAST;
    }
    else if (support.action & SpriteBody::ACT_WALK_SW)
    {
        direction = Facing::SOUTH_WEST;
    }
    else if (support.action & SpriteBody::ACT_WALK_NW)
    {
        direction = Facing::NORTH_WEST;
    }
    else if (support.action & SpriteBody::ACT_WALK_SE)
    {
        direction = Facing::SOUTH_EAST;
    }
    if (!direction)
    {
        // g_PlayerSpeed put back, ACTBH_RIDING cleared (:31-32): as they were
        return;
    }
    // The step (_platformSteer, :115-118, into HandleUpRight etc.) at its speed, which stays theirs
    // (g_PlayerSpeed isn't put back on this path); as in any walk, one not played back ends a
    // door's turn round
    constexpr uint16_t GROUND_RAFT_TRACK = 0x1000;
    riding = true;
    riding_raft = support.ground & GROUND_RAFT_TRACK;
    state.speed = speed;
    if (!playback.Active())
    {
        state.flip = false;
    }
    Walk(*direction, speed);
    riding = false;
    SyncBody();
}

void Player::Animate()
{
    if (!map)
    {
        return;
    }
    SpriteBody& body = Body();
    const bool walk_backwards = (body.combat_flags & SpriteBody::CF_WALK_BACKWARDS) != 0;
    const bool no_rotate = (body.interact & SpriteBody::IF_NO_ROTATE) != 0;
    if (HasOwnAnimator())
    {
        // The animation steps by the speed, which a wall slows (UpdatePlayerSprite, playeranim.asm),
        // and backwards if a script has them walk backwards (their CombatFlags, which only scripts and
        // conditions set: the room's load clears them)
        if (animation.OnTick(state.action, state.speed, position.facing, walk_backwards, no_rotate))
        {
            look.anim_ctrl |= PlayerLook::FRAME_DIRTY;
            body.layout_dirty = true; // (RF_LAYOUT_DIRTY with it; a form's animator sets no such mark)
        }
        return;
    }
    // j_UpdateSpriteFrame on their struct. Its Speed is the body's, 0: g_PlayerSpeed is no field of it
    sprite_frame::AnimatedSprite sprite;
    sprite.pose = animation.GetPose();
    sprite.phase = animation.GetPhase();
    sprite.previous = animation.GetPreviousAction();
    sprite.frame_dirty = (look.anim_ctrl & PlayerLook::FRAME_DIRTY) != 0;
    sprite.no_draw = (body.interact & SpriteBody::IF_NO_DRAW) != 0;
    sprite.action = state.action;
    sprite.speed = body.speed;
    sprite.flags = look.anim_flags;
    sprite.facing = position.facing;
    sprite.animates = (look.anim_ctrl & ~PlayerLook::FRAME_DIRTY) != 0;
    sprite.no_rotate = no_rotate;
    sprite.hurt = (body.interact & SpriteBody::IF_HURT) != 0;
    sprite.alt_bank = (body.combat_flags & SpriteBody::CF_ALT_ANIM_BANK) != 0;
    sprite.walk_backwards = walk_backwards;
    sprite.render_flags = body.hit_effect;
    sprite_frame::Update(sprite, hurt_flicker_mask);
    animation.SetFrame(sprite.pose, sprite.phase, sprite.previous);
    look.anim_ctrl = static_cast<uint8_t>((look.anim_ctrl & ~PlayerLook::FRAME_DIRTY) | (sprite.frame_dirty ? PlayerLook::FRAME_DIRTY : 0));
    body.interact = static_cast<uint8_t>((body.interact & ~SpriteBody::IF_NO_DRAW) | (sprite.no_draw ? SpriteBody::IF_NO_DRAW : 0));
}

void Player::OnTick(const Joypad& pad)
{
    BeginTick();
    EndTick(pad);
}

void Player::Arrive(const RoomGraphics& room, const FloorEvent& event)
{
    if (!map)
    {
        return;
    }
    // How high they arrive depends on how they came (LoadRoom_0's mode, SetPlayerArrivalZ,
    // mapload.asm). They face the same way, and go on as they were.
    const int old_max_z = max_z;
    switch (event.kind)
    {
    case FloorEvent::Kind::DOOR:
    case FloorEvent::Kind::STAIRS:
    case FloorEvent::Kind::WARP_PAD:
    case FloorEvent::Kind::DEBUG_WARP:
    {
        // The arrival cell's centre (or where they were, with nowhere to go) (InitPlayerForRoom),
        // and as high above the floor as they were: the highest floor under them, impassable or
        // not, plus their height above the floor they had. The debug warp writes the cell only
        // (move.w (a0)+,(Player_X).l): the sub-positions are kept.
        if (event.arrival)
        {
            position.x = event.arrival->x;
            position.y = event.arrival->y;
            if (event.kind != FloorEvent::Kind::DEBUG_WARP)
            {
                position.sub_x = 8;
                position.sub_y = 8;
            }
        }
        SetRoom(room);
        state.ground = GetCell();
        const int floor = GetFloorUnder(ANY_FLOOR);
        position.z = floor + (position.z - event.left_floor.value_or(state.floor));
        state.floor = floor;
        break;
    }
    case FloorEvent::Kind::FALL:
        // Down a pit: where they were, the physics' drop under the room's top (in a byte: in every
        // release half a level, so a room whose top is level 0 has them at 248), already falling at
        // its fall rate (in every release as if for 16 frames already, at full speed). The floor
        // under them is found as they fall.
        SetRoom(room);
        state.ground = GetCell();
        position.z = (max_z - rules.arrival.pit_drop) & 0xFF;
        state.fall_rate = rules.arrival.pit_fall_rate;
        break;
    case FloorEvent::Kind::CLIMB:
    {
        // Up a ladder: where they were, the physics' lift (in every release 1) above the highest
        // floor under them, however high (in a byte), not falling (and still climbing: so they hang
        // there, or climb on)
        SetRoom(room);
        state.ground = GetCell();
        const int floor = GetFloorUnder(ANY_FLOOR);
        position.z = (floor & 0xFF00) | ((floor + rules.arrival.climb_lift) & 0xFF);
        state.fall_rate = 0;
        break;
    }
    case FloorEvent::Kind::ELEVATOR:
    {
        // Carried up: where they were, as far above the floor of the cell they're in as they were
        // above the last room's top, and the physics' lift more (in every release 7; in a byte)
        SetRoom(room);
        state.ground = GetCell();
        const int floor = RoomMap::GetCellHeight(state.ground) * LEVEL_HEIGHT;
        position.z = (floor + (position.z - old_max_z) + rules.arrival.elevator_lift) & 0xFF;
        state.floor = floor;
        break;
    }
    }
    // A carry in progress is cancelled: its pose bits go (InitPlayerForRoom, mapload.asm:361-366;
    // PlayerActions::OnRoomLoad clears its phase and object)
    state.action = static_cast<uint16_t>(state.action & ~PlayerAnimation::CARRY_MASK);
    // Nothing under them, their box where they are (InitPlayerForRoom, InitSprites)
    ResetBody();
    // Everything else carries on: their walk, jump, fall or climb, the buttons held for them, the
    // door's turn, and the cell they came from (so a warp pad they arrive on doesn't send them
    // back). The room load picks their sprite's frame once more, as they were moving in the last
    // frame.
    LoadPose();
}

void Player::LoadPose()
{
    animation.SetFlip(arrival_hflip);
    Animate();
}

void Player::Walk(Facing direction, int speed)
{
    // The hitbox reaches this far either side of their position, along x and y (CalcSpriteHitbox,
    // loadroomsprites.asm): for size 8, 7 positions, so it straddles two cells unless they're at 7
    // or 8 within one
    const int reach = (rules.player_size & 0x3E) - 1;
    const bool north = direction == Facing::NORTH_EAST || direction == Facing::NORTH_WEST;
    // A step away from the walls lets go of any ladder at once (_seProbe, _swProbe)
    if (!north)
    {
        state.action &= ~PlayerAnimation::CLIMB;
    }
    // Positions in sixteenths of a cell
    const int cx = position.x * SUBCELLS + position.sub_x;
    const int cy = position.y * SUBCELLS + position.sub_y;
    const int dx = direction == Facing::SOUTH_EAST ? 1 : direction == Facing::NORTH_WEST ? -1 : 0;
    const int dy = direction == Facing::SOUTH_WEST ? 1 : direction == Facing::NORTH_EAST ? -1 : 0;
    const int new_cx = cx + speed * dx;
    const int new_cy = cy + speed * dy;
    const bool along_y = dy != 0;

    // The game only looks at the heightmap when the hitbox's leading edge crosses into the next row
    // or column of cells, and then at the cells it crosses into: one, or two if the hitbox
    // straddles two (the "first" being on the lower side). (It tests bit 3 of the edge before and
    // after the step, which comes to the same for steps of up to 8.)
    const int lead = along_y ? cy + dy * reach : cx + dx * reach;
    const int new_lead = along_y ? new_cy + dy * reach : new_cx + dx * reach;
    if ((lead >> 4) != (new_lead >> 4))
    {
        uint16_t first = 0;
        uint16_t second = 0;
        if (along_y)
        {
            const int row = new_lead >> 4;
            first = map->GetHeightmapCell((new_cx - reach) >> 4, row);
            second = map->GetHeightmapCell((new_cx + reach) >> 4, row);
        }
        else
        {
            const int column = new_lead >> 4;
            first = map->GetHeightmapCell(column, (new_cy - reach) >> 4);
            second = map->GetHeightmapCell(column, (new_cy + reach) >> 4);
        }
        // Riding on a raft track, the walls north-east and south-east don't stop them (_neProbe,
        // :232-235; _seProbe, :403-406: the south-west and north-west copies don't look)
        const bool raft = riding && riding_raft && (direction == Facing::NORTH_EAST || direction == Facing::SOUTH_EAST);
        const bool first_stops = !raft && StopsPlayer(first, position.z);
        const bool second_stops = !raft && StopsPlayer(second, position.z);
        if (first_stops || second_stops)
        {
            if (north)
            {
                // Into the wall at the foot of a ladder up it, in the middle of the cell across the
                // wall (x within a position of the centre, for either wall's ladder): up it, before
                // anything else (_neBlocked, _nwBlocked)
                const uint8_t ladder = direction == Facing::NORTH_EAST ? FLOOR_LADDER_NE : FLOOR_LADDER_NW;
                if (((position.sub_x + 1) & 0xFE) == 8 && (state.ground & FLOOR_TYPE_MASK) == ladder)
                {
                    // (Riding, this skips _xxFinish, so ACTBH_RIDING stays set until :25 clears it:
                    // the engine's player has no such bit, and its animation for climbing is the same)
                    Climb(direction);
                    return;
                }
                // Otherwise they let go of any ladder (_neDeflect, _nwDeflect)
                state.action &= ~PlayerAnimation::CLIMB;
            }
            // Stopped: they walk on the spot, at half speed (which slows the animation). If only
            // one of the cells stops them, they slide sideways off its corner instead, at that
            // speed, turning to face the way they slide: the game hands over to that direction's
            // walk. (That can't be stopped in turn: the hitbox's edge in the slide's direction is
            // inside a cell, as it straddles two cells across the way they were walking.)
            state.speed = 1;
            const uint16_t stopper = first_stops ? first : second;
            if ((stopper & FLOOR_TYPE_MASK) != FLOOR_COUNTER)
            {
                if (!first_stops)
                {
                    Walk(along_y ? Facing::NORTH_WEST : Facing::NORTH_EAST, 1);
                    return;
                }
                if (!second_stops)
                {
                    Walk(along_y ? Facing::SOUTH_EAST : Facing::SOUTH_WEST, 1);
                    return;
                }
            }
            FinishWalk(direction);
            return;
        }
    }
    // Nothing of the heightmap's in the way: off any ladder (_neClip, _nwClip). A sprite may be: their
    // box moved by the step along its axis, tested as their overlapping a sprite at the walk's start
    // and the release say (CheckPlayerStep: a hostile one hits them). It stops them where they are,
    // facing it, walking on the spot at the speed they had (_neTouch, _neFinish).
    state.action &= ~PlayerAnimation::CLIMB;
    SyncBody();
    SpriteBox probe = Body().box;
    if (along_y)
    {
        probe.y_start = static_cast<uint16_t>(probe.y_start + speed * dy);
        probe.y_end = static_cast<uint16_t>(probe.y_end + speed * dy);
    }
    else
    {
        probe.x_start = static_cast<uint16_t>(probe.x_start + speed * dx);
        probe.x_end = static_cast<uint16_t>(probe.x_end + speed * dx);
    }
    // g_PlayerHurtTimer running: only what isn't hostile stops them (_xxHurtPush), and nothing hurts
    if (CheckPlayerStep(sprites, probe, hurt, state.collided, rules, hit) >= 0)
    {
        FinishWalk(direction);
        return;
    }
    // Turn at once, and step along one axis: the player can stop anywhere within a cell. Shifts and
    // masks rather than division, which would round negative positions the wrong way.
    const bool new_cell = (new_cx >> 4) != position.x || (new_cy >> 4) != position.y;
    position.x = new_cx >> 4;
    position.sub_x = new_cx & 15;
    position.y = new_cy >> 4;
    position.sub_y = new_cy & 15;
    FinishWalk(direction);
    // Into another cell: remember the one left (playermovement.asm:341-346 etc.)
    if (new_cell)
    {
        state.previous_ground = state.ground;
        state.ground = GetCell();
    }
}

void Player::FinishWalk(Facing direction)
{
    // _neFinish etc. (playermovement.asm:375-383): riding, ACTBH_RIDING is cleared, and that's all
    if (riding)
    {
        riding = false;
        return;
    }
    position.facing = direction;
    state.action |= PlayerAnimation::GetWalkAction(direction);
}

void Player::Climb(Facing direction)
{
    // Nothing at all happens if there's no room above them (not even letting go)
    if (Clearance() == 0)
    {
        return;
    }
    // Up a step, facing the wall. The first step starts the climb, and ends any jump; they stop
    // falling, and don't walk.
    ++position.z;
    state.head = static_cast<uint16_t>(state.head + 1);
    if (!(state.action & PlayerAnimation::CLIMB))
    {
        state.action |= PlayerAnimation::CLIMB;
        animation.StartClimb();
        state.jump_rate &= static_cast<uint8_t>(~RATE_COUNT_MASK);
    }
    position.facing = direction;
    animation.ClimbStep();
    state.fall_rate = 0;
    state.climbed = true;
}

uint16_t Player::Clearance()
{
    SyncBody();
    return GetClearanceAbove(sprites, 0);
}

void Player::JumpAndFall(const Joypad& pad)
{
    // Holding B jumps once: it has to be let go before it jumps again
    if (!pad.b)
    {
        state.jump_latch = false;
    }
    // On a ladder, they neither fall nor jump: they hang there until they climb or let go
    if (state.action & PlayerAnimation::CLIMB)
    {
        return;
    }
    if (Fall() != 0)
    {
        state.action |= PlayerAnimation::FALL;
        return;
    }
    // On the floor, or rising. (The game plays a sound here a frame after landing.)
    state.landed = (animation.GetPreviousAction() & PlayerAnimation::FALL) != 0;
    int count = state.jump_rate & RATE_COUNT_MASK;
    if (count == 0)
    {
        // A jump can only start from the floor (HandleJump, playerjump.asm), and goes the same
        // height however long B is held
        if (jump_blocked || state.jump_latch || !pad.b)
        {
            return;
        }
        state.jump_latch = true;
        state.jumped = true;
    }
    // Rising, with gravity off until the top of the jump (HandleJumpRise), which falling starts from
    // next frame, from a standstill. A rise that the room above them can't take ends the jump there,
    // without rising (_jumpApex): the heightmap has no ceilings, but a sprite above or the head's
    // limit can do it.
    SyncBody();
    const JumpRise rise = HandleJumpRise(sprites, 0, static_cast<uint8_t>(count), rules);
    ReadBody();
    if (rise.rise != 0)
    {
        state.action |= PlayerAnimation::JUMP;
    }
}

int Player::Fall()
{
    // Not while rising, nor on the room's lowest floor. Faster the longer they fall, landing exactly
    // on the heightmap's floor or a sprite's top (as an unsigned word, as the game has it).
    SyncBody();
    const uint16_t fallen = ApplyGravity(sprites, 0, Cells(), static_cast<uint8_t>(min_z), rules);
    ReadBody();
    return fallen;
}

int Player::GetFloorUnder(int z)
{
    // Every cell the hitbox is over counts, whatever else is in it; cells higher than z don't
    SyncBody();
    return GetHighestFloorUnder(sprites, 0, Cells(), static_cast<uint16_t>(z)).floor;
}

const EntityPosition& Player::GetPosition() const
{
    return position;
}

PixelPosition Player::GetAnchor() const
{
    if (!map)
    {
        throw std::logic_error("The player isn't in a room");
    }
    return GetEntityAnchor(*map, position);
}

bool Player::IsHighPriority() const
{
    if (!map)
    {
        throw std::logic_error("The player isn't in a room");
    }
    return IsSpriteHighPriority(*map, position, rules.player_size);
}

const SpritePose& Player::GetPose() const
{
    return animation.GetPose();
}

const Player::State& Player::GetState() const
{
    return state;
}

SpriteList& Player::GetSprites()
{
    return sprites;
}

const SpriteList& Player::GetSprites() const
{
    return sprites;
}

PendingHit& Player::GetPendingHit()
{
    return hit;
}

const PendingHit& Player::GetPendingHit() const
{
    return hit;
}

const CollisionRules& Player::GetRules() const
{
    return rules;
}
