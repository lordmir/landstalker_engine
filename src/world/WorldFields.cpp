#include "WorldFields.h"

#include <array>

namespace world
{
    namespace
    {
        constexpr bool P = true;  // on the player
        constexpr bool E = true;  // on an entity
        constexpr bool N = false; // not

        // Bodies and writability as liblandstalker's Conditions has them (tests/lua/WorldFields.cpp),
        // but facing, which an entity has too here (the Lua API's: the YAML conditions read the
        // player's alone)
        constexpr std::array<FieldInfo, static_cast<std::size_t>(Field::COUNT_)> FIELDS = {{
            {"x", Field::X, Kind::INT, P, E, false, 0},
            {"y", Field::Y, Kind::INT, P, E, false, 0},
            {"sub_x", Field::SUB_X, Kind::INT, P, E, false, 0},
            {"sub_y", Field::SUB_Y, Kind::INT, P, E, false, 0},
            {"fine_x", Field::FINE_X, Kind::INT, P, E, false, 0},
            {"fine_y", Field::FINE_Y, Kind::INT, P, E, false, 0},
            {"z", Field::Z, Kind::INT, P, E, false, 0, false, true, 0xFFFF},
            {"z_low", Field::Z_LOW, Kind::INT, P, E, false, 0},
            {"floor", Field::FLOOR, Kind::INT, P, E, false, 0},
            {"on_floor", Field::ON_FLOOR, Kind::BOOL, P, E, false, 0},
            {"facing", Field::FACING, Kind::FACING, P, E, false, 0, false, true},
            {"action", Field::ACTION, Kind::INT, P, E, false, 0, false, true, 0xFFFF},
            {"previous_action", Field::PREVIOUS_ACTION, Kind::INT, P, E, false, PREV_ACTION, false, true, 0xFFFF},
            {"fall_jump_rate", Field::FALL_JUMP_RATE, Kind::INT, P, N, false, 0},
            {"hurt_timer", Field::HURT_TIMER, Kind::INT, P, N, false, PLAYER_STATUS, false, true},
            {"special_animation", Field::SPECIAL_ANIMATION, Kind::INT, P, N, false, PLAYER_STATUS},
            {"standing_on", Field::STANDING_ON, Kind::BODY, P, E, false, 0},
            {"hostile", Field::HOSTILE, Kind::BOOL, N, E, false, 0, false, true},
            {"invincible", Field::INVINCIBLE, Kind::BOOL, N, E, false, HEALTH},
            {"health", Field::HEALTH, Kind::INT, N, E, false, HEALTH},
            {"parked", Field::PARKED, Kind::PARKED, N, E, false, 0},
            {"gravity", Field::GRAVITY, Kind::BOOL, N, E, true, 0},
            {"ground_type", Field::GROUND_TYPE, Kind::INT, N, E, false, 0},
            {"hitbox_z_end_low", Field::HITBOX_Z_END_LOW, Kind::INT, N, E, false, 0},
            {"chest_opened", Field::CHEST_OPENED, Kind::BOOL, N, E, false, CHEST_INDEX},
            {"not_solid", Field::NOT_SOLID, Kind::BOOL, N, E, true, 0},
            {"walk_backwards", Field::WALK_BACKWARDS, Kind::BOOL, P, E, true, 0},
            {"type", Field::TYPE, Kind::INT, N, E, false, 0, true},
            {"speed", Field::SPEED, Kind::INT, P, E, false, LUA_STATE, true, true},
            {"size", Field::SIZE, Kind::INT, P, E, false, LUA_STATE, true},
            {"height", Field::HEIGHT, Kind::INT, P, E, false, LUA_STATE, true},
            {"graphic", Field::GRAPHIC, Kind::INT, P, E, false, LUA_STATE, true, false, 0xFF, true},
            {"hidden", Field::HIDDEN, Kind::BOOL, N, E, false, LUA_STATE, true},
            {"carried", Field::CARRIED, Kind::BOOL, N, E, false, LUA_STATE, true},
            {"liftable", Field::LIFTABLE, Kind::BOOL, N, E, false, LUA_STATE, true, true},
            {"no_rotate", Field::NO_ROTATE, Kind::BOOL, N, E, false, LUA_STATE, true, true},
            {"frictionless", Field::FRICTIONLESS, Kind::BOOL, N, E, false, LUA_STATE, true, true},
            {"no_draw", Field::NO_DRAW, Kind::BOOL, P, E, false, LUA_STATE, true, true},
            {"ai_state", Field::AI_STATE, Kind::INT, P, E, false, ENEMY_AI, true, true},
            {"ai_counter", Field::AI_COUNTER, Kind::INT, N, E, false, ENEMY_AI, true, true},
            {"anim_phase", Field::ANIM_PHASE, Kind::INT, P, E, false, ENEMY_AI, true, true},
            {"hurt", Field::HURT, Kind::BOOL, P, E, false, ENEMY_AI, true, true},
            {"centre_x", Field::CENTRE_X, Kind::INT, P, E, false, ENEMY_AI, true, false, 0xFFFF},
            {"centre_y", Field::CENTRE_Y, Kind::INT, P, E, false, ENEMY_AI, true, false, 0xFFFF},
            {"behaviour_param", Field::BEHAVIOUR_PARAM, Kind::INT, N, E, false, ENEMY_AI, true},
            {"invulnerable", Field::INVULNERABLE, Kind::BOOL, N, E, false, ENEMY_AI, true, true},
            {"behaviour_command", Field::BEHAVIOUR_COMMAND, Kind::INT, N, E, false, ENEMY_AI, true},
            {"z_end", Field::Z_END, Kind::INT, P, E, false, ENEMY_AI, true, true, 0xFFFF},
            {"alt_anim_bank", Field::ALT_ANIM_BANK, Kind::BOOL, N, E, false, ENEMY_AI, true, true},
            {"frame_dirty", Field::FRAME_DIRTY, Kind::BOOL, N, E, false, ENEMY_AI, true},
            // (API 14, CB12A)
            {"animation", Field::ANIMATION, Kind::INT, N, E, false, ENEMY_AI, true, true, 0xFFFF},
            {"animation_frame", Field::ANIMATION_FRAME, Kind::INT, N, E, false, ENEMY_AI, true, true, 0xFFFF},
            {"anim_ctrl", Field::ANIM_CTRL, Kind::INT, P, E, false, ENEMY_AI, true, true, 0xFF, true},
            {"fall_rate", Field::FALL_RATE, Kind::INT, N, E, false, ENEMY_AI, true, true},
            {"repeat_word", Field::REPEAT_WORD, Kind::INT, N, E, false, ENEMY_AI, true, true, 0xFFFF},
            {"layout_dirty", Field::LAYOUT_DIRTY, Kind::BOOL, N, E, false, ENEMY_AI, true, true},
            // (API 14, CB12B)
            {"tile_source", Field::TILE_SOURCE, Kind::INT, N, E, false, ENEMY_AI, true, true, 0xFFFF},
            {"hflip", Field::HFLIP, Kind::BOOL, N, E, false, ENEMY_AI, true, true},
            // (API 16)
            {"sprite_type", Field::SPRITE_TYPE, Kind::INT, P, N, false, LUA_STATE, true, true, 0xFF, true},
            {"anim_flags", Field::ANIM_FLAGS, Kind::INT, P, E, false, LUA_STATE, true, true, 0xFF, true},
        }};

