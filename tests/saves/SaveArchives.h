#ifndef _TESTS_SAVE_ARCHIVES_H_
#define _TESTS_SAVE_ARCHIVES_H_

// What the save file's tests share (SaveFile.cpp: a made-up archive, SaveFileArchives.cpp: the real ones):
// random states, and what a load of a state's save must give, field by field

#include "saves/SaveFile.h"
#include "script/ScriptLibrary.h"

#include <cstdint>
#include <iterator>
#include <random>
#include <string>
#include <type_traits>
#include <vector>

namespace save_tests
{
    using Variable = script::ScriptLibrary::Variable;
    using Lifetime = world::Lifetime;

    inline Variable MakeVariable(const std::string& name, Variable::Type type, Lifetime lifetime = Lifetime::SAVED)
    {
        Variable variable;
        variable.name = name;
        variable.type = type;
        variable.lifetime = lifetime;
        return variable;
    }

    inline std::vector<Variable> MakeVariables()
    {
        using Type = Variable::Type;
        return {MakeVariable("visits", Type::U32), MakeVariable("speed", Type::F64), MakeVariable("ratio", Type::F64),
                MakeVariable("met", Type::BOOL),   MakeVariable("depth", Type::I32), MakeVariable("small", Type::U8),
                MakeVariable("now", Type::U8, Lifetime::SESSION)};
    }

    // Every field of the state is saved, or left out for a reason, here. A field added to one of these
    // structs stops this from compiling: decide whether a save must hold it (docs/save_format.md,
    // src/saves/SaveFile.cpp: Write, Read, AsLoaded, and a new format version after the first release),
    // then name it here, and give it a random value in RandomState, which doesn't compile either.
    //
    // from as a load of its save gives it, into, a new game's state of the same archive
    inline GameState Expected(const GameState& from, const saves::SaveArchive& archive)
    {
        GameState into(from.rules, [](uint16_t) { return uint8_t{0xFF}; });
        const auto& [rules, flags, chests, rooms_visited, inventory, equipped, gold, health, max_health, status, location,
                     original_room, play_frames, values, transient] = from;
        (void)rules; // The archive's
        into.flags = flags;
        into.chests = chests;
        into.rooms_visited = rooms_visited;
        for (uint16_t item = 0; item < inventory.Count(); ++item)
        {
            into.inventory.SetQuantity(item, inventory.Quantity(item));
        }
        into.equipped = equipped;
        into.gold = gold;
        into.health = health;
        into.max_health = max_health;
        into.status = status & 0x1F; // Bits 6 and 7 are the walking code's scratch; no code uses 5
        into.original_room = original_room;
        into.play_frames = play_frames;
        into.values = values;

        const auto& [room, position] = location;
        const auto& [x, y, sub_x, sub_y, z, facing] = position;
        into.location.room = room;
        into.location.position.x = x;
        into.location.position.y = y;
        (void)sub_x; // A load puts the player in the middle of the cell, on its highest floor
        (void)sub_y;
        (void)z;
        into.location.position.sub_x = archive.sub_x;
        into.location.position.sub_y = archive.sub_y;
        into.location.position.z = 0;
        into.location.position.facing = facing;

        // Not saved in the original either, but for the hit's strength: 0 as a game loads
        const auto& [sword_charge, temp_health, item_being_used, menu_locked, pickup_locked, attack_locked, session_values,
                     room_values, combat, look, friday] = transient;
        (void)sword_charge, (void)temp_health, (void)item_being_used, (void)menu_locked, (void)pickup_locked, (void)attack_locked;
        (void)session_values, (void)room_values, (void)look, (void)friday;
        // (Question 1 of the design: the poison's and paralysis' counters aren't kept, as in the original)
        const auto& [hurt_timer, special_animation, pending_hit, charged_sword, poison_steps, poison_hits_left, paralysis_timer,
                     paralysis_checks, boots_steps, status_icon_counter, golden_statue_timer, gaia_attack_queued, effect_tiles, hurt,
                     no_rotate, no_draw, hit_effect] = combat;
        (void)hurt_timer, (void)special_animation, (void)charged_sword, (void)poison_steps, (void)poison_hits_left;
        (void)paralysis_timer, (void)paralysis_checks, (void)boots_steps, (void)status_icon_counter, (void)golden_statue_timer;
        (void)gaia_attack_queued, (void)effect_tiles, (void)hurt, (void)no_rotate, (void)no_draw, (void)hit_effect;
        const auto& [code, strength] = pending_hit;
        (void)code;
        into.transient.combat.pending_hit.strength = strength;
        return into;
    }

