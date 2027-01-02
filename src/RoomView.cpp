#include "RoomView.h"
#include "Graphics.h"
#include "Palette.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace
{
    // The room palette line's colours the Nole warp writes KazaltWarpPalette's pairs to, and draws
    // its stars in: 13 and 14 (NoleWarpKazaltFlash, _nwStarTile: nolewarpfx.asm)
    constexpr std::size_t KAZALT_FIRST_COLOUR = 13;
    // The Nole warp's stars rise from the middle of the game's screen, (160, 112), which is 8 pixels
    // below the player's anchor, where the camera keeps it (160, 104)
    constexpr int STAR_CENTRE_BELOW_ANCHOR = 8;

    // The room as the view draws it: room, with the blocks of its view masks (RoomViewMask) in each
    // layer they mask blank (block 0: every block's square in a layer is its own, so that block's
    // alone is left undrawn). The number of blocks blanked (each layer's cells once, those not
    // blank already), in blanked (if given).
    RoomGraphics WithViewMasks(const RoomGraphics& room, int* blanked = nullptr)
    {
        RoomGraphics out = room;
        RoomMap& map = out.map;
        int count = 0;
        for (const bool foreground : {true, false})
        {
            std::vector<uint16_t>& cells = foreground ? map.foreground : map.background;
            std::vector<uint8_t> done(cells.size(), 0);
            for (const RoomViewMask& mask : room.view_masks)
            {
                if (!(foreground ? mask.foreground : mask.background))
                {
                    continue;
                }
                for (int y = std::max(mask.y, map.top); y < std::min(mask.y + mask.height, map.top + map.height); ++y)
                {
                    for (int x = std::max(mask.x, map.left); x < std::min(mask.x + mask.width, map.left + map.width); ++x)
                    {
                        const std::size_t cell = static_cast<std::size_t>(y - map.top) * map.width + (x - map.left);
                        if (cell < cells.size() && !done[cell])
                        {
                            done[cell] = 1;
                            count += cells[cell] != 0;
                            cells[cell] = 0;
                        }
                    }
                }
            }
        }
        if (blanked)
        {
            *blanked = count;
        }
        return out;
    }
}

RoomView::RoomView(std::shared_ptr<Graphics> graphics, float scale)
    : graphics(std::move(graphics))
    , scale(scale)
{
    // 256 entries, though a room uses 16: SDL keeps a palette's colours in a 256-entry texture on
    // some renderers, and setting only part of it makes WebGL warn about a partial upload
    room_palette.palette = SDL_CreatePalette(static_cast<int>(Colours().size()));
    room_palette.line = VisualEffect::Line::ROOM;
    player_palette.palette = SDL_CreatePalette(static_cast<int>(Colours().size()));
    if (!room_palette.palette || !player_palette.palette)
    {
        const std::string error = SDL_GetError();
        SDL_DestroyPalette(room_palette.palette);
        SDL_DestroyPalette(player_palette.palette);
        throw std::runtime_error("Unable to create the room palettes: " + error);
    }
    // The software renderer scales and blends 8-bit textures pixel by pixel through the palette,
    // several times slower than 32-bit ones; and it draws a mirrored one without its palette (SDL
    // 3.3's SW_RenderCopyEx copies the pixels to a surface of its own, but not the palette), and so one
    // scaled past the output's edge (SW_RunCommandQueue's: a warped row by a part of a pixel)
    const char* renderer_name = SDL_GetRendererName(this->graphics->GetRenderer());
    if (renderer_name && std::string(renderer_name) == SDL_SOFTWARE_RENDERER)
    {
        use_indexed = false;
        software_renderer = true;
    }
}

RoomView::~RoomView()
{
    DestroyTextures();
    DestroySpriteTextures();
    SDL_DestroyPalette(room_palette.palette);
    SDL_DestroyPalette(player_palette.palette);
    for (auto& [key, colours] : sprite_palettes)
    {
        SDL_DestroyPalette(colours.palette);
    }
}

void RoomView::DestroyTextures()
{
    for (auto& texture : layer_parts)
    {
        SDL_DestroyTexture(texture);
        texture = nullptr;
    }
}

void RoomView::DestroyFrameTextures(std::vector<FrameTexture>& textures)
{
    for (const FrameTexture& frame : textures)
    {
        SDL_DestroyTexture(frame.texture);
    }
    textures.clear();
}

void RoomView::DestroySpriteTextures()
{
    DestroyMaskedTextures();
    for (auto& [key, sheet] : sprite_sheets)
    {
        for (auto& [palette, textures] : sheet.frames)
        {
            DestroyFrameTextures(textures);
        }
        sheet.frames.clear();
    }
}

RoomView::Colours RoomView::ToColours(const PaletteColours& palette, const OwnColours& image_own) const
{
    const int level = darkness;
    // Colour 0 is transparent, as are the entries no image uses: what's behind shows through
    Colours colours{};
    for (std::size_t i = 0; i < palette.colours.words.size(); ++i)
    {
        // Each component is 3 bits (in bits 1-3 of its nibble): down by level, stopping at 0
        // (DarkenColour, palette.asm), or up by -level (a cutscene's white fades: BrightenColour).
        // A fade of 58 colours (FadeOutToDarkness's) leaves the colours in undarkened as they are;
        // black is black, though, whatever isn't darkened before. A fade of all 64 (FadeToBlack's)
        // darkens them too.
        const bool shaded = level < 0 || (level > 0 && (level >= BLACK || whole_fade || (palette.undarkened >> i & 1) == 0));
        const uint16_t colour = shaded ? Palette::Shade(palette.colours.words[i], level) : palette.colours.words[i];
        colours[i] = Palette::GenesisToSdlColour(effect.Colour(colour, palette.line));
    }
    for (int value = OwnColours::FIRST; value <= OwnColours::LAST; ++value)
    {
        if (palette.colours.own.Has(value) || image_own.Has(value))
        {
            const OwnColours& from = palette.colours.own.Has(value) ? palette.colours.own : image_own;
            colours[value] = Palette::RgbaToSdl(ShowInLine(from.rgba[value], palette));
        }
    }
    // The Nole warp writes its colours over whatever else it does (NoleWarpKazaltFlash)
    const auto kazalt = effect.KazaltIndex();
    if (palette.line == VisualEffect::Line::ROOM && kazalt && static_cast<std::size_t>(*kazalt) < kazalt_pairs.size())
    {
        colours[KAZALT_FIRST_COLOUR] = Palette::GenesisToSdlColour(kazalt_pairs[*kazalt][0]);
        colours[KAZALT_FIRST_COLOUR + 1] = Palette::GenesisToSdlColour(kazalt_pairs[*kazalt][1]);
    }
    colours[0].a = 0;
    return colours;
}

uint32_t RoomView::ShowInLine(uint32_t rgba, const PaletteColours& palette) const
{
    // (Faded in full whatever the line leaves undarkened: that is the status bar's colours, numbers
    // the code keeps, and no image's own)
    return ShowOwn(rgba, palette.colours.tone, darkness, true, effect, palette.line);
}

