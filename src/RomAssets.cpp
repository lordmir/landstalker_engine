#include "RomAssets.h"
#include "RomValidation.h"
#include "Utils.h"

#include <landstalker/audio/AudioTablesYaml.h>
#include <landstalker/audio/InstrumentParamsYaml.h>
#include <landstalker/audio/SoundEventYaml.h>
#include <landstalker/audio/YmInstrumentYaml.h>
#include <landstalker/main/GraphicsData.h>
#include <landstalker/main/Rom.h>
#include <landstalker/main/RomLabels.h>
#include <landstalker/main/RoomData.h>
#include <landstalker/main/SpriteData.h>
#include <landstalker/main/StringData.h>
#include <landstalker/misc/Labels.h>
#include <landstalker/misc/Utils.h>

#include <stdexcept>

namespace
{
    // Not const: liblandstalker's GetTilePixels isn't
    TileImages ToTileImages(Landstalker::Tileset& tileset)
    {
        TileImages images;
        images.width = static_cast<int>(tileset.GetTileWidth());
        images.height = static_cast<int>(tileset.GetTileHeight());
        images.bpp = static_cast<int>(tileset.GetTileBitDepth());
        images.tiles.reserve(tileset.GetTileCount());
        for (std::size_t i = 0; i < tileset.GetTileCount(); ++i)
        {
            images.tiles.push_back(tileset.GetTilePixels(static_cast<int>(i)));
        }
        return images;
    }
}

RomAssets::RomAssets(const std::filesystem::path& rom_path)
{
    ValidateLandstalkerRom(rom_path);
    rom = std::make_unique<Landstalker::Rom>(rom_path.string());
    graphics_data = std::make_unique<Landstalker::GraphicsData>(*rom);
    string_data = std::make_unique<Landstalker::StringData>(*rom);
    // Room names (and the like) come from liblandstalker's built-in labels, which start out empty
    Landstalker::Labels::InitDefaults();
    try
    {
        room_data = std::make_unique<Landstalker::RoomData>(*rom);
    }
    catch (const std::exception& e)
    {
        // e.g. a ROM hack whose room table points outside the ROM: the text and HUD still work
        rooms_error = std::string("The ROM's rooms can't be read: ") + e.what();
    }
    try
    {
        sprite_data = std::make_unique<Landstalker::SpriteData>(*rom);
        // Sprite ids are dense: the game indexes its sprite tables by them
        while (sprite_count <= 0xFF && sprite_data->IsSprite(static_cast<uint8_t>(sprite_count)))
        {
            ++sprite_count;
        }
    }
    catch (const std::exception& e)
    {
        // As for the rooms: everything else still works, just without sprites
        sprite_data.reset();
        sprites_error = std::string("The ROM's sprites can't be read: ") + e.what();
    }
    encoding = std::make_unique<TextEncoding>(string_data->GetCharsets(),
        GetSpaceAdvance(rom->get_region() == Landstalker::RomOffsets::Region::JP));

    // liblandstalker decodes every one of these tables with the main charset
    const auto& sd = *string_data;
    for (std::size_t i = 0; i < sd.GetMainStringCount(); ++i)
    {
        strings.main.push_back(encoding->Decode(sd.GetMainString(i)));
    }
    for (std::size_t i = 0; i < sd.GetCharNameCount(); ++i)
    {
        strings.character_names.push_back(encoding->Decode(sd.GetCharName(i)));
    }
    for (std::size_t i = 0; i < sd.GetSpecialCharNameCount(); ++i)
    {
        strings.special_names.push_back(encoding->Decode(sd.GetSpecialCharName(i)));
        strings.talk_sfx.push_back(sd.GetSpecialCharTalkSfx(i));
    }
    strings.default_name = encoding->Decode(sd.GetDefaultCharName());
    for (std::size_t i = 0; i < sd.GetItemNameCount(); ++i)
    {
        strings.item_names.push_back(encoding->Decode(sd.GetItemName(i)));
    }
    for (std::size_t i = 0; i < sd.GetMenuStrCount(); ++i)
    {
        strings.menu.push_back(encoding->Decode(sd.GetMenuStr(i)));
    }
}

RomAssets::~RomAssets() = default;

std::string RomAssets::GetDescription() const
{
    return rom->get_description();
}

bool RomAssets::IsEnglish() const
{
    const auto region = rom->get_region();
    return region == Landstalker::RomOffsets::Region::US || region == Landstalker::RomOffsets::Region::UK;
}

