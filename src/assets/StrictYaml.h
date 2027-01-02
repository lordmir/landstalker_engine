#ifndef _STRICT_YAML_H_
#define _STRICT_YAML_H_

// Reading a YAML file strictly: every key the file must have once and no other, and each value of the
// kind and in the range it must be. Everything throws std::runtime_error, naming the file and the place.

#include "AssetFiles.h"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace strict_yaml
{

[[noreturn]] inline void Refuse(const std::string& what)
{
    throw std::runtime_error(what);
}

// A node, and where it is, for the errors
class Value
{
public:
    // A whole file's root: where names the file ("screens/fades.yaml in us.zip")
    static Value File(YAML::Node root, std::string where) { return {std::move(root), std::move(where), ": "}; }

    const std::string& Where() const { return where; }

    int64_t Number(int64_t least, int64_t most) const
    {
        long long number = 0;
        if (!node.IsScalar() || !YAML::convert<long long>::decode(node, number) || number < least || number > most)
        {
            Refuse(where + " must be a number from " + std::to_string(least) + " to " + std::to_string(most));
        }
        return number;
    }
    int Int(int64_t least, int64_t most) const { return static_cast<int>(Number(least, most)); }

    // The name of a file of the archive
    std::string Name() const
    {
        if (!node.IsScalar() || !IsAssetName(node.Scalar()))
        {
            Refuse(where + " must be the name of a file");
        }
        return node.Scalar();
    }
    // One of names: its index
    std::size_t OneOf(const std::vector<std::string>& names) const
    {
        const auto found = node.IsScalar() ? std::find(names.begin(), names.end(), node.Scalar()) : names.end();
        if (found == names.end())
        {
            std::string list;
            for (const auto& name : names)
            {
                list += (list.empty() ? "" : ", ") + name;
            }
            Refuse(where + " must be one of " + list);
        }
        return static_cast<std::size_t>(found - names.begin());
    }

    // A list's values: count of them, or at least least
    std::vector<Value> List(std::size_t count) const
    {
        auto list = ListOfAtLeast(0);
        if (list.size() != count)
        {
            Refuse(where + " must be a list of " + std::to_string(count));
        }
        return list;
    }
    std::vector<Value> ListOfAtLeast(std::size_t least) const
    {
        if (!node.IsSequence() || node.size() < least)
        {
            Refuse(where + " must be a list" + (least > 0 ? " of at least " + std::to_string(least) : ""));
        }
        std::vector<Value> list;
        for (std::size_t i = 0; i < node.size(); ++i)
        {
            list.push_back(Value(node[i], where + "[" + std::to_string(i) + "]", "."));
        }
        return list;
    }
    const YAML::Node& Node() const { return node; }

    // A value in this one (a map)
    Value Child(YAML::Node child, const std::string& key) const { return {std::move(child), where + separator + key, "."}; }

private:
    Value(YAML::Node node, std::string where, const char* separator) : node(std::move(node)), where(std::move(where)), separator(separator) {}

    YAML::Node node;
    std::string where;
    const char* separator; // From where to a key
};

// A map with exactly these keys, each once (but that the optional ones may be missing)
class Map
{
public:
    Map(const Value& value, const std::vector<std::string>& keys, const std::vector<std::string>& optional = {})
        : map(value)
    {
        const std::string& where = value.Where();
        if (!value.Node().IsMap())
        {
            Refuse(where + " must be a map");
        }
        for (const auto& entry : value.Node())
        {
            const std::string key = entry.first.IsScalar() ? entry.first.Scalar() : std::string();
            if (std::count(keys.begin(), keys.end(), key) == 0 && std::count(optional.begin(), optional.end(), key) == 0)
            {
                Refuse(where + " has an unknown key " + key);
            }
            if (!values.emplace(key, entry.second).second)
            {
                Refuse(where + " has " + key + " twice");
            }
        }
        for (const auto& key : keys)
        {
            if (values.count(key) == 0)
            {
                Refuse(where + " lacks " + key);
            }
        }
    }

    // A key's value: one of keys, or an optional one it Has
    Value operator[](const std::string& key) const { return map.Child(values.at(key), key); }
    bool Has(const std::string& key) const { return values.count(key) > 0; }

private:
    Value map;
    std::map<std::string, YAML::Node> values;
};

} // namespace strict_yaml

#endif // _STRICT_YAML_H_
