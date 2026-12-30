// world_fields_test: the guard that the two condition languages share one vocabulary. Every field
// of liblandstalker's Conditions (the archive's YAML conditions) but CELL, an x/y pair the evaluator
// reads as X and Y, is a field of the engine's table (world::Fields, which the Lua API names) of the
// same name, on the same bodies, as writable, and encoded alike (facing, parked, standing_on). And
// the engine's table has no field that liblandstalker's lacks but those marked lua_only (TYPE and API
// 2's), the Lua API's alone. Needs no ROM or archive.

#include "../collision/Check.h"

#include "world/WorldFields.h"

#include <landstalker/behaviours/Conditions.h>

#include <cstdio>
#include <string>

namespace C = Landstalker::Conditions;

int main()
{
    int compared = 0;
    for (uint8_t i = 0; i < static_cast<uint8_t>(C::Field::COUNT); ++i)
    {
        const C::Field field = static_cast<C::Field>(i);
        // CELL, and the room actions' own fields (rooms/room_actions.yaml's: not a condition's)
        if (field == C::Field::CELL || C::GetFieldInfo(field).room_action_only)
        {
            continue;
        }
        const C::FieldInfo& theirs = C::GetFieldInfo(field);
        const world::FieldInfo* ours = world::FindField(theirs.name);
        CHECK_MSG(ours != nullptr, std::string("liblandstalker's field ") + theirs.name + " isn't in world::Fields");
        if (!ours)
        {
            continue;
        }
        ++compared;
        const std::string name = theirs.name;
        CHECK_MSG(ours->player == ((theirs.on & C::ON_PLAYER) != 0), name + ": on the player differs");
        // The Lua API gives facing on entities too (RotationAndSize is in every sprite), and (API 11)
        // walk_backwards (CombatFlags', which a unicorn's dodge sets): a superset
        if (ours->field != world::Field::FACING && ours->field != world::Field::WALK_BACKWARDS)
        {
            CHECK_MSG(ours->entity == ((theirs.on & C::ON_ENTITY) != 0), name + ": on entities differs");
        }
        else
        {
            CHECK_MSG(ours->entity || !(theirs.on & C::ON_ENTITY), name + ": on entities differs");
        }
        CHECK_MSG(ours->writable == theirs.writable, name + ": writability differs");
        // The encodings
        const auto kind_of = [](C::ValueType type) {
            switch (type)
            {
            case C::ValueType::BOOL: return world::Kind::BOOL;
            case C::ValueType::FACING: return world::Kind::FACING;
            case C::ValueType::PARKED: return world::Kind::PARKED;
            case C::ValueType::STANDING_ON: return world::Kind::BODY;
            default: return world::Kind::INT;
            }
        };
        CHECK_MSG(ours->kind == kind_of(theirs.type), name + ": the value's encoding differs");
        if (theirs.type == C::ValueType::FACING)
        {
            CHECK_MSG(theirs.minimum == 0 && theirs.maximum == 3, name + ": facing isn't 0-3");
        }
    }
    // The engine's fields: liblandstalker's (less CELL), and the Lua API's own (lua_only: TYPE and
    // API 2's), none of them liblandstalker's
    int lua_only = 0;
    for (const world::FieldInfo& info : world::Fields())
    {
        if (info.lua_only)
        {
            ++lua_only;
            const auto theirs = C::FindField(std::string(info.name));
            CHECK_MSG(!theirs || C::GetFieldInfo(*theirs).room_action_only, std::string(info.name) + " is lua_only but a YAML condition's");
        }
        else
        {
            CHECK_MSG(!info.lua_writable || C::FindField(std::string(info.name)), std::string(info.name) + ": writable by Lua");
        }
    }
    CHECK_EQ(compared + lua_only, static_cast<int>(world::Fields().size()));
    CHECK(world::FindField("type") != nullptr && world::FindField("type")->lua_only && !C::FindField("type"));
    // The encodings' constants
    CHECK_EQ(int64_t{world::PLAYER}, C::STANDING_ON_PLAYER);
    CHECK_EQ(int64_t{world::NOBODY}, C::STANDING_ON_NONE);
    CHECK_EQ(int64_t{world::PARKED_NO}, C::PARKED_NO);
    CHECK_EQ(int64_t{world::PARKED_X}, C::PARKED_X);
    CHECK_EQ(int64_t{world::PARKED_XY}, C::PARKED_XY);
    std::printf("world_fields_test: %d passed, %d failed (%d fields compared)\n", check::passed, check::failed, compared);
    return check::failed == 0 ? 0 : 1;
}