TileImages RomAssets::GetTileImages(const std::string& name) const
{
    // The fonts the text system uses belong to StringData (MainFont) or GraphicsData (MenuFont), as
    // does everything else
    for (const auto& tilesets : {string_data->GetAllTilesets(), graphics_data->GetAllTilesets()})
    {
        const auto it = tilesets.find(name);
        if (it == tilesets.end())
        {
            continue;
        }
        return ToTileImages(*it->second->GetData());
    }
    throw std::runtime_error("Tileset \"" + name + "\" not found in ROM");
}

std::vector<uint16_t> RomAssets::GetPalette(const std::string& name) const
{
    const auto palettes = graphics_data->GetAllPalettes();
    auto it = palettes.find(name);
    if (it == palettes.end())
    {
        throw std::runtime_error("Palette \"" + name + "\" not found in ROM");
    }
    return unpack_vec<uint16_t>(*it->second->GetBytes());
}

TilemapData RomAssets::GetTextboxTilemap(const std::string& name) const
{
    for (const auto& entry : string_data->GetTextboxMaps())
    {
        if (entry->GetName() == name)
        {
            return ToTilemapData(*entry->GetData());
        }
    }
    throw std::runtime_error("Tilemap \"" + name + "\" not found in ROM");
}

std::size_t RomAssets::GetRoomCount() const
{
    return room_data ? room_data->GetRoomCount() : 0;
}

SoundBank RomAssets::GetSoundBank() const
{
    const auto music = std::make_unique<Landstalker::MusicData>(*rom);
    const auto audio = std::make_unique<Landstalker::AudioData>(*rom);
    SoundBank bank;
    bank.instruments = Landstalker::YmInstrumentsToYamlText(music->GetYmInstruments());
    bank.parameters = Landstalker::InstrumentParamsToYamlText(music->GetInstrumentParams());
    bank.samples = Landstalker::PcmSampleTableToYamlText(audio->GetPcmSampleTable());
    bank.pcm0 = audio->GetPcmBank0();
    bank.pcm1 = audio->GetPcmBank1();
    const auto& tracks = music->GetMusicSlotMap();
    for (std::size_t i = 0; i < tracks.size(); ++i)
    {
        bank.tracks[1 + i] = Landstalker::MusicTrackToYamlText(music->GetMusicTrackPool().at(tracks[i]));
    }
    const auto& effects = music->GetSfxSlotMap();
    for (std::size_t i = 0; i < effects.size(); ++i)
    {
        bank.tracks[0x41 + i] = Landstalker::SfxEntryToYamlText(music->GetSfxPool().at(effects[i]));
    }
    return bank;
}