        constexpr std::array<std::string_view, 11> FEATURES = {
            "game_state", "health", "chest_index", "previous_action", "player_status", "playback", "attack_bits",
            "memory", "lua_state", "damage_bit", "enemy_ai"};

        constexpr bool InOrder()
        {
            for (std::size_t i = 0; i < FIELDS.size(); ++i)
            {
                if (static_cast<std::size_t>(FIELDS[i].field) != i)
                {
                    return false;
                }
            }
            return true;
        }
        static_assert(InOrder(), "FIELDS must be in the Field order");
    }

    std::string_view FeatureName(uint32_t feature)
    {
        for (std::size_t bit = 0; bit < FEATURES.size(); ++bit)
        {
            if (feature == (1u << bit))
            {
                return FEATURES[bit];
            }
        }
        return {};
    }

    std::string FeatureNames(uint32_t features)
    {
        std::string names;
        for (std::size_t bit = 0; bit < FEATURES.size(); ++bit)
        {
            if (features & (1u << bit))
            {
                names += (names.empty() ? "" : ", ") + std::string(FEATURES[bit]);
            }
        }
        return names;
    }

    uint32_t FindFeature(std::string_view name)
    {
        for (std::size_t bit = 0; bit < FEATURES.size(); ++bit)
        {
            if (FEATURES[bit] == name)
            {
                return 1u << bit;
            }
        }
        return 0;
    }

    std::span<const FieldInfo> Fields()
    {
        return FIELDS;
    }

    const FieldInfo& GetField(Field field)
    {
        return FIELDS.at(static_cast<std::size_t>(field));
    }

    const FieldInfo* FindField(std::string_view name)
    {
        for (const FieldInfo& info : FIELDS)
        {
            if (info.name == name)
            {
                return &info;
            }
        }
        return nullptr;
    }
}
