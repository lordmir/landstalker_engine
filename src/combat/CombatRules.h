#ifndef _COMBAT_RULES_H_
#define _COMBAT_RULES_H_

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace YAML
{
class Node;
}

// The combat values the game keeps in its code, from entities/combat.yaml (liblandstalker's
// SpriteData::GetCombatRulesYaml): the operands of the combat routines, read per release, by
// section and key. Each value is a number or a list of them; which keys there are, and how many
// numbers each holds, is COMBAT_KEYS. Nothing here is the game's logic: the code that runs these
// values (src/combat, from CB3 on) reads them by name.
struct CombatRules
{
    struct Key
    {
        const char* section;
        const char* key;
        std::size_t count; // 1: a number; more: a list of that many
        int64_t minimum;   // each number from this
        int64_t maximum;   // to this
    };
    // Every key the file holds, in its order
    static const std::vector<Key>& Keys();

    // By "section.key"
    std::map<std::string, std::vector<int64_t>> values;

    // The value (or a list's index-th), by section and key; throws std::out_of_range for a key
    // there isn't
    int64_t Get(const std::string& section, const std::string& key, std::size_t index = 0) const;
    const std::vector<int64_t>& GetList(const std::string& section, const std::string& key) const;
};

// The rules in a parsed combat.yaml. Throws, naming where and what, unless it holds every section
// and key once, nothing else, and numbers each key's operand can hold.
CombatRules ParseCombatRules(const YAML::Node& root, const std::string& where);

#endif // _COMBAT_RULES_H_
