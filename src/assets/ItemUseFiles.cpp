#include "ItemUseFiles.h"

#include <map>
#include <stdexcept>

namespace ItemUseFiles {

namespace I = Landstalker::ItemUse;

Landstalker::ItemUse::ItemUseData Read(const AssetFiles& files, const std::vector<std::string>& room_names, int flag_count, int item_count)
{
    std::map<std::string, int64_t> indices;
    for (std::size_t i = 0; i < room_names.size(); ++i)
    {
        indices.emplace(room_names[i], static_cast<int64_t>(i));
    }
    I::RoomNames rooms;
    rooms.name = [&room_names](int64_t room) -> std::optional<std::string>
    {
        return room >= 0 && room < static_cast<int64_t>(room_names.size()) ? std::optional<std::string>(room_names[room]) : std::nullopt;
    };
    rooms.index = [&indices](const std::string& name) -> std::optional<int64_t>
    {
        const auto it = indices.find(name);
        return it == indices.cend() ? std::nullopt : std::optional<int64_t>(it->second);
    };
    const auto text = [&](const std::string& path) -> std::optional<std::string>
    {
        const auto bytes = files.Read(path);
        return bytes ? std::optional<std::string>(std::string(bytes->begin(), bytes->end())) : std::nullopt;
    };
    std::map<std::string, std::string> found;
    const auto module = text(MODULE_PATH);
    if (!module)
    {
        throw std::runtime_error(std::string(MODULE_PATH) + " is missing from " + files.GetName());
    }
    found.emplace(MODULE_PATH, *module);
    if (const auto list = files.List(FOLDER))
    {
        for (const auto& name : *list)
        {
            if (!name.empty() && name.back() == '/')
            {
                throw std::runtime_error(std::string(FOLDER) + "/" + name + " in " + files.GetName() + ": item-use files have no subfolders");
            }
            const std::string path = std::string(FOLDER) + "/" + name;
            found.emplace(path, text(path).value_or(""));
        }
    }
    else
    {
        for (int64_t id = 0; id < item_count && id <= I::MAX_INDEX; ++id)
        {
            const std::string path = std::string(FOLDER) + "/" + I::GetFileName(id);
            if (const auto t = text(path))
            {
                found.emplace(path, *t);
            }
        }
    }
    const std::string where = " in " + files.GetName();
    I::ItemUseData data = I::AllFromYaml(found, rooms);
    I::Limits limits;
    limits.flag_count = flag_count;
    limits.item_count = item_count;
    limits.room_count = static_cast<int64_t>(room_names.size());
    for (const auto& [id, e] : data.entries)
    {
        const std::string file = std::string(FOLDER) + "/" + I::GetFileName(id) + where;
        I::Validate(e, limits, file);
        for (const auto* pass : { e.pre ? &*e.pre : nullptr, e.post ? &*e.post : nullptr })
        {
            if (pass && pass->raw)
            {
                // Kept in the file so that a ROM or disassembly's unknown code can be written back,
                // but nothing here can run it
                throw std::runtime_error(file + ": " + (pass == &*e.pre ? "Pre" : "Post") + " is raw code (" +
                    (pass->raw->reason.empty() ? std::string("not read") : pass->raw->reason) +
                    "): the engine runs only item handlers written as data or Lua");
            }
        }
    }
    return data;
}

} // namespace ItemUseFiles