RoomGraphics RomAssets::GetRoom(uint16_t index) const
{
    if (!room_data)
    {
        throw std::runtime_error(rooms_error);
    }
    if (index >= room_data->GetRoomCount())
    {
        throw std::out_of_range("Room " + std::to_string(index) + " not found in ROM (it has " +
            std::to_string(room_data->GetRoomCount()) + " rooms)");
    }
    const auto room = room_data->GetRoom(index);
    const std::string room_error = "Room " + std::to_string(index) + " (" + room->name + ") in ROM ";

    // RoomData's own lookups by index or name only assert that the room's references exist, so
    // check them here: a modified ROM could hold anything
    std::shared_ptr<Landstalker::TilesetEntry> tileset;
    for (const auto& entry : room_data->GetTilesets())
    {
        if (entry->GetIndex() == room->tileset)
        {
            tileset = entry;
            break;
        }
    }
    if (!tileset)
    {
        throw std::runtime_error(room_error + "uses tileset " + std::to_string(room->tileset) + ", which doesn't exist");
    }
    const auto& palettes = room_data->GetRoomPalettes();
    if (room->room_palette >= palettes.size())
    {
        throw std::runtime_error(room_error + "uses room palette " + std::to_string(room->room_palette) + ", which doesn't exist");
    }
    const auto map_entry = room_data->GetMaps().find(room->map);
    if (map_entry == room_data->GetMaps().end())
    {
        throw std::runtime_error(room_error + "uses map " + room->map + ", which doesn't exist");
    }
    // The primary blockset, then the secondary: the order the map's block indices count in
    const auto blocksets = room_data->GetBlocksetsForRoom(index);
    for (const auto& entry : blocksets)
    {
        if (!entry)
        {
            throw std::runtime_error(room_error + "uses a blockset that doesn't exist");
        }
    }

    RoomGraphics out;
    out.info.index = index;
    out.info.name = room->name;
    out.info.display_name = Landstalker::wstr_to_utf8(room->GetDisplayName());
    out.info.map = room->map;
    out.info.tileset = tileset->GetName();
    out.info.primary_blockset = blocksets.front()->GetName();
    out.info.secondary_blockset = blocksets.back()->GetName();
    out.info.palette = palettes[room->room_palette]->GetName();
    out.info.min_level = room->room_z_begin;
    out.info.max_level = room->room_z_end;
    out.info.bgm = room->bgm;
    // A room that stands in for another as the story goes on (a variant) is the other room, its
    // "original", for its warps and where its pits and ladders lead (GetOriginalRoomNum,
    // roomwarps.asm: the last entry naming it as the variant gives the original)
    uint16_t original = index;
    for (const auto& transition : room_data->GetTransitions(index))
    {
        if (transition.dst_rm == index)
        {
            original = transition.src_rm;
        }
    }
    out.info.original = original;
    // The original's entries of the game's tables (LoadFallClimbDests): none, or a room that isn't
    // there (which the game couldn't load either), is nowhere to go
    if (room_data->HasFallDestination(original) && room_data->GetFallDestination(original) < room_data->GetRoomCount())
    {
        out.info.fall_destination = room_data->GetFallDestination(original);
    }
    if (room_data->HasClimbDestination(original) && room_data->GetClimbDestination(original) < room_data->GetRoomCount())
    {
        out.info.climb_destination = room_data->GetClimbDestination(original);
    }

    out.tileset = ToTileImages(*tileset->GetData());
    for (const auto& entry : blocksets)
    {
        for (const auto& block : *entry->GetData())
        {
            RoomBlock& added = out.blocks.emplace_back();
            for (std::size_t i = 0; i < added.tiles.size(); ++i)
            {
                added.tiles[i] = block.GetTile(i).GetTileValue();
            }
        }
    }

    // The room's 13 colours, in the line as SetRoomPal (mapload.asm) sets it
    const auto palette = palettes[room->room_palette]->GetData();
    out.palette[1] = 0x0CCC;
    for (uint8_t i = 2; i <= 14; ++i)
    {
        out.palette[i] = palette->GetColour(i).GetGenesis();
    }

    const auto map = map_entry->second->GetData();
    out.map.left = map->GetLeft();
    out.map.top = map->GetTop();
    out.map.width = map->GetWidth();
    out.map.height = map->GetHeight();
    const uint16_t cells = map->GetSize();
    out.map.foreground.reserve(cells);
    out.map.background.reserve(cells);
    for (uint16_t i = 0; i < cells; ++i)
    {
        out.map.foreground.push_back(map->GetBlock(i, Landstalker::Tilemap3D::Layer::FG).value);
        out.map.background.push_back(map->GetBlock(i, Landstalker::Tilemap3D::Layer::BG).value);
    }
    out.map.heightmap_width = map->GetHeightmapWidth();
    out.map.heightmap_height = map->GetHeightmapHeight();
    out.map.heightmap.reserve(static_cast<std::size_t>(out.map.heightmap_width) * out.map.heightmap_height);
    for (int y = 0; y < out.map.heightmap_height; ++y)
    {
        for (int x = 0; x < out.map.heightmap_width; ++x)
        {
            out.map.heightmap.push_back(map->GetHeightmapCell({x, y}));
        }
    }

    // A warp joins two rooms, and holds a doorway cell in each: this room's is (x1, y1) if it is
    // room1, otherwise (x2, y2), as RoomToYaml writes a warp's source. A variant room (see
    // RoomInfo::original) has its own warps, then its original's (LoadAllWarps, roomwarps.asm).
    auto warps = room_data->GetWarpsForRoom(index);
    std::vector<uint16_t> warp_rooms(warps.size(), index);
    if (original != index)
    {
        const auto original_warps = room_data->GetWarpsForRoom(original);
        warps.insert(warps.end(), original_warps.begin(), original_warps.end());
        warp_rooms.resize(warps.size(), original);
    }
    for (std::size_t i = 0; i < warps.size(); ++i)
    {
        const auto& warp = warps[i];
        const bool first = warp.room1 == warp_rooms[i];
        RoomWarp& added = out.warps.emplace_back();
        added.x = first ? warp.x1 : warp.x2;
        added.y = first ? warp.y1 : warp.y2;
        added.width = warp.x_size;
        added.height = warp.y_size;
        added.target = first ? warp.room2 : warp.room1;
        added.target_x = first ? warp.x2 : warp.x1;
        added.target_y = first ? warp.y2 : warp.y1;
        added.first = first;
        added.type = static_cast<RoomWarp::Type>(warp.type); // The same four types, in the same order
    }
    // liblandstalker's door cells are heightmap cells
    for (const auto& door : room_data->GetDoors(index))
    {
        out.doors.push_back({door.x + RoomMap::HEIGHTMAP_OFFSET, door.y + RoomMap::HEIGHTMAP_OFFSET, static_cast<uint8_t>(door.size)});
    }
    CheckRoomReferences(out, room_error.substr(0, room_error.size() - 1));
    return out;
}