void RoomView::SetPaletteColours(PaletteColours& palette, const PaletteLine& line, uint16_t undarkened)
{
    palette.colours = line;
    palette.undarkened = undarkened;
    palette.version = ++colour_changes;
    const Colours shown = ToColours(palette, palette.layer_own);
    SDL_SetPaletteColors(palette.palette, shown.data(), 0, static_cast<int>(shown.size()));
}

void RoomView::CheckImageSize(const RoomLayerImage& image) const
{
    // Checked before a texture is made, so the error says why rather than just that it failed
    if (image.width <= 0 || image.height <= 0)
    {
        throw std::runtime_error("The image has no size (" + std::to_string(image.width) + "x" + std::to_string(image.height) + " pixels)");
    }
    // 0 means the renderer has no limit
    const auto max_size = SDL_GetNumberProperty(SDL_GetRendererProperties(graphics->GetRenderer()), SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, 0);
    if (max_size > 0 && (image.width > max_size || image.height > max_size))
    {
        throw std::runtime_error("The image is " + std::to_string(image.width) + "x" + std::to_string(image.height) +
            " pixels: this renderer's textures can be up to " + std::to_string(max_size) + "x" + std::to_string(max_size));
    }
}

SDL_Texture* RoomView::CreateIndexedTexture(const RoomLayerImage& image, SDL_Palette* image_palette) const
{
    // 8-bit, coloured by a shared palette, so a palette change (e.g. a fade) needs no new upload
    SDL_Texture* texture = SDL_CreateTexture(graphics->GetRenderer(), SDL_PIXELFORMAT_INDEX8, SDL_TEXTUREACCESS_STATIC, image.width, image.height);
    if (texture && SDL_SetTexturePalette(texture, image_palette) && SDL_UpdateTexture(texture, nullptr, image.pixels.data(), image.width))
    {
        SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST);
        return texture;
    }
    const std::string error = SDL_GetError();
    SDL_DestroyTexture(texture);
    SDL_SetError("%s", error.c_str());
    return nullptr;
}

SDL_Texture* RoomView::CreateImageTexture(const RoomLayerImage& image, SDL_Palette* image_palette, const Colours& image_colours)
{
    CheckImageSize(image);
    if (use_indexed)
    {
        if (SDL_Texture* texture = CreateIndexedTexture(image, image_palette))
        {
            return texture;
        }
        // A renderer without 8-bit textures: colour the pixels here from now on
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "No 8-bit textures (%s): using 32-bit ones", SDL_GetError());
        use_indexed = false;
    }
    return CreateRgbaTexture(image, image_colours);
}

SDL_Texture* RoomView::CreateRgbaTexture(const RoomLayerImage& image, const Colours& image_colours) const
{
    std::vector<SDL_Color> rgba(image.pixels.size());
    for (std::size_t i = 0; i < image.pixels.size(); ++i)
    {
        rgba[i] = image_colours[image.pixels[i]];
    }
    return CreateRgbaTexture(rgba, image.width, image.height);
}

SDL_Texture* RoomView::CreateRgbaTexture(const std::vector<SDL_Color>& pixels, int width, int height) const
{
    SDL_Texture* texture = SDL_CreateTexture(graphics->GetRenderer(), SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, width, height);
    if (!texture || !SDL_UpdateTexture(texture, nullptr, pixels.data(), width * static_cast<int>(sizeof(SDL_Color))))
    {
        const std::string error = SDL_GetError();
        SDL_DestroyTexture(texture);
        throw std::runtime_error("Unable to create a " + std::to_string(width) + "x" + std::to_string(height) + " texture: " + error);
    }
    SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST);
    return texture;
}

void RoomView::SetRoom(const RoomGraphics& given)
{
    // Drawn with its view masks' blocks left out, unless masking is off
    int blanked = 0;
    const std::optional<RoomGraphics> masked = mask_view && !given.view_masks.empty() ?
        std::optional<RoomGraphics>(WithViewMasks(given, &blanked)) : std::nullopt;
    const RoomGraphics& room = masked ? *masked : given;
    PaletteColours shown;
    shown.colours = room.palette;
    shown.layer_own = room.own;
    shown.line = VisualEffect::Line::ROOM;
    const Colours colours = ToColours(shown, shown.layer_own);

    // Make every part before replacing any, so a failure leaves the old room showing in its own
    // colours
    std::array<SDL_Texture*, LAYER_PART_COUNT> textures{};
    std::array<RoomLayerImage, LAYER_PART_COUNT> images;
    // Each part's layer and priority, in LayerPart's order
    constexpr std::array<std::pair<RoomLayer, TilePriority>, LAYER_PART_COUNT> parts{{
        {RoomLayer::BACKGROUND, TilePriority::LOW},
        {RoomLayer::FOREGROUND, TilePriority::LOW},
        {RoomLayer::BACKGROUND, TilePriority::HIGH},
        {RoomLayer::FOREGROUND, TilePriority::HIGH},
    }};
    // Where each animation's tiles are, to draw them again as it goes on
    std::vector<AnimatedTiles> new_animated;
    bool any_animated = false;
    for (const auto& animation : room.animations)
    {
        AnimatedTiles& added = new_animated.emplace_back();
        added.animation = animation;
        for (std::size_t i = 0; i < parts.size(); ++i)
        {
            added.placements[i] = FindRoomLayerTiles(room, parts[i].first, parts[i].second, animation.first_tile, animation.tile_count);
            any_animated = any_animated || !added.placements[i].empty();
        }
    }
    try
    {
        for (std::size_t i = 0; i < parts.size(); ++i)
        {
            images[i] = ComposeRoomLayer(room, parts[i].first, parts[i].second);
        }
        const bool was_indexed = use_indexed;
        for (std::size_t i = 0; i < textures.size(); ++i)
        {
            textures[i] = CreateImageTexture(images[i], room_palette.palette, colours);
        }
        if (was_indexed && !use_indexed)
        {
            // Making one turned 8-bit textures off: make the ones before 32-bit too, as the code
            // that updates them (palette changes, animated tiles) now expects
            for (std::size_t i = 0; i < textures.size(); ++i)
            {
                SDL_Texture* rgba = CreateRgbaTexture(images[i], colours);
                SDL_DestroyTexture(textures[i]);
                textures[i] = rgba;
            }
        }
    }
    catch (...)
    {
        for (auto* texture : textures)
        {
            SDL_DestroyTexture(texture);
        }
        throw;
    }
    DestroyTextures();
    HideSprites();
    layer_parts = textures;
    layer_images = use_indexed && !any_animated ? std::array<RoomLayerImage, LAYER_PART_COUNT>{} : std::move(images);
    animated = any_animated ? std::move(new_animated) : std::vector<AnimatedTiles>{};
    animated_colours.reset();
    for (const auto& animation : room.palette_animations)
    {
        for (const int slot : animation.slots)
        {
            // (The room's line's: the code's other lines' are 16-63, which no pixel is)
            if (slot >= 0 && slot < static_cast<int>(room.palette.words.size()))
            {
                animated_colours.set(static_cast<std::size_t>(slot));
            }
        }
        for (const int slot : animation.own_slots)
        {
            if (slot >= OwnColours::FIRST && slot <= OwnColours::LAST)
            {
                animated_colours.set(static_cast<std::size_t>(slot));
            }
        }
    }
    animated_colour_areas = {};
    if (!use_indexed && animated_colours.any())
    {
        // Where the images have those colours, and the animated tiles, whose frames may have them
        for (std::size_t part = 0; part < LAYER_PART_COUNT; ++part)
        {
            const RoomLayerImage& image = layer_images[part];
            SDL_Rect& area = animated_colour_areas[part];
            const auto add = [&area](const SDL_Rect& rect)
            {
                if (area.w == 0)
                {
                    area = rect;
                }
                else
                {
                    SDL_GetRectUnion(&area, &rect, &area);
                }
            };
            for (int y = 0; y < image.height; ++y)
            {
                int first = -1;
                int last = -1;
                for (int x = 0; x < image.width; ++x)
                {
                    const uint8_t pixel = image.pixels[static_cast<std::size_t>(y) * image.width + x];
                    if (animated_colours.test(pixel))
                    {
                        first = first < 0 ? x : first;
                        last = x;
                    }
                }
                if (first >= 0)
                {
                    add(SDL_Rect{first, y, last - first + 1, 1});
                }
            }
            for (const auto& tiles : animated)
            {
                for (const RoomTilePlacement& placement : tiles.placements[part])
                {
                    add(SDL_Rect{placement.x, placement.y, 8, 8});
                }
            }
        }
    }
    room_palette.layer_own = room.own;
    SetPaletteColours(room_palette, room.palette, 0);
    shown_map = room.map;
    shown_map.heightmap.clear();
    masked_blocks = blanked;
    mask_setting_changed = false;
    width = GetRoomPixelWidth(room.map);
    height = GetRoomPixelHeight(room.map);
    CentreOn(width / 2, height / 2);
}

