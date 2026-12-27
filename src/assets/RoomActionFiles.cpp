#include "RoomActionFiles.h"

#include "ConditionFiles.h"
#include "script/ScriptLibrary.h"

#include <landstalker/rooms/RoomActions.h>

#include <map>
#include <stdexcept>

namespace RoomActionFiles {

namespace R = Landstalker::RoomActions;

RoomAct::RoomActionList Read(const std::string& text, const std::vector<std::string>& room_names, int flag_count,
    const std::string& archive_name)
{
    const std::string where = std::string(PATH) + " in " + archive_name;
    const std::string file = std::string(PATH).substr(std::string(PATH).find_last_of('/') + 1);
    std::map<std::string, int64_t> indices;
    for (std::size_t i = 0; i < room_names.size(); ++i)
    {
        indices.emplace(room_names[i], static_cast<int64_t>(i));
    }
    R::RoomNames rooms;
    rooms.name = [&room_names](int64_t room) -> std::optional<std::string>
    {
        return room >= 0 && room < static_cast<int64_t>(room_names.size()) ? std::optional<std::string>(room_names[room]) : std::nullopt;
    };
    rooms.index = [&indices](const std::string& name) -> std::optional<int64_t>
    {
        const auto it = indices.find(name);
        return it == indices.cend() ? std::nullopt : std::optional<int64_t>(it->second);
    };
    const R::RoomActionList list = R::FromYaml(text, rooms, where);
    R::Limits limits;
    limits.flag_count = flag_count;
    limits.room_count = static_cast<int64_t>(room_names.size());
    R::Validate(list, limits, where);
    RoomAct::RoomActionList out;
    for (std::size_t i = 0; i < list.size(); ++i)
    {
        const R::Entry& in = list[i];
        RoomAct::Entry e;
        e.where = where + ": " + R::Describe(list, i, rooms);
        e.name = file + ": " + R::Describe(list, i, rooms);
        if (in.raw)
        {
            // Kept in the file so that a ROM or disassembly's unknown code can be written back, but
            // nothing here can run it
            throw std::runtime_error(e.where + " is raw code (" + (in.raw->reason.empty() ? std::string("not read") : in.raw->reason) +
                "): the engine runs only room actions written as data or Lua");
        }
        switch (in.key)
        {
        case R::Entry::Key::ROOM: e.key = RoomAct::Entry::Key::ROOM; break;
        case R::Entry::Key::ORIGINAL_ROOM: e.key = RoomAct::Entry::Key::ORIGINAL_ROOM; break;
        case R::Entry::Key::TREE_WARP_CLEARING: e.key = RoomAct::Entry::Key::TREE_WARP_CLEARING; break;
        case R::Entry::Key::NONE: throw std::logic_error(e.where + " has no key but isn't raw");
        }
        e.room = static_cast<uint16_t>(in.room);
        e.continues = in.continues;
        e.tree_warp = { in.tree_warp.music, in.tree_warp.flag, in.tree_warp.scan };
        e.lua = in.lua;
        for (const auto& action : in.body)
        {
            e.body.push_back(ConditionFiles::ConvertAction(action));
        }
        out.entries.push_back(std::move(e));
    }
    RoomAct::Index(out);
    return out;
}

void CheckLua(const RoomAct::RoomActionList& list, const script::ScriptLibrary* scripts)
{
    std::vector<script::RoomActionText> texts;
    for (const RoomAct::Entry& entry : list.entries)
    {
        if (entry.lua)
        {
            texts.push_back({entry.where, entry.name.empty() ? entry.where : entry.name, *entry.lua});
        }
    }
    // All in one scratch Lua state
    const script::ScriptLibrary defaults;
    const std::vector<script::Problem> problems =
        texts.empty() ? std::vector<script::Problem>{} : script::CheckLuaRoomActions(scripts ? *scripts : defaults, texts);
    std::string text;
    for (std::size_t n = 0; n < problems.size(); ++n)
    {
        if (n == 0 || problems[n].where != problems[n - 1].where)
        {
            text += (text.empty() ? "" : "\n") + problems[n].where + " (Lua) can't run:";
        }
        text += "\n" + problems[n].Text();
    }
    if (!text.empty())
    {
        throw std::runtime_error(text);
    }
}

} // namespace RoomActionFiles
