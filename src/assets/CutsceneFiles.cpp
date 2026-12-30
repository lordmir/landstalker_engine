#include "CutsceneFiles.h"

#include <landstalker/cutscenes/CutsceneCode.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <functional>
#include <map>
#include <stdexcept>
#include <utility>

namespace CutsceneFiles {

namespace C = Landstalker::Cutscenes;

namespace {

std::string Hex(int64_t v, int digits)
{
    char buf[24];
    std::snprintf(buf, sizeof(buf), "0x%0*llX", digits, static_cast<long long>(v));
    return buf;
}

std::string Text(const std::vector<uint8_t>& bytes)
{
    return std::string(bytes.begin(), bytes.end());
}

// A room value: RoomNNN, one of rooms.yaml's names
bool IsRoomName(const std::string& s)
{
    return s.size() > 4 && s.compare(0, 4, "Room") == 0 && std::all_of(s.begin() + 4, s.end(), [](char c) { return c >= '0' && c <= '9'; });
}

// Every value of the step (the operands of its map and lists, the steps of its blocks)
void ForEachValue(const C::Value& v, const std::function<void(const std::string& key, const C::Value&)>& fn, const std::string& key = "")
{
    fn(key, v);
    for (const auto& item : v.items) ForEachValue(item, fn, key);
    for (const auto& [k, f] : v.fields) ForEachValue(f, fn, k);
}

// The archive's limits on one body: rooms rooms.yaml has, flags under flag_count, items under item_count
void CheckLimits(const C::Value& body, const std::string& where, const std::vector<std::string>& room_names, int flag_count, int item_count)
{
    C::ForEachStep(body, "Do", [&](const C::Value& step, const std::string& at)
        {
            if (!step.IsMap() || step.fields.size() != 1) return;
            const std::string& op = step.fields[0].first;
            const C::Value& operand = step.fields[0].second;
            if ((op == "set_flag" || op == "clear_flag") && operand.IsInt() && (operand.number < 0 || operand.number >= flag_count))
            {
                throw std::runtime_error(where + ": " + at + ": flag " + Hex(operand.number, 3) + " is past state/state.yaml's " +
                    std::to_string(flag_count) + " flags");
            }
            if (op == "take_item" && operand.IsInt() && (operand.number < 0 || operand.number >= item_count))
            {
                throw std::runtime_error(where + ": " + at + ": item " + Hex(operand.number, 2) + " is past the inventory's " +
                    std::to_string(item_count) + " items");
            }
            ForEachValue(operand, [&](const std::string&, const C::Value& v)
                {
                    if (v.IsStr() && IsRoomName(v.text) && std::find(room_names.begin(), room_names.end(), v.text) == room_names.end())
                    {
                        throw std::runtime_error(where + ": " + at + ": " + v.text + " is not a room of rooms/rooms.yaml");
                    }
                });
        });
}

int64_t Number(const C::Value& v, const std::string& where, int64_t max)
{
    if (!v.IsInt() || v.number < 0 || v.number > max)
    {
        throw std::runtime_error(where + " must be a number from 0 to " + std::to_string(max));
    }
    return v.number;
}

} // namespace

Landstalker::Cutscenes::CutsceneSet Read(const AssetFiles& files, const std::vector<std::string>& room_names, int flag_count, int item_count)
{
    const std::string archive = " in " + files.GetName();
    C::CutsceneSet set;
    // The cutscene files, by index from 0, with no gap
    std::map<int, std::string> found;
    if (const auto list = files.List(FOLDER))
    {
        for (const auto& name : *list)
        {
            if (!name.empty() && name.back() == '/')
            {
                throw std::runtime_error(std::string(FOLDER) + "/" + name + archive + ": cutscene files have no subfolders");
            }
            const std::string path = std::string(FOLDER) + "/" + name;
            if (path == HELPERS_PATH)
            {
                continue;
            }
            const auto index = C::CutsceneIndex(name.size() > 5 ? name.substr(0, name.size() - 5) : name);
            if (!index || name.size() < 5 || name.compare(name.size() - 5, 5, ".yaml") != 0)
            {
                throw std::runtime_error(path + archive + ": not a cutscene file (CutsceneNNN.yaml) nor " + HELPERS_PATH);
            }
            found.emplace(*index, path);
        }
    }
    else
    {
        for (int index = 0; index < 0x200; ++index)
        {
            const std::string path = C::FileName(index);
            if (!files.Read(path))
            {
                break;
            }
            found.emplace(index, path);
        }
    }
    if (found.empty())
    {
        throw std::runtime_error(std::string("no cutscene files (") + FOLDER + "/CutsceneNNN.yaml)" + archive);
    }
    int expected = 0;
    for (const auto& [index, path] : found)
    {
        if (index != expected)
        {
            throw std::runtime_error(C::FileName(expected) + " is missing" + archive + ": the cutscenes are numbered from 0 with no gap");
        }
        ++expected;
        const auto bytes = files.Read(path);
        const std::string where = path + archive;
        C::Cutscene c = C::FromYaml(bytes ? Text(*bytes) : std::string(), where);
        if (c.index != index)
        {
            throw std::runtime_error(where + ": its Index is " + std::to_string(c.index));
        }
        if (c.raw)
        {
            // Kept so that a ROM's or disassembly's unknown code can be written back, but nothing
            // here can run it
            throw std::runtime_error(where + ": Raw code (" + (c.raw->reason.empty() ? std::string("not read") : c.raw->reason) +
                "): the engine runs only cutscenes written as steps or Lua");
        }
        CheckLimits(c.body, where, room_names, flag_count, item_count);
        set.cutscenes.push_back(std::move(c));
    }
    const auto helpers = files.Read(HELPERS_PATH);
    if (!helpers)
    {
        throw std::runtime_error(std::string(HELPERS_PATH) + " is missing" + archive);
    }
    set.helpers = C::HelpersFromYaml(Text(*helpers), std::string(HELPERS_PATH) + archive);
    for (const auto& h : set.helpers)
    {
        const std::string where = std::string(HELPERS_PATH) + archive + ": " + h.name;
        if (h.raw)
        {
            throw std::runtime_error(where + ": Raw code (" + (h.raw->reason.empty() ? std::string("not read") : h.raw->reason) +
                "): the engine runs only helpers written as steps");
        }
        CheckLimits(h.body, where, room_names, flag_count, item_count);
    }
    try
    {
        C::Check(set);
    }
    catch (const std::exception& e)
    {
        throw std::runtime_error(std::string(FOLDER) + "/" + archive + ": " + e.what());
    }
    return set;
}

NewGameRules::IntroEnd ReadIntroEnd(const Landstalker::Cutscenes::CutsceneSet& set, const std::vector<uint16_t>& cutscenes,
    const std::vector<std::string>& room_names)
{
    NewGameRules::IntroEnd end;
    end.cutscenes = cutscenes;
    end.location.position = EntityPosition{ 0, 0, 0, 0, 0, Facing::NORTH_EAST };
    bool took = false, room = false, cell = false;
    // The location the last load_room loaded, and the one before it
    std::optional<StateLocation> loaded, left;
    const std::array<std::pair<const char*, Facing>, 4> facings = { std::pair{ "NE", Facing::NORTH_EAST }, std::pair{ "SE", Facing::SOUTH_EAST },
        std::pair{ "SW", Facing::SOUTH_WEST }, std::pair{ "NW", Facing::NORTH_WEST } };
    // A cutscene's steps (by index, or a call's target by name: a cutscene or a helper), as a
    // straight run of steps
    const auto steps_of = [&set](const std::optional<int>& index, const std::string& target, const std::string& from) -> const C::Value& {
        if (index)
        {
            if (*index < 0 || static_cast<std::size_t>(*index) >= set.cutscenes.size())
            {
                throw std::runtime_error(from + " names " + target + ": there are " + std::to_string(set.cutscenes.size()) + " cutscenes");
            }
            const C::Cutscene& c = set.cutscenes[static_cast<std::size_t>(*index)];
            if (!c.lua.empty() || c.raw)
            {
                throw std::runtime_error(C::FileName(*index) + ": the intro's end is read from steps, not Lua or raw code");
            }
            return c.body;
        }
        const C::Helper* helper = set.FindHelper(target);
        if (!helper || helper->raw)
        {
            throw std::runtime_error(from + " calls " + target + ": the intro's end follows a call to a cutscene's or a helper's steps");
        }
        return helper->body;
    };
    // Steps read in order, a call's in its place (CSA_0112's bsr to CSA_015A: its steps the caller's)
    std::function<void(const C::Value&, const std::string&, int)> read = [&](const C::Value& body, const std::string& name, int depth) {
        for (std::size_t k = 0; k < body.items.size(); ++k)
        {
            const C::Value& step = body.items[k];
            const std::string at = name + ": Do[" + std::to_string(k) + "]";
            const std::string op = step.Op();
            if (op == "if" || op == "repeat" || op == "for_each_entity" || op == "goto")
            {
                throw std::runtime_error(at + ": " + op + ": the intro's end is read from a straight run of steps");
            }
            if (op == "set_flag")
            {
                throw std::runtime_error(at + ": the intro's end clears flags (clear_flag), sets none");
            }
            if (!step.IsMap() || step.fields.size() != 1)
            {
                continue;
            }
            const C::Value& v = step.fields[0].second;
            if (op == "call")
            {
                // The format's targets: CutsceneNNN (or a helper's name), or {helper: name}
                const C::Value* named = v.IsStr() ? &v : v.Find("helper");
                if (!named || !named->IsStr() || depth >= 16)
                {
                    throw std::runtime_error(at + ": call: the intro's end follows a call of a cutscene or a helper, up to 16 deep");
                }
                const std::optional<int> index = v.IsStr() ? C::CutsceneIndex(named->text) : std::nullopt;
                read(steps_of(index, named->text, at), (index ? C::FileName(*index) : "helper " + named->text) + " (called at " + at + ")",
                     depth + 1);
                continue;
            }
            // A room load: where the steps have put the player so far is the room it loads, the one
            // the next load leaves
            if (op == "load_room")
            {
                left = std::exchange(loaded, end.location);
                continue;
            }
            if (op == "friday")
            {
                // friday: hide clears g_FridayAnimation1 (and her sprite's Y); else current and next
                if (v.IsStr() && v.text == "hide")
                {
                    end.friday_current = 0;
                    continue;
                }
                for (const auto& [key, value] : v.fields)
                {
                    const std::string where = at + ": friday " + key;
                    const auto symbol = value.IsStr() ? C::Symbol("FRIDAY_" + value.text) : std::nullopt;
                    const int64_t state = symbol ? *symbol : Number(value, where, 0xFF);
                    if (state < 0 || state > 0xFF || (key != "current" && key != "next"))
                    {
                        throw std::runtime_error(where + " must be current or next, a Friday state");
                    }
                    (key == "next" ? end.friday_next : end.friday_current) = static_cast<uint8_t>(state);
                }
                continue;
            }
            if (op == "take_item")
            {
                end.consume_item = static_cast<uint16_t>(Number(v, at + ": take_item", 0xFF));
                took = true;
            }
            else if (op == "clear_flag")
            {
                end.flags_cleared.push_back(static_cast<uint16_t>(Number(v, at + ": clear_flag", 0xFFFF)));
            }
            else if (op == "set" && v.IsMap())
            {
                if (const C::Value* r = v.Find("room"))
                {
                    const auto found = r->IsStr() ? std::find(room_names.begin(), room_names.end(), r->text) : room_names.end();
                    if (found == room_names.end())
                    {
                        throw std::runtime_error(at + ": set room must name a room of rooms/rooms.yaml");
                    }
                    end.location.room = static_cast<uint16_t>(found - room_names.begin());
                    room = true;
                }
                if (const C::Value* r = v.Find("original_room"))
                {
                    const auto found = r->IsStr() ? std::find(room_names.begin(), room_names.end(), r->text) : room_names.end();
                    if (found == room_names.end())
                    {
                        throw std::runtime_error(at + ": set original_room must name a room of rooms/rooms.yaml");
                    }
                    end.original_room = static_cast<uint16_t>(found - room_names.begin());
                }
                if (const C::Value* w = v.Find("playback"); w && w->IsMap())
                {
                    if (const C::Value* word = w->Find("word"))
                    {
                        end.playback_word = static_cast<uint16_t>(Number(*word, at + ": set playback word", 0xFFFF));
                    }
                }
                const C::Value* p = v.Find("player");
                if (!p || !p->IsMap())
                {
                    continue;
                }
                EntityPosition& pos = end.location.position;
                for (const auto& [key, value] : p->fields)
                {
                    const std::string where = at + ": player " + key;
                    if ((key == "cell" || key == "sub") && (!value.IsList() || value.items.size() != 2))
                    {
                        throw std::runtime_error(where + " must be [x, y]");
                    }
                    if (key == "cell")
                    {
                        pos.x = static_cast<int>(Number(value.items[0], where, 0xFF));
                        pos.y = static_cast<int>(Number(value.items[1], where, 0xFF));
                        cell = true;
                    }
                    else if (key == "sub")
                    {
                        pos.sub_x = static_cast<int>(Number(value.items[0], where, 0x0F));
                        pos.sub_y = static_cast<int>(Number(value.items[1], where, 0x0F));
                    }
                    else if (key == "z")
                    {
                        pos.z = static_cast<int>(Number(value, where, 0xFFFF));
                    }
                    else if (key == "facing")
                    {
                        const auto f = std::find_if(facings.begin(), facings.end(), [&](const auto& x) { return value.IsStr() && value.text == x.first; });
                        if (f == facings.end())
                        {
                            throw std::runtime_error(where + " must be NE, SE, SW or NW");
                        }
                        pos.facing = f->second;
                    }
                }
            }
        }
    };
    for (const uint16_t index : cutscenes)
    {
        read(steps_of(static_cast<int>(index), C::CutsceneName(index), "the intro's end"), C::FileName(index), 0);
    }
    if (!took || !room || !cell)
    {
        throw std::runtime_error(std::string("the intro's end (") + (cutscenes.empty() ? std::string("no cutscenes") : C::CutsceneName(cutscenes.front()) +
            (cutscenes.size() > 1 ? " to " + C::CutsceneName(cutscenes.back()) : std::string())) + ") must take an item and set the room and the player's cell");
    }
    // The room the last load leaves: the one the load before it loaded
    end.left = left;
    return end;
}

} // namespace CutsceneFiles