void RoomView::RefreshMap(const RoomGraphics& given)
{
    // The map as drawn: its view masks' blocks blank (and left so whatever the room's map holds there)
    const std::optional<RoomGraphics> masked = mask_view && !given.view_masks.empty() ?
        std::optional<RoomGraphics>(WithViewMasks(given)) : std::nullopt;
    const RoomGraphics& room = masked ? *masked : given;
    const RoomMap& map = room.map;
    if (!layer_parts[0] || mask_setting_changed || map.left != shown_map.left || map.top != shown_map.top ||
        map.width != shown_map.width || map.height != shown_map.height ||
        map.foreground.size() != shown_map.foreground.size() || map.background.size() != shown_map.background.size())
    {
        const int x = centre_x, y = centre_y;
        const bool had_room = layer_parts[0] != nullptr;
        SetRoom(given);
        if (had_room)
        {
            CentreOn(x, y);
        }
        return;
    }
    // Each part's layer and priority, in LayerPart's order
    constexpr std::array<std::pair<RoomLayer, TilePriority>, LAYER_PART_COUNT> parts{{
        {RoomLayer::BACKGROUND, TilePriority::LOW},
        {RoomLayer::FOREGROUND, TilePriority::LOW},
        {RoomLayer::BACKGROUND, TilePriority::HIGH},
        {RoomLayer::FOREGROUND, TilePriority::HIGH},
    }};
    bool changed = false;
    for (std::size_t part = 0; part < LAYER_PART_COUNT; ++part)
    {
        const auto [layer, priority] = parts[part];
        const auto& cells = layer == RoomLayer::FOREGROUND ? map.foreground : map.background;
        const auto& shown = layer == RoomLayer::FOREGROUND ? shown_map.foreground : shown_map.background;
        for (std::size_t cell = 0; cell < cells.size(); ++cell)
        {
            if (cells[cell] == shown[cell])
            {
                continue;
            }
            changed = true;
            const int x = static_cast<int>(cell % static_cast<std::size_t>(map.width));
            const int y = static_cast<int>(cell / static_cast<std::size_t>(map.width));
            RoomLayerImage block = ComposeRoomBlock(room, layer, priority, x, y);
            // Its animated tiles at the frame their animation shows (frame 0 is the tileset's own)
            if (cells[cell] < room.blocks.size())
            {
                for (const AnimatedTiles& tiles : animated)
                {
                    const RoomTileAnimation& animation = tiles.animation;
                    if (tiles.frame == 0)
                    {
                        continue;
                    }
                    const RoomBlock& drawn = room.blocks[cells[cell]];
                    for (int t = 0; t < 4; ++t)
                    {
                        const uint16_t word = drawn.tiles[t];
                        const bool high = (word & RoomBlock::PRIORITY) != 0;
                        const int index = word & RoomBlock::INDEX_MASK;
                        if (high != (priority == TilePriority::HIGH) || index < animation.first_tile ||
                            index >= animation.first_tile + animation.tile_count)
                        {
                            continue;
                        }
                        const std::size_t tile = static_cast<std::size_t>(tiles.frame) * animation.tile_count + (index - animation.first_tile);
                        if (tile < animation.frames.tiles.size())
                        {
                            RedrawRoomTile(block, animation.frames.tiles[tile], RoomTilePlacement{(t % 2) * (ROOM_BLOCK_PIXELS / 2), (t / 2) * (ROOM_BLOCK_PIXELS / 2), word});
                        }
                    }
                }
            }
            const SDL_Rect square{GetBlockPixelX(map, x, y, layer), GetBlockPixelY(map, x, y), ROOM_BLOCK_PIXELS, ROOM_BLOCK_PIXELS};
            RoomLayerImage& image = layer_images[part];
            if (!image.pixels.empty())
            {
                for (int row = 0; row < square.h; ++row)
                {
                    const int iy = square.y + row;
                    for (int col = 0; col < square.w && iy >= 0 && iy < image.height; ++col)
                    {
                        const int ix = square.x + col;
                        if (ix >= 0 && ix < image.width)
                        {
                            image.pixels[static_cast<std::size_t>(iy) * image.width + ix] =
                                block.pixels[static_cast<std::size_t>(row) * block.width + col];
                        }
                    }
                }
            }
            SDL_Rect area;
            const SDL_Rect whole{0, 0, width, height};
            if (SDL_GetRectIntersection(&square, &whole, &area))
            {
                const uint8_t* first = block.pixels.data() + static_cast<std::size_t>(area.y - square.y) * block.width + (area.x - square.x);
                if (!UploadLayerPixels(static_cast<LayerPart>(part), area, first, block.width))
                {
                    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Unable to draw the room's changed blocks: %s", SDL_GetError());
                }
                // 32-bit textures colour the palette animations' colours again where they may be
                if (!use_indexed && animated_colours.any())
                {
                    SDL_Rect& colour_area = animated_colour_areas[part];
                    if (colour_area.w == 0)
                    {
                        colour_area = area;
                    }
                    else
                    {
                        SDL_GetRectUnion(&colour_area, &area, &colour_area);
                    }
                }
            }
        }
    }
    if (!changed)
    {
        return;
    }
    shown_map.foreground = map.foreground;
    shown_map.background = map.background;
    // Where the tile animations' tiles are now, each at the frame it shows
    std::vector<AnimatedTiles> now;
    bool any_animated = false;
    for (std::size_t i = 0; i < room.animations.size(); ++i)
    {
        AnimatedTiles& tiles = now.emplace_back();
        tiles.animation = room.animations[i];
        tiles.frame = i < animated.size() ? animated[i].frame : 0;
        for (std::size_t part = 0; part < LAYER_PART_COUNT; ++part)
        {
            tiles.placements[part] = FindRoomLayerTiles(room, parts[part].first, parts[part].second,
                                                        tiles.animation.first_tile, tiles.animation.tile_count);
            any_animated = any_animated || !tiles.placements[part].empty();
        }
    }
    if (any_animated && layer_images[0].pixels.empty())
    {
        // The room's first animated tiles (8-bit textures keep no images without them): the images
        // to draw them on, as the textures now show them (every frame 0: none was animated)
        for (std::size_t part = 0; part < LAYER_PART_COUNT; ++part)
        {
            layer_images[part] = ComposeRoomLayer(room, parts[part].first, parts[part].second);
        }
    }
    animated = any_animated ? std::move(now) : std::vector<AnimatedTiles>{};
}

