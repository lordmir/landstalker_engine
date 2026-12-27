#ifndef _FRIDAY_RULES_H_
#define _FRIDAY_RULES_H_

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace YAML
{
class Node;
}

// Friday's overlay animation as the game keeps it, from entities/friday.yaml (liblandstalker's
// SpriteData::GetFridayRulesYaml): the operands of UpdateFridayAnimation's code (fridayanimation.asm)
// read per release, its sway table with the code bytes after it that a sway index can reach, and
// the 15 waypoint paths (FridayAnimation1-15). How the states run them is friday/Friday.h.
struct FridayRules
{
    // sprite: her overlay sprite's VDP size word and tile word (every state that places her writes
    // both), the graphic and VRAM tile her frames load from and to (LoadFridayTiles), and the tiles
    // a wing frame loads (LoadFridayFrame)
    uint16_t size = 0;
    uint16_t tile = 0;
    uint32_t graphic = 0;
    uint16_t vram = 0;
    uint16_t frame_tiles = 0;
    // fly_up: where she appears (Y, X) and the Y she rises a tick
    uint16_t fly_up_y = 0;
    uint16_t fly_up_x = 0;
    uint16_t fly_up_speed = 0;
    // sway (CalcFridaySway, ApplyFridaySwayX): the count's step a tick, X's centre, the count past
    // which the flight ends; the table's 8 bytes then the 56 code bytes after them (read-only), as
    // the index (the count / 4, mirrored past 8) reads them: up to $3F
    uint16_t sway_step = 0;
    uint16_t sway_centre = 0;
    uint8_t sway_end = 0;
    static constexpr std::size_t SWAY_TABLE = 8;
    std::array<int8_t, 0x40> sway{};
    // hover: the Y she moves a tick and X's centre
    uint16_t hover_speed = 0;
    uint16_t hover_x = 0;
    // shake: what she moves each way a tick
    uint16_t shake_step = 0;
    // perch: where she sits (Y, X)
    uint16_t perch_y = 0;
    uint16_t perch_x = 0;
    // fly_down: the Y she drops a tick
    uint16_t fly_down_speed = 0;
    // spell: the tiles a spell frame loads; the counts its second and third frames load at and
    // those frames; the sound with the third; the count it ends at; the flash's colour and the two
    // CRAM write commands it goes to
    uint16_t spell_tiles = 0;
    uint8_t spell_second_at = 0;
    uint16_t spell_second_frame = 0;
    uint8_t spell_third_at = 0;
    uint16_t spell_third_frame = 0;
    uint16_t spell_sound = 0;
    uint8_t spell_end = 0;
    uint16_t flash_colour = 0;
    std::array<uint32_t, 2> flash_cram{};
    // path: the count's step a tick on a path
    uint16_t path_flap_step = 0;
    // paths: PATH_1 first, each where it starts (Y, X) and its moves: steps + 1 ticks to (x, y)
    struct Move
    {
        uint16_t steps = 0;
        uint16_t x = 0;
        uint16_t y = 0;
        bool operator==(const Move&) const = default;
    };
    struct Path
    {
        uint16_t y = 0;
        uint16_t x = 0;
        std::vector<Move> moves;
        bool operator==(const Path&) const = default;
    };
    static constexpr std::size_t PATHS = 15;
    std::vector<Path> paths;

    bool operator==(const FridayRules&) const = default;
};

// The rules in a parsed friday.yaml. Throws, naming where and what, unless it holds every section
// and key once and nothing else, numbers each operand can hold (a quick count 1 to 8), the table's
// 8 and the 56 past it signed bytes, and 15 paths of words, each move's steps at most $7FFF.
FridayRules ParseFridayRules(const YAML::Node& root, const std::string& where);

#endif // _FRIDAY_RULES_H_