std::optional<SpriteSheet> RomAssets::GetSprite(uint8_t id) const
{
    if (!sprite_data)
    {
        throw std::runtime_error(sprites_error);
    }
    if (id >= sprite_count)
    {
        throw std::out_of_range("Sprite " + std::to_string(id) + " not found in ROM (it has " +
            std::to_string(sprite_count) + " sprites)");
    }
    Landstalker::SpriteData::SpriteSheet sheet;
    Landstalker::SpriteData::SpriteMetadata metadata;
    std::vector<std::string> animation_names;
    try
    {
        sheet = sprite_data->MakeSpriteSheet(id);
        metadata = sprite_data->GetSpriteMetadata(id);
        animation_names = sprite_data->GetSpriteAnimations(id);
    }
    catch (const std::exception& e)
    {
        // e.g. an animation naming a frame that doesn't exist, in a modified ROM
        throw std::runtime_error("Sprite " + std::to_string(id) + " in ROM can't be read: " + e.what());
    }

    SpriteSheet out;
    if (sheet.frame_count == 0)
    {
        return out; // No frames, so nothing to animate (no release has such a sprite)
    }
    out.frame_width = sheet.cell_width;
    out.frame_height = sheet.cell_height;
    out.origin_x = sheet.origin.x;
    out.origin_y = sheet.origin.y;
    // Cut the sheet into its cells: cell k is frame k
    const auto& pixels = sheet.image.GetPixels();
    const std::size_t image_width = sheet.image.GetWidth();
    out.frames.reserve(sheet.frame_count);
    for (unsigned int k = 0; k < sheet.frame_count; ++k)
    {
        const std::size_t x0 = (k % sheet.columns) * static_cast<std::size_t>(sheet.cell_width);
        const std::size_t y0 = (k / sheet.columns) * static_cast<std::size_t>(sheet.cell_height);
        auto& frame = out.frames.emplace_back();
        frame.reserve(static_cast<std::size_t>(sheet.cell_width) * sheet.cell_height);
        for (int y = 0; y < sheet.cell_height; ++y)
        {
            const auto row = pixels.begin() + static_cast<std::ptrdiff_t>((y0 + y) * image_width + x0);
            frame.insert(frame.end(), row, row + sheet.cell_width);
        }
    }
    // GetSpriteMetadata keeps the animations by name, which needn't be the game's order: take
    // them in the sprite's own order instead
    for (const auto& name : animation_names)
    {
        const auto it = metadata.animations.find(name);
        if (it == metadata.animations.end())
        {
            throw std::runtime_error("Sprite " + std::to_string(id) + " in ROM: animation " + name + " has no frames");
        }
        auto& animation = out.animations.emplace_back();
        for (const int frame : it->second)
        {
            if (frame < 0 || static_cast<unsigned int>(frame) >= sheet.frame_count)
            {
                throw std::runtime_error("Sprite " + std::to_string(id) + " in ROM: animation " + name + " has a frame that isn't in its sheet");
            }
            animation.push_back(static_cast<uint16_t>(frame));
        }
    }
    return out;
}

std::optional<std::array<uint16_t, 16>> RomAssets::GetPlayerPalette() const
{
    // Palette line 2 as LoadPlayerPalette (screeninit.asm) loads it, then as UpdateEquipPal
    // (equipmentpaletteswap.asm) sets the armour's and sword's colours with nothing equipped:
    // entry 0 of each swap table
    const auto get_swap = [](const std::map<std::string, std::shared_ptr<Landstalker::PaletteEntry>>& palettes,
        const std::string& name)
    {
        const auto it = palettes.find(name);
        if (it == palettes.end())
        {
            throw std::runtime_error("Palette \"" + name + "\" not found in ROM");
        }
        return it->second->GetData();
    };
    const auto player = graphics_data->GetPlayerPalette()->GetData();
    const auto armour = get_swap(graphics_data->GetArmourPalettes(), Landstalker::RomLabels::Graphics::ARMOUR_PAL_SWAPS + ":0");
    const auto sword = get_swap(graphics_data->GetSwordPalettes(), Landstalker::RomLabels::Graphics::SWORD_PAL_SWAPS + ":0");

    std::array<uint16_t, 16> out{}; // Colour 0 is transparent
    for (uint8_t i = 1; i < out.size(); ++i)
    {
        out[i] = player->GetColour(i).GetGenesis();
    }
    for (const uint8_t i : {11, 12})
    {
        out[i] = armour->GetColour(i).GetGenesis();
    }
    for (const uint8_t i : {13, 14})
    {
        out[i] = sword->GetColour(i).GetGenesis();
    }
    return out;
}