void RoomView::SetViewMasking(bool on)
{
    if (on != mask_view)
    {
        mask_view = on;
        mask_setting_changed = true;
    }
}

void RoomView::SetTileFrames(const std::vector<int>& frames)
{
    // The part of each layer part's image drawn again
    std::array<SDL_Rect, LAYER_PART_COUNT> changed{};
    for (std::size_t i = 0; i < animated.size(); ++i)
    {
        AnimatedTiles& tiles = animated[i];
        const RoomTileAnimation& animation = tiles.animation;
        const int frame = i < frames.size() && frames[i] >= 0 && frames[i] < animation.frame_count ? frames[i] : 0;
        if (frame == tiles.frame)
        {
            continue;
        }
        tiles.frame = frame;
        for (std::size_t part = 0; part < LAYER_PART_COUNT; ++part)
        {
            RoomLayerImage& image = layer_images[part];
            for (const RoomTilePlacement& placement : tiles.placements[part])
            {
                const std::size_t tile = static_cast<std::size_t>(frame) * animation.tile_count +
                    ((placement.word & RoomBlock::INDEX_MASK) - animation.first_tile);
                RedrawRoomTile(image, animation.frames.tiles[tile], placement);
                const SDL_Rect drawn{placement.x, placement.y, 8, 8};
                if (changed[part].w == 0)
                {
                    changed[part] = drawn;
                }
                else
                {
                    SDL_GetRectUnion(&changed[part], &drawn, &changed[part]);
                }
            }
        }
    }
    for (std::size_t part = 0; part < LAYER_PART_COUNT; ++part)
    {
        if (changed[part].w > 0)
        {
            UpdateLayerPart(static_cast<LayerPart>(part), changed[part]);
        }
    }
}

void RoomView::SetRoomPalette(const PaletteLine& line)
{
    const PaletteLine before = room_palette.colours;
    if (line == before)
    {
        return;
    }
    std::bitset<256> changed;
    for (std::size_t i = 0; i < line.words.size(); ++i)
    {
        changed.set(i, line.words[i] != before.words[i]);
    }
    for (std::size_t i = OwnColours::FIRST; i <= OwnColours::LAST; ++i)
    {
        changed.set(i, line.own.set[i] != before.own.set[i] || line.own.rgba[i] != before.own.rgba[i]);
    }
    if (line.tone != before.tone)
    {
        changed |= line.own.set | room_palette.layer_own.set; // The tone moves every one of them
    }
    // The sprites in it too: 8-bit ones now, 32-bit ones as they're next drawn
    SetPaletteColours(room_palette, line, 0);
    if (use_indexed)
    {
        return;
    }
    if ((changed & ~animated_colours).any())
    {
        RecolourTextures(); // Not just the animations' colours: all of it
        return;
    }
    for (std::size_t part = 0; part < LAYER_PART_COUNT; ++part)
    {
        if (animated_colour_areas[part].w > 0)
        {
            UpdateLayerPart(static_cast<LayerPart>(part), animated_colour_areas[part]);
        }
    }
}

void RoomView::UpdateLayerPart(LayerPart part, const SDL_Rect& rect)
{
    const RoomLayerImage& image = layer_images[part];
    SDL_Rect area;
    const SDL_Rect whole{0, 0, image.width, image.height};
    if (!layer_parts[part] || !SDL_GetRectIntersection(&rect, &whole, &area))
    {
        return;
    }
    const uint8_t* first = image.pixels.data() + static_cast<std::size_t>(area.y) * image.width + area.x;
    if (!UploadLayerPixels(part, area, first, image.width))
    {
        // The tiles show the wrong frame, but the game goes on
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Unable to animate the room's tiles: %s", SDL_GetError());
    }
}

bool RoomView::UploadLayerPixels(LayerPart part, const SDL_Rect& area, const uint8_t* pixels, int pitch)
{
    if (use_indexed)
    {
        return SDL_UpdateTexture(layer_parts[part], &area, pixels, pitch);
    }
    const Colours colours = LayerColours();
    std::vector<SDL_Color> rgba(static_cast<std::size_t>(area.w) * area.h);
    for (int y = 0; y < area.h; ++y)
    {
        for (int x = 0; x < area.w; ++x)
        {
            rgba[static_cast<std::size_t>(y) * area.w + x] = colours[pixels[static_cast<std::size_t>(y) * pitch + x]];
        }
    }
    return SDL_UpdateTexture(layer_parts[part], &area, rgba.data(), area.w * static_cast<int>(sizeof(SDL_Color)));
}

void RoomView::Clear()
{
    DestroyTextures();
    layer_images = {};
    animated.clear();
    animated_colours.reset();
    animated_colour_areas = {};
    shown_map = RoomMap{};
    masked_blocks = 0;
    HideSprites();
    width = 0;
    height = 0;
    centre_x = 0;
    centre_y = 0;
}

void RoomView::SetSpriteSheet(int key, std::shared_ptr<const SpriteSheet> sheet)
{
    const auto found = sprite_sheets.find(key);
    if (found != sprite_sheets.end())
    {
        if (found->second.sheet == sheet)
        {
            return;
        }
        for (auto& [palette, textures] : found->second.frames)
        {
            DestroyFrameTextures(textures);
        }
        sprite_sheets.erase(found);
        DestroyMaskedTextures(); // Some may have been made from it
    }
    if (sheet)
    {
        sprite_sheets[key].sheet = std::move(sheet);
    }
}

