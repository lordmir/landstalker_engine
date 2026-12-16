#include "Player.h"

#include <algorithm>
#include <array>
#include <stdexcept>

namespace
{
    constexpr int SUBCELLS = 16;     // Positions per cell along x and y
    constexpr int LEVEL_HEIGHT = 16; // z per heightmap level

    // The player's hitbox reaches this far either side of their position, along x and y (size 8,
    // CalcSpriteHitbox, loadroomsprites.asm): 15 positions, so it straddles two cells unless
    // they're at 7 or 8 within one
    constexpr int HITBOX_REACH = 7;

    // A heightmap cell stops the player if its level, with the impassable bit, is above theirs
    // (CheckWallNE etc., collision.asm): so no floor higher than they are, however little, and
    // nothing impassable, which includes everything outside the heightmap
    constexpr uint16_t WALL_MASK = 0x4F00;
    // The floor type the player doesn't slide off: a shop counter (FLOOR_COUNTER, floors.inc)
    constexpr uint8_t FLOOR_TYPE_MASK = 0x3F;
    constexpr uint8_t FLOOR_COUNTER = 0x0E;

    // How far the player falls each frame, by how many frames they've been falling (FallAcceleration,
    // gravity.asm), and rises each frame of a jump (playerjump.asm)
    constexpr std::array<int, 17> FALL_STEPS{1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 6, 7, 8};
    constexpr std::array<int, 12> RISE_STEPS{4, 4, 3, 3, 3, 2, 2, 2, 2, 1, 1, 1};
    // FallRate and JumpRate: a frame count in bits 0-4, and FallRate bit 7 while rising (no gravity)
    constexpr uint8_t RATE_COUNT_MASK = 0x1F;
    constexpr uint8_t FALL_RATE_RISING = 0x80;

    bool StopsPlayer(uint16_t cell, int z)
    {
        return ((cell & WALL_MASK) >> 8) > (z >> 4);
    }
}

void Player::Enter(const RoomGraphics& room)
{
    Enter(room, FindPlayerStart(room));
}

void Player::Enter(const RoomGraphics& room, const EntityPosition& start)
{
    position = start;
    map = room.map;
    min_z = room.info.min_level * LEVEL_HEIGHT;
    // Standing, as rooms are chosen here. (A door in the game keeps the animation going: it loads
    // the next room part-way through a frame, and steps the animation once more.) A held jump
    // button stays held.
    const bool jump_latch = state.jump_latch;
    state = State{};
    state.speed = WALK_SPEED;
    state.jump_latch = jump_latch;
    animation.Reset(position.facing);
}

