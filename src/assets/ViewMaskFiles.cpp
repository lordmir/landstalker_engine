#include "ViewMaskFiles.h"

#include "TileSwaps.h"

#include <landstalker/rooms/ViewMasks.h>

#include <stdexcept>

namespace ViewMaskFiles {

namespace V = Landstalker::ViewMasks;

std::map<uint16_t, std::vector<RoomViewMask>> Read(const std::string& text, const std::vector<std::string>& room_names,
    const std::string& archive_name)
{
    std::map<std::string, int64_t> indices;
    for (std::size_t i = 0; i < room_names.size(); ++i)
    {
        indices.emplace(room_names[i], static_cast<int64_t>(i));
    }
    Landstalker::RoomActions::RoomNames rooms;
    rooms.name = [&room_names](int64_t room) -> std::optional<std::string>
    {
        return room >= 0 && room < static_cast<int64_t>(room_names.size()) ? std::optional<std::string>(room_names[room]) : std::nullopt;
    };
    rooms.index = [&indices](const std::string& name) -> std::optional<int64_t>
    {
        const auto it = indices.find(name);
        return it == indices.cend() ? std::nullopt : std::optional<int64_t>(it->second);
    };
    const V::ViewMaskList list = V::FromYaml(text, rooms, std::string(PATH) + " in " + archive_name);
    std::map<uint16_t, std::vector<RoomViewMask>> out;
    for (const auto& [room, rects] : list)
    {
        std::vector<RoomViewMask>& masks = out[static_cast<uint16_t>(room)];
        for (const V::Rect& r : rects)
        {
            RoomViewMask mask;
            mask.x = static_cast<int>(r.x);
            mask.y = static_cast<int>(r.y);
            mask.width = static_cast<int>(r.width);
            mask.height = static_cast<int>(r.height);
            mask.foreground = r.layer != V::Layer::BACKGROUND;
            mask.background = r.layer != V::Layer::FOREGROUND;
            masks.push_back(mask);
        }
    }
    return out;
}

void Check(const RoomGraphics& room, const std::vector<RoomViewMask>& masks, const std::string& where)
{
    const RoomMap& map = room.map;
    for (std::size_t i = 0; i < masks.size(); ++i)
    {
        const RoomViewMask& mask = masks[i];
        const std::string what = where + ": " + std::string(PATH) + "'s rectangle " + std::to_string(i) + " (" +
            std::to_string(mask.x) + ", " + std::to_string(mask.y) + ", " + std::to_string(mask.width) + "x" + std::to_string(mask.height) + ")";
        if (mask.x < map.left || mask.y < map.top || mask.x + mask.width > map.left + map.width || mask.y + mask.height > map.top + map.height)
        {
            throw std::runtime_error(what + " isn't inside the map (cells " + std::to_string(map.left) + "-" +
                std::to_string(map.left + map.width - 1) + " across, " + std::to_string(map.top) + "-" +
                std::to_string(map.top + map.height - 1) + " down)");
        }
        for (const RoomTileSwap& swap : room.tile_swaps)
        {
            ForEachTileSwapLayerCell(swap, [&](bool foreground, int to_x, int to_y, int, int)
            {
                if ((foreground ? mask.foreground : mask.background) && to_x >= mask.x && to_y >= mask.y &&
                    to_x < mask.x + mask.width && to_y < mask.y + mask.height)
                {
                    throw std::runtime_error(what + " holds (" + std::to_string(to_x) + ", " + std::to_string(to_y) + ") of the " +
                        (foreground ? "foreground" : "background") + ", which tile swap " + std::to_string(swap.trigger) + " writes");
                }
            });
        }
    }
}

} // namespace ViewMaskFiles