void RoomView::KeepSpriteSheets(const std::set<int>& keys)
{
    for (auto it = sprite_sheets.begin(); it != sprite_sheets.end();)
    {
        if (keys.count(it->first))
        {
            ++it;
            continue;
        }
        for (auto& [palette, textures] : it->second.frames)
        {
            DestroyFrameTextures(textures);
        }
        it = sprite_sheets.erase(it);
        DestroyMaskedTextures();
    }
}

void RoomView::SetSpritePalette(int key, const PaletteLine& line, uint16_t undarkened)
{
    auto found = sprite_palettes.find(key);
    if (found == sprite_palettes.end())
    {
        SDL_Palette* palette = SDL_CreatePalette(static_cast<int>(Colours().size()));
        if (!palette)
        {
            throw std::runtime_error("Unable to create a sprite palette: " + std::string(SDL_GetError()));
        }
        found = sprite_palettes.emplace(key, PaletteColours{}).first;
        found->second.palette = palette;
    }
    else if (found->second.colours == line && found->second.undarkened == undarkened)
    {
        return;
    }
    SetPaletteColours(found->second, line, undarkened);
}

void RoomView::KeepSpritePalettes(const std::set<int>& keys)
{
    for (auto it = sprite_palettes.begin(); it != sprite_palettes.end();)
    {
        if (keys.count(it->first))
        {
            ++it;
            continue;
        }
        // Its textures first: they hold on to it
        const SpritePaletteRef ref = SpritePaletteRef::Own(it->first);
        for (auto& [sheet_key, sheet] : sprite_sheets)
        {
            const auto textures = sheet.frames.find(ref);
            if (textures != sheet.frames.end())
            {
                DestroyFrameTextures(textures->second);
                sheet.frames.erase(textures);
            }
        }
        DestroyMaskedTextures();
        SDL_DestroyPalette(it->second.palette);
        it = sprite_palettes.erase(it);
    }
}

void RoomView::SetPlayerPalette(const PaletteLine& line)
{
    if (player_palette.version != 0 && player_palette.colours == line)
    {
        return;
    }
    SetPaletteColours(player_palette, line, 0);
}

RoomView::PaletteColours* RoomView::FindPalette(const SpritePaletteRef& ref)
{
    switch (ref.source)
    {
    case SpritePaletteRef::Source::ROOM:
        return &room_palette;
    case SpritePaletteRef::Source::PLAYER:
        return &player_palette;
    case SpritePaletteRef::Source::OWN:
    {
        const auto found = sprite_palettes.find(ref.key);
        return found == sprite_palettes.end() ? nullptr : &found->second;
    }
    }
    return nullptr;
}

void RoomView::UseIndexedTextures(bool use)
{
    if (use != use_indexed)
    {
        use_indexed = use;
        DestroySpriteTextures(); // Made again as they're drawn
    }
}

void RoomView::LogOnce(const std::string& message)
{
    if (logged.insert(message).second)
    {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "%s", message.c_str());
    }
}

void RoomView::SetColourState(const VisualEffect& state, int level, bool whole)
{
    level = std::clamp(level, -WHITE, BLACK);
    const bool changed = level != darkness || whole != whole_fade || state.PaletteKey() != effect.PaletteKey();
    effect = state;
    darkness = level;
    whole_fade = whole;
    if (changed)
    {
        RefreshColours();
    }
}

void RoomView::SetKazaltWarpPalette(std::vector<std::array<uint16_t, 2>> pairs)
{
    kazalt_pairs = std::move(pairs);
    if (effect.KazaltIndex())
    {
        RefreshColours();
    }
}

void RoomView::RefreshColours()
{
    // The 8-bit textures take their colours from the palettes as they're drawn; 32-bit sprites are
    // coloured again as they're next drawn
    SetPaletteColours(room_palette, room_palette.colours, room_palette.undarkened);
    SetPaletteColours(player_palette, player_palette.colours, player_palette.undarkened);
    for (auto& [key, colours] : sprite_palettes)
    {
        SetPaletteColours(colours, colours.colours, colours.undarkened);
    }
    if (!use_indexed)
    {
        RecolourTextures();
    }
}

void RoomView::RecolourTextures()
{
    try
    {
        const Colours colours = LayerColours();
        for (std::size_t i = 0; i < layer_parts.size(); ++i)
        {
            if (layer_parts[i] && layer_images[i].width > 0)
            {
                SDL_Texture* texture = CreateRgbaTexture(layer_images[i], colours);
                SDL_DestroyTexture(layer_parts[i]);
                layer_parts[i] = texture;
            }
        }
    }
    catch (const std::exception& e)
    {
        // The fade shows wrongly, but the game goes on
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Unable to recolour the room: %s", e.what());
    }
}

void RoomView::ShowSprites(std::vector<SpriteDraw> front_first)
{
    sprites = std::move(front_first);
}

void RoomView::HideSprites()
{
    sprites.clear();
}

void RoomView::CentreOn(int x, int y)
{
    centre_x = x;
    centre_y = y;
}

void RoomView::SetLayerVisible(RoomLayer layer, bool visible)
{
    layer_visible[static_cast<std::size_t>(layer)] = visible;
}

bool RoomView::IsLayerVisible(RoomLayer layer) const
{
    return layer_visible[static_cast<std::size_t>(layer)];
}

float RoomView::GetViewWidth() const
{
    // Whole game pixels, to cover a view that isn't a whole number of them across
    return std::ceil(graphics->GetWidth() / scale);
}

float RoomView::GetViewHeight() const
{
    return std::ceil(graphics->GetHeight() / scale);
}

float RoomView::GetCameraX() const
{
    // A whole game pixel, so every pixel is drawn the same size; and worked out as it's drawn, so
    // the camera stays on its point when the view changes size
    // (Rounding halves up, not away from zero, so a half lands the same way either side of 0)
    return std::floor(centre_x - graphics->GetWidth() / scale / 2.0f + 0.5f);
}

float RoomView::GetCameraY() const
{
    return std::floor(centre_y - graphics->GetHeight() / scale / 2.0f + 0.5f);
}

int RoomView::GetCentreRow() const
{
    return centre_y - static_cast<int>(GetCameraY());
}

RoomView::RowWarp RoomView::GetWaveWarp() const
{
    RowWarp warp;
    for (int y = 0; y < GetViewHeight(); ++y)
    {
        warp.offsets.push_back(static_cast<float>(effect.LineOffset(y, sine_table)));
    }
    return warp;
}