void Player::Leave()
{
    map.reset();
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
    const bool y_axis = position.facing == Facing::NORTH_EAST || position.facing == Facing::SOUTH_WEST;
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

void Player::OnTick(const Joypad& pad)
{
    if (!map)
    {
        return;
    }
    // In the game's order (GameLoop, gameloop.asm): what the player did is cleared each frame, they
    // fall or jump, then walk at their usual speed, and then their sprite's frame is picked
    state.action = 0;
    state.jumped = false;
    state.landed = false;
    JumpAndFall(pad);
    state.speed = WALK_SPEED;
    if (const auto direction = GetWalkDirection(pad))
    {
        Walk(*direction, WALK_SPEED);
    }
    // The animation steps by the speed, which a wall slows (UpdatePlayerSprite, playeranim.asm)
    animation.OnTick(state.action, state.speed, position.facing);
}

void Player::Walk(Facing direction, int speed)
{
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
    const int lead = along_y ? cy + dy * HITBOX_REACH : cx + dx * HITBOX_REACH;
    const int new_lead = along_y ? new_cy + dy * HITBOX_REACH : new_cx + dx * HITBOX_REACH;
    if ((lead >> 4) != (new_lead >> 4))
    {
        uint16_t first = 0;
        uint16_t second = 0;
        if (along_y)
        {
            const int row = new_lead >> 4;
            first = map->GetHeightmapCell((new_cx - HITBOX_REACH) >> 4, row);
            second = map->GetHeightmapCell((new_cx + HITBOX_REACH) >> 4, row);
        }
        else
        {
            const int column = new_lead >> 4;
            first = map->GetHeightmapCell(column, (new_cy - HITBOX_REACH) >> 4);
            second = map->GetHeightmapCell(column, (new_cy + HITBOX_REACH) >> 4);
        }
        const bool first_stops = StopsPlayer(first, position.z);
        const bool second_stops = StopsPlayer(second, position.z);
        if (first_stops || second_stops)
        {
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
            position.facing = direction;
            state.action |= PlayerAnimation::GetWalkAction(direction);
            return;
        }
    }
    // Turn at once, and step along one axis: the player can stop anywhere within a cell. Shifts
    // and masks rather than division, which would round negative positions the wrong way.
    position.x = new_cx >> 4;
    position.sub_x = new_cx & 15;
    position.y = new_cy >> 4;
    position.sub_y = new_cy & 15;
    position.facing = direction;
    state.action |= PlayerAnimation::GetWalkAction(direction);
}

void Player::JumpAndFall(const Joypad& pad)
{
    // Holding B jumps once: it has to be let go before it jumps again
    if (!pad.b)
    {
        state.jump_latch = false;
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
        if (state.jump_latch || !pad.b)
        {
            return;
        }
        state.jump_latch = true;
        state.jumped = true;
    }
    // Rising, with gravity off until the top of the jump (HandleJumpRise). (Only a sprite above
    // could stop the rise early: the heightmap has no ceilings.)
    position.z += RISE_STEPS[std::min<std::size_t>(count, RISE_STEPS.size() - 1)];
    state.jump_rate &= ~RATE_COUNT_MASK;
    ++count;
    if (count < static_cast<int>(RISE_STEPS.size()))
    {
        state.jump_rate |= count;
        state.fall_rate |= FALL_RATE_RISING;
    }
    else
    {
        // The top: falling starts next frame, from a standstill
        state.fall_rate &= 0x60;
    }
    state.action |= PlayerAnimation::JUMP;
}

int Player::Fall()
{
    // Not while rising, nor on the room's lowest floor
    if (position.z == min_z || (state.fall_rate & FALL_RATE_RISING) != 0)
    {
        return 0;
    }
    // Faster the longer they fall, landing exactly on the floor (as an unsigned word, as the game
    // has it)
    const int falling = std::min<int>(state.fall_rate & RATE_COUNT_MASK, FALL_STEPS.size() - 1);
    int step = FALL_STEPS[falling];
    int count = falling + 1;
    const int drop = static_cast<uint16_t>(position.z - GetFloorUnder(position.z));
    if (drop <= step)
    {
        step = drop;
        count = 0;
    }
    position.z -= step;
    state.fall_rate = static_cast<uint8_t>((state.fall_rate & ~RATE_COUNT_MASK) | count);
    return step;
}

int Player::GetFloorUnder(int z) const
{
    // Every cell the hitbox is over counts, whatever else is in it; cells higher than z don't
    const int cx = position.x * SUBCELLS + position.sub_x;
    const int cy = position.y * SUBCELLS + position.sub_y;
    int floor = 0;
    for (int y = (cy - HITBOX_REACH) >> 4; y <= (cy + HITBOX_REACH) >> 4; ++y)
    {
        for (int x = (cx - HITBOX_REACH) >> 4; x <= (cx + HITBOX_REACH) >> 4; ++x)
        {
            const int height = RoomMap::GetCellHeight(map->GetHeightmapCell(x, y)) * LEVEL_HEIGHT;
            if (height > floor && height <= z)
            {
                floor = height;
            }
        }
    }
    return floor;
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
    return IsSpriteHighPriority(*map, position);
}

const SpritePose& Player::GetPose() const
{
    return animation.GetPose();
}

const Player::State& Player::GetState() const
{
    return state;
}