    // Any state the archive can have, what isn't saved included
    inline GameState RandomState(const saves::SaveArchive& archive, std::mt19937& random)
    {
        const auto any = [&](std::size_t count) { return static_cast<int>(random() % count); };
        const auto give = [&](auto& number) { number = static_cast<std::remove_reference_t<decltype(number)>>(random()); };
        GameState state = *archive.new_game;
        auto& [rules, flags, chests, rooms_visited, inventory, equipped, gold, health, max_health, status, location, original_room,
               play_frames, values, transient] = state;
        (void)rules;
        location.room = static_cast<uint16_t>(any(archive.rooms.size()));
        auto& [x, y, sub_x, sub_y, z, facing] = location.position;
        x = any(256), y = any(256), sub_x = any(16), sub_y = any(16), z = any(0x200);
        facing = static_cast<Facing>(any(4));
        original_room = static_cast<uint16_t>(any(archive.rooms.size()));
        give(health), give(max_health), give(gold), give(status), give(play_frames);
        // Few or many, so that there are long runs, gaps and empty sets
        for (FlagSet* set : {&flags, &chests, &rooms_visited})
        {
            const int of_ten = any(11);
            for (std::size_t id = 0; id < set->Count(); ++id)
            {
                set->Set(static_cast<uint16_t>(id), any(10) < of_ten);
            }
        }
        for (uint16_t item = 0; item < inventory.Count(); ++item)
        {
            inventory.SetQuantity(item, any(inventory.MaxQuantity(item) + 2u) - 1);
        }
        for (std::size_t slot = 0; slot < equipped.size(); ++slot)
        {
            equipped[slot].reset();
            if (any(4) != 0)
            {
                equipped[slot] = *std::next(archive.worn[slot].begin(), any(archive.worn[slot].size()));
            }
        }
        for (const Variable& variable : archive.variables)
        {
            if (variable.lifetime != Lifetime::SAVED || any(4) == 0)
            {
                continue;
            }
            const std::string key = script::VariableKey(variable.name);
            if (variable.type == Variable::Type::F64)
            {
                const double value = script::BitsFloat(static_cast<int64_t>(uint64_t{random()} << 32 | random()));
                values[key] = script::FloatBits(value == value ? value : 0.5);
                continue;
            }
            int64_t minimum = 0;
            int64_t maximum = 0;
            script::TypeRange(variable.type, minimum, maximum);
            values[key] = minimum + static_cast<int64_t>(random() % static_cast<uint64_t>(maximum - minimum + 1));
        }

        auto& [sword_charge, temp_health, item_being_used, menu_locked, pickup_locked, attack_locked, session_values, room_values,
               combat, look, friday] = transient;
        give(sword_charge), give(temp_health), give(item_being_used), give(look.graphic), give(friday.current);
        menu_locked = pickup_locked = attack_locked = any(2) != 0;
        session_values["lua.now"] = any(256);
        room_values["condition.1.x"] = any(256);
        auto& [hurt_timer, special_animation, pending_hit, charged_sword, poison_steps, poison_hits_left, paralysis_timer,
               paralysis_checks, boots_steps, status_icon_counter, golden_statue_timer, gaia_attack_queued, effect_tiles, hurt,
               no_rotate, no_draw, hit_effect] = combat;
        give(hurt_timer), give(special_animation), give(pending_hit.code), give(pending_hit.strength), give(charged_sword);
        give(poison_steps), give(poison_hits_left), give(paralysis_timer), give(paralysis_checks), give(boots_steps);
        give(status_icon_counter), give(golden_statue_timer), give(gaia_attack_queued), give(effect_tiles.a280), give(hit_effect);
        hurt = no_rotate = no_draw = any(2) != 0;
        return state;
    }
}

#endif // _TESTS_SAVE_ARCHIVES_H_