std::vector<RoomView::WarpedRow> RoomView::WarpRows(const RowWarp& warp, const SDL_FRect& view, int width, int height, float scale)
{
    std::vector<WarpedRow> rows;
    if (warp.offsets.empty())
    {
        return rows;
    }
    const auto offset_of = [&warp](int row) {
        return warp.offsets[static_cast<std::size_t>(std::clamp(row, 0, static_cast<int>(warp.offsets.size()) - 1))];
    };
    // A strip for each of the output's rows, or for each game row
    const int count = static_cast<int>(warp.smooth ? std::ceil(view.h * scale) : view.h);
    rows.reserve(static_cast<std::size_t>(count));
    for (int k = 0; k < count; ++k)
    {
        // The game row it shows (the one under its middle), and how far it moves
        int row = k;
        float offset = 0.0f;
        if (warp.smooth)
        {
            const float middle = (static_cast<float>(k) + 0.5f) / scale;
            row = static_cast<int>(middle);
            const float between = middle - 0.5f; // Between the middles of two game rows
            const int above = static_cast<int>(std::floor(between));
            offset = std::lerp(offset_of(above), offset_of(above + 1), between - static_cast<float>(above));
        }
        else
        {
            offset = offset_of(row);
        }
        const float y = view.y + static_cast<float>(row);
        // Whole texels: the first and last may be partly off the view's sides
        const float x = view.x - offset;
        const float left = std::max(0.0f, std::floor(x));
        const float right = std::min(static_cast<float>(width), std::ceil(x + view.w));
        if (y < 0.0f || y >= static_cast<float>(height) || right <= left)
        {
            continue;
        }
        const float strip = warp.smooth ? 1.0f : scale;
        rows.push_back({{left, y, right - left, 1.0f}, {(left - x) * scale, static_cast<float>(k) * strip, (right - left) * scale, strip}});
    }
    return rows;
}

void RoomView::DrawWarpedRows(SDL_Renderer* renderer, SDL_Texture* texture, const std::vector<WarpedRow>& rows) const
{
    if (software_renderer)
    {
        for (const WarpedRow& row : rows)
        {
            SDL_RenderTexture(renderer, texture, &row.src, &row.dst);
        }
        return;
    }
    // Two triangles a strip, all in one draw
    std::vector<SDL_Vertex> vertices;
    std::vector<int> indices;
    vertices.reserve(rows.size() * 4);
    indices.reserve(rows.size() * 6);
    constexpr SDL_FColor UNCHANGED{1.0f, 1.0f, 1.0f, 1.0f};
    for (const WarpedRow& row : rows)
    {
        const int first = static_cast<int>(vertices.size());
        constexpr std::array<std::pair<float, float>, 4> CORNERS{{{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}}};
        for (const auto& [right, below] : CORNERS)
        {
            vertices.push_back({{row.dst.x + right * row.dst.w, row.dst.y + below * row.dst.h}, UNCHANGED,
                                {(row.src.x + right * row.src.w) / static_cast<float>(width),
                                 (row.src.y + below * row.src.h) / static_cast<float>(height)}});
        }
        for (const int corner : {0, 1, 2, 0, 2, 3})
        {
            indices.push_back(first + corner);
        }
    }
    if (!indices.empty())
    {
        SDL_RenderGeometry(renderer, texture, vertices.data(), static_cast<int>(vertices.size()), indices.data(), static_cast<int>(indices.size()));
    }
}

void RoomView::DrawLayerPart(SDL_Renderer* renderer, LayerPart part) const
{
    const bool background = part == BACKGROUND_LOW || part == BACKGROUND_HIGH;
    SDL_Texture* texture = layer_parts[part];
    if (!texture || !layer_visible[static_cast<std::size_t>(background ? RoomLayer::BACKGROUND : RoomLayer::FOREGROUND)])
    {
        return;
    }
    // Clip to the texture: SDL would stretch a source rectangle that runs off its edge
    // (CB11) The quake's shake scrolls both planes, not the sprites (VSRAM)
    SDL_FRect s{GetCameraX(), GetCameraY() + static_cast<float>(plane_shake), GetViewWidth(), GetViewHeight()};
    SDL_FRect d{0.0f, 0.0f, s.w * scale, s.h * scale};
    if (effect.Waves() || row_warp)
    {
        // In the output's own pixels: a strip a row of them (the renderer's units are Graphics')
        float units_x = 1.0f, units_y = 1.0f;
        SDL_GetRenderScale(renderer, &units_x, &units_y);
        SDL_SetRenderScale(renderer, 1.0f, 1.0f);
        DrawWarpedRows(renderer, texture, WarpRows(effect.Waves() ? GetWaveWarp() : *row_warp, s, width, height, scale * units_y));
        SDL_SetRenderScale(renderer, units_x, units_y);
        return;
    }
    if (s.x < 0)
    {
        d.x -= s.x * scale;
        d.w += s.x * scale;
        s.w += s.x;
        s.x = 0;
    }
    if (s.y < 0)
    {
        d.y -= s.y * scale;
        d.h += s.y * scale;
        s.h += s.y;
        s.y = 0;
    }
    if (s.x + s.w > width)
    {
        const float over = s.x + s.w - width;
        s.w -= over;
        d.w -= over * scale;
    }
    if (s.y + s.h > height)
    {
        const float over = s.y + s.h - height;
        s.h -= over;
        d.h -= over * scale;
    }
    if (s.w > 0 && s.h > 0)
    {
        SDL_RenderTexture(renderer, texture, &s, &d);
    }
}

bool RoomView::HasSpriteGraphics(const SpriteDraw& sprite) const
{
    const auto sheet = sprite_sheets.find(sprite.sheet);
    if (sheet == sprite_sheets.end() || !sheet->second.sheet || sprite.frame >= sheet->second.sheet->frames.size())
    {
        return false;
    }
    return sprite.palette.source != SpritePaletteRef::Source::OWN || sprite_palettes.contains(sprite.palette.key);
}

SDL_Texture* RoomView::GetSpriteTexture(const SpriteDraw& sprite)
{
    const auto sheet = sprite_sheets.find(sprite.sheet);
    if (sheet == sprite_sheets.end())
    {
        LogOnce("Unable to show a sprite: there's no sprite sheet " + std::to_string(sprite.sheet));
        return nullptr;
    }
    const SpriteSheet& frames = *sheet->second.sheet;
    if (sprite.frame >= frames.frames.size())
    {
        LogOnce("Unable to show a sprite: sprite sheet " + std::to_string(sprite.sheet) + " has no frame " +
            std::to_string(sprite.frame) + " (it has " + std::to_string(frames.frames.size()) + ")");
        return nullptr;
    }
    PaletteColours* colours = FindPalette(sprite.palette);
    if (!colours)
    {
        LogOnce("Unable to show a sprite: there's no sprite palette " + std::to_string(sprite.palette.key));
        return nullptr;
    }
    std::vector<FrameTexture>& textures = sheet->second.frames[sprite.palette];
    textures.resize(frames.frames.size());
    FrameTexture& made = textures[sprite.frame];
    if (made.failed)
    {
        return nullptr;
    }
    if (made.texture && (made.indexed || made.version == colours->version))
    {
        return made.texture;
    }
    if (frames.frames[sprite.frame].empty())
    {
        return nullptr; // A sheet whose pictures can't be shown (SpriteSheet::picture_error: whoever read it says why)
    }
    try
    {
        RoomLayerImage image;
        image.width = frames.frame_width;
        image.height = frames.frame_height;
        image.pixels = frames.frames[sprite.frame];
        if (image.pixels.size() != static_cast<std::size_t>(std::max(image.width, 0)) * std::max(image.height, 0))
        {
            throw std::runtime_error("the frame isn't " + std::to_string(image.width) + "x" + std::to_string(image.height) + " pixels");
        }
        assert(std::all_of(image.pixels.begin(), image.pixels.end(), [&frames](uint8_t value) { return value < 16 || frames.own.Has(value); }));
        MakeSpriteTexture(made, image, frames, sprite.frame, *colours);
    }
    catch (const std::exception& e)
    {
        made.failed = true;
        LogOnce("Unable to show frame " + std::to_string(sprite.frame) + " of sprite sheet " + std::to_string(sprite.sheet) + ": " + e.what());
        return nullptr;
    }
    return made.texture;
}

