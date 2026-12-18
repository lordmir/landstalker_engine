#ifndef _FACING_H_
#define _FACING_H_

// Which way an entity faces, as the game numbers them (RotationAndSize bits 6-7: DIR_NE $00,
// DIR_SE $40, DIR_SW $80, DIR_NW $C0). On its own so that code without the room's graphics (the
// game state, src/state) can name it.
enum class Facing
{
    NORTH_EAST, // Towards -y
    SOUTH_EAST, // Towards +x
    SOUTH_WEST, // Towards +y
    NORTH_WEST, // Towards -x
};

#endif // _FACING_H_