void RoomView::MakeSpriteTexture(FrameTexture& made, const RoomLayerImage& image, const SpriteSheet& sheet, std::size_t frame,
                                 const PaletteColours& colours)
{
    CheckImageSize(image);
    // Made again if it's 32-bit and its palette has changed since. (One that can't be 8-bit is made
    // 32-bit, leaving the rest as they are: they may be.)
    const bool may_index = use_indexed && !sheet.NeedsRgba();
    SDL_Texture* texture = may_index ? CreateIndexedTexture(image, colours.palette) : nullptr;
    const bool indexed = texture != nullptr;
    if (sheet.colours == ImageColours::RGB)
    {
        const std::vector<uint32_t>& rgba = sheet.rgba.at(frame);
        if (rgba.size() != image.pixels.size())
        {
            throw std::runtime_error("the frame's colours aren't one for each of its pixels");
        }
        // The same for every pixel of a channel's value, but in the flashes that mix the channels
        const bool mixes = effect.MixesChannels(colours.line);
        const ToneLut lut = mixes ? ToneLut{} : MakeToneLut(colours.colours.tone, darkness, true, effect, colours.line);
        std::vector<SDL_Color> shown(rgba.size());
        for (std::size_t i = 0; i < rgba.size(); ++i)
        {
            shown[i] = image.pixels[i] == 0 ? SDL_Color{} : Palette::RgbaToSdl(mixes ? ShowInLine(rgba[i], colours) : lut(rgba[i]));
        }
        texture = CreateRgbaTexture(shown, image.width, image.height);
    }
    else if (!texture)
    {
        if (may_index)
        {
            LogOnce("No 8-bit texture for a sprite (" + std::string(SDL_GetError()) + "): using a 32-bit one");
        }
        texture = CreateRgbaTexture(image, ToColours(colours, sheet.own));
    }
    SDL_DestroyTexture(made.texture);
    made.texture = texture;
    made.indexed = indexed;
    made.version = colours.version;
}

SDL_Rect RoomView::GetSpriteRect(const SpriteDraw& sprite, const SpriteSheet& sheet)
{
    // Mirrored, the frame turns about the anchor's column, so its origin moves to the other side
    const int x = sprite.hflip ? sprite.anchor.x + sheet.origin_x - sheet.frame_width : sprite.anchor.x - sheet.origin_x;
    return SDL_Rect{x, sprite.anchor.y - sheet.origin_y, sheet.frame_width, sheet.frame_height};
}

SDL_Texture* RoomView::GetHighSpriteTexture(std::size_t index)
{
    const SpriteDraw& sprite = sprites[index];
    SDL_Texture* whole = GetSpriteTexture(sprite);
    if (!whole)
    {
        return nullptr;
    }
    // The low-priority sprites in front of it that reach over it, and so its key
    const SpriteSheet& sheet = *sprite_sheets.at(sprite.sheet).sheet;
    const SDL_Rect rect = GetSpriteRect(sprite, sheet);
    std::vector<int> key{sprite.sheet, static_cast<int>(sprite.frame), sprite.hflip ? 1 : 0};
    struct Covering
    {
        const SpriteDraw* front;
        SDL_Rect rect;
        std::bitset<256> unseen; // Its pixels that cover nothing: 0, and own colours of alpha 0 (the line's over the sheet's)
    };
    std::vector<Covering> covering;
    for (std::size_t i = 0; i < index; ++i)
    {
        const SpriteDraw& front = sprites[i];
        if (front.high_priority || !GetSpriteTexture(front))
        {
            continue; // A high-priority one is drawn over it anyway; one that can't be drawn covers nothing
        }
        const SpriteSheet& front_sheet = *sprite_sheets.at(front.sheet).sheet;
        const SDL_Rect front_rect = GetSpriteRect(front, front_sheet);
        if (!SDL_HasRectIntersection(&rect, &front_rect))
        {
            continue;
        }
        key.insert(key.end(), {front.sheet, static_cast<int>(front.frame), front.hflip ? 1 : 0, front_rect.x - rect.x, front_rect.y - rect.y});
        std::bitset<256> unseen{1};
        const OwnColours& line = FindPalette(front.palette)->colours.own; // GetSpriteTexture found it
        for (int value = OwnColours::FIRST; value <= OwnColours::LAST; ++value)
        {
            if (front_sheet.own.Has(value) && AlphaOf((line.Has(value) ? line : front_sheet.own).rgba[static_cast<std::size_t>(value)]) == 0)
            {
                unseen.set(static_cast<std::size_t>(value));
                key.push_back(-value); // (A sheet's key is never negative)
            }
        }
        covering.push_back(Covering{&front, front_rect, unseen});
    }
    if (covering.empty())
    {
        return whole;
    }
    auto found = std::find_if(masked_textures.begin(), masked_textures.end(),
        [&](const MaskedTexture& masked) { return masked.palette == sprite.palette && masked.key == key; });
    if (found == masked_textures.end())
    {
        found = masked_textures.insert(masked_textures.end(), MaskedTexture{sprite.palette, std::move(key), {}, false});
    }
    found->used = true;
    FrameTexture& made = found->made;
    const PaletteColours& colours = *FindPalette(sprite.palette); // GetSpriteTexture found it
    if (made.failed)
    {
        return whole;
    }
    if (made.texture && (made.indexed || made.version == colours.version))
    {
        return made.texture;
    }
    // Its frame's pixels (GetSpriteTexture checked their size), clear wherever one of those covers it
    RoomLayerImage image;
    image.width = rect.w;
    image.height = rect.h;
    image.pixels = sheet.frames[sprite.frame];
    for (int v = 0; v < rect.h; ++v)
    {
        for (int u = 0; u < rect.w; ++u)
        {
            uint8_t& pixel = image.pixels[static_cast<std::size_t>(v) * rect.w + u];
            // Where it is in the room's pixels: the frame's column u is drawn mirrored if it is
            const int x = rect.x + (sprite.hflip ? rect.w - 1 - u : u);
            const int y = rect.y + v;
            for (const auto& [front, front_rect, unseen] : covering)
            {
                const int fx = x - front_rect.x;
                const int fy = y - front_rect.y;
                if (pixel == 0 || fx < 0 || fy < 0 || fx >= front_rect.w || fy >= front_rect.h)
                {
                    continue;
                }
                const auto& front_pixels = sprite_sheets.at(front->sheet).sheet->frames[front->frame];
                const int fu = front->hflip ? front_rect.w - 1 - fx : fx;
                // (Whatever colour it has: one with a little alpha covers too)
                if (!unseen[front_pixels[static_cast<std::size_t>(fy) * front_rect.w + fu]])
                {
                    pixel = 0;
                }
            }
        }
    }
    try
    {
        MakeSpriteTexture(made, image, sheet, sprite.frame, colours);
    }
    catch (const std::exception& e)
    {
        made.failed = true;
        LogOnce(std::string("Unable to show a sprite behind another: ") + e.what());
        return whole;
    }
    return made.texture;
}

void RoomView::DestroyMaskedTextures()
{
    for (const MaskedTexture& masked : masked_textures)
    {
        SDL_DestroyTexture(masked.made.texture);
    }
    masked_textures.clear();
}

void RoomView::DrawSprites(SDL_Renderer* renderer, bool high_priority)
{
    if (high_priority)
    {
        for (MaskedTexture& masked : masked_textures)
        {
            masked.used = false;
        }
    }
    // Back to front, so the first is drawn over the rest
    for (std::size_t index = sprites.size(); index-- > 0;)
    {
        const SpriteDraw& sprite = sprites[index];
        if (sprite.high_priority != high_priority)
        {
            continue;
        }
        SDL_Texture* texture = high_priority ? GetHighSpriteTexture(index) : GetSpriteTexture(sprite);
        if (!texture)
        {
            continue;
        }
        const SDL_Rect rect = GetSpriteRect(sprite, *sprite_sheets.at(sprite.sheet).sheet);
        // The same whole-pixel camera as the layers, so the sprite stays put on the floor as it
        // scrolls. The renderer clips whatever is off screen.
        SDL_FRect dst{(rect.x - GetCameraX()) * scale, (rect.y - GetCameraY()) * scale, rect.w * scale, rect.h * scale};
        SDL_RenderTextureRotated(renderer, texture, nullptr, &dst, 0.0, nullptr, sprite.hflip ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE);
    }
    if (high_priority)
    {
        // Those no longer drawn go
        for (auto masked = masked_textures.begin(); masked != masked_textures.end();)
        {
            if (masked->used)
            {
                ++masked;
                continue;
            }
            SDL_DestroyTexture(masked->made.texture);
            masked = masked_textures.erase(masked);
        }
    }
}

void RoomView::Draw(SDL_Renderer* renderer)
{
    // The backdrop, wherever neither layer nor sprite draws (the room's transparent pixels, the
    // void round it, the wide view's margins): CRAM line 0's colour 0 (VDP register 7 $00,
    // startup.asm) as the room's line shows it now, whatever wrote it (the poison's flash, Gola's
    // and Friday's CRAM writes), under the fade and the effect (a white fade or flash whitens it too)
    {
        SDL_Color saved{};
        SDL_GetRenderDrawColor(renderer, &saved.r, &saved.g, &saved.b, &saved.a);
        const SDL_Color c = LayerColours()[0];
        SDL_SetRenderDrawColor(renderer, c.r, c.g, c.b, 255);
        SDL_RenderFillRect(renderer, nullptr);
        SDL_SetRenderDrawColor(renderer, saved.r, saved.g, saved.b, saved.a);
    }
    // The Mega Drive's order, back to front
    DrawLayerPart(renderer, BACKGROUND_LOW);
    DrawLayerPart(renderer, FOREGROUND_LOW);
    DrawSprites(renderer, false);
    DrawLayerPart(renderer, BACKGROUND_HIGH);
    DrawLayerPart(renderer, FOREGROUND_HIGH);
    DrawSprites(renderer, true);
    DrawEffect(renderer);
}

void RoomView::DrawEffect(SDL_Renderer* renderer) const
{
    const int tick = effect.Sweep();
    if (tick < 0 && !effect.Count())
    {
        return;
    }
    SDL_Color saved{};
    SDL_BlendMode blend;
    SDL_GetRenderDrawColor(renderer, &saved.r, &saved.g, &saved.b, &saved.a);
    SDL_GetRenderDrawBlendMode(renderer, &blend);
    if (tick >= 0)
    {
        // Subtract a fixed amount per channel where supported. Software SDL can blend to black.
        const auto subtract = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE,
            SDL_BLENDOPERATION_REV_SUBTRACT, SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD);
        const bool exact = SDL_SetRenderDrawBlendMode(renderer, subtract);
        if (!exact)
        {
            SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        }
        int top = 0;
        for (int k = 0; k < 7; ++k)
        {
            const int row = VisualEffect::BandEnd(tick, k);
            if (row < 23)
            {
                continue;
            }
            const int bottom = static_cast<int>(row * GetViewHeight() / 223);
            const Uint8 amount = (7 - k) * 255 / 7;
            const Uint8 c = exact ? (7 - k) * 30 : 0;
            SDL_SetRenderDrawColor(renderer, c, c, c, amount);
            SDL_FRect band{0, top * scale, GetViewWidth() * scale, (bottom - top) * scale};
            SDL_RenderFillRect(renderer, &band);
            top = bottom;
        }
    }
    else
    {
        // The star sprite (_nwStarTile: a small diamond, colour 13 round colour 14), in the room's
        // palette line as the effect shows it, centred where the game centres the fountain
        const Colours room_colours = LayerColours();
        const SDL_Color outer = room_colours[KAZALT_FIRST_COLOUR];
        const SDL_Color inner = room_colours[KAZALT_FIRST_COLOUR + 1];
        const float centre_left = centre_x - GetCameraX();
        const float centre_top = centre_y + STAR_CENTRE_BELOW_ANCHOR - GetCameraY();
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
        for (int i = 0; i < effect.Count(); ++i)
        {
            const auto star = effect.Place(effect.Stars()[i], sine_table);
            const float x = centre_left + star.x;
            const float y = centre_top + star.y;
            // Rows 0-2 of colour 13, 3 wide from x + 1, and row 1 5 wide from x; then colour 14 in
            // row 1's middle 3
            SDL_SetRenderDrawColor(renderer, outer.r, outer.g, outer.b, 255);
            const SDL_FRect column{(x + 1) * scale, y * scale, 3 * scale, 3 * scale};
            SDL_RenderFillRect(renderer, &column);
            const SDL_FRect middle{x * scale, (y + 1) * scale, 5 * scale, scale};
            SDL_RenderFillRect(renderer, &middle);
            SDL_SetRenderDrawColor(renderer, inner.r, inner.g, inner.b, 255);
            const SDL_FRect centre{(x + 1) * scale, (y + 1) * scale, 3 * scale, scale};
            SDL_RenderFillRect(renderer, &centre);
        }
    }
    SDL_SetRenderDrawBlendMode(renderer, blend);
    SDL_SetRenderDrawColor(renderer, saved.r, saved.g, saved.b, saved.a);
}
