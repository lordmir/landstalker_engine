#include "RoomView.h"
#include "Graphics.h"
#include "Palette.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

RoomView::RoomView(std::shared_ptr<Graphics> graphics, float scale)
    : graphics(std::move(graphics))
    , scale(scale)
{
    // 256 entries, though a room uses 16: SDL keeps a palette's colours in a 256-entry texture on
    // some renderers, and setting only part of it makes WebGL warn about a partial upload
    room_palette.palette = SDL_CreatePalette(static_cast<int>(Colours().size()));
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
    // 3.3's SW_RenderCopyEx copies the pixels to a surface of its own, but not the palette)
    const char* renderer_name = SDL_GetRendererName(this->graphics->GetRenderer());
    if (renderer_name && std::string(renderer_name) == SDL_SOFTWARE_RENDERER)
    {
        use_indexed = false;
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
    for (auto& [key, sheet] : sprite_sheets)
    {
        for (auto& [palette, textures] : sheet.frames)
        {
            DestroyFrameTextures(textures);
        }
        sheet.frames.clear();
    }
}

RoomView::Colours RoomView::ToColours(const std::array<uint16_t, 16>& genesis, int level, uint16_t undarkened)
{
    // Colour 0 is transparent, as are the entries after the 16: what's behind shows through
    Colours colours{};
    for (std::size_t i = 0; i < genesis.size(); ++i)
    {
        // Each component is 3 bits (in bits 1-3 of its nibble): down by level, stopping at 0
        // (DarkenColour, palette.asm). Black is black, though, whatever isn't darkened before.
        uint16_t colour = genesis[i];
        if (level > 0 && (level >= BLACK || (undarkened >> i & 1) == 0))
        {
            colour = 0;
            for (int shift = 0; shift < 12; shift += 4)
            {
                const int component = (genesis[i] >> (shift + 1)) & 7;
                colour |= static_cast<uint16_t>(std::max(component - level, 0) << (shift + 1));
            }
        }
        colours[i] = Palette::GenesisToSdlColour(effect.Colour(colour));
    }
    colours[0].a = 0;
    return colours;
}

RoomView::Colours RoomView::ToColours(const PaletteColours& palette, int level)
{
    return ToColours(palette.genesis, level, palette.undarkened);
}

void RoomView::SetPaletteColours(PaletteColours& palette, const std::array<uint16_t, 16>& genesis, uint16_t undarkened)
{
    palette.genesis = genesis;
    palette.undarkened = undarkened;
    palette.version = ++colour_changes;
    const Colours colours = ToColours(palette, darkness);
    SDL_SetPaletteColors(palette.palette, colours.data(), 0, static_cast<int>(colours.size()));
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
    SDL_Renderer* renderer = graphics->GetRenderer();
    std::vector<SDL_Color> rgba(image.pixels.size());
    for (std::size_t i = 0; i < image.pixels.size(); ++i)
    {
        rgba[i] = image_colours[image.pixels[i]];
    }
    SDL_Texture* texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, image.width, image.height);
    if (!texture || !SDL_UpdateTexture(texture, nullptr, rgba.data(), image.width * static_cast<int>(sizeof(SDL_Color))))
    {
        const std::string error = SDL_GetError();
        SDL_DestroyTexture(texture);
        throw std::runtime_error("Unable to create a " + std::to_string(image.width) + "x" + std::to_string(image.height) +
            " texture: " + error);
    }
    SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST);
    return texture;
}

void RoomView::SetRoom(const RoomGraphics& room)
{
    const Colours colours = ToColours(room.palette, darkness);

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
    animated_colours = 0;
    for (const auto& animation : room.palette_animations)
    {
        for (const int slot : animation.slots)
        {
            if (slot >= 0 && slot < static_cast<int>(room.palette.size()))
            {
                animated_colours |= static_cast<uint16_t>(1u << slot);
            }
        }
    }
    animated_colour_areas = {};
    if (!use_indexed && animated_colours != 0)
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
                    if (pixel < 16 && (animated_colours >> pixel & 1))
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
    SetPaletteColours(room_palette, room.palette, 0);
    width = GetRoomPixelWidth(room.map);
    height = GetRoomPixelHeight(room.map);
    CentreOn(width / 2, height / 2);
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

void RoomView::SetRoomPalette(const std::array<uint16_t, 16>& genesis)
{
    if (genesis == room_palette.genesis)
    {
        return;
    }
    uint16_t changed = 0;
    for (std::size_t i = 0; i < genesis.size(); ++i)
    {
        if (genesis[i] != room_palette.genesis[i])
        {
            changed |= static_cast<uint16_t>(1u << i);
        }
    }
    // The sprites in it too: 8-bit ones now, 32-bit ones as they're next drawn
    SetPaletteColours(room_palette, genesis, 0);
    if (use_indexed)
    {
        return;
    }
    if ((changed & ~animated_colours) != 0)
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
    bool updated = false;
    if (use_indexed)
    {
        updated = SDL_UpdateTexture(layer_parts[part], &area, first, image.width);
    }
    else
    {
        const Colours colours = ToColours(room_palette, darkness);
        std::vector<SDL_Color> rgba(static_cast<std::size_t>(area.w) * area.h);
        for (int y = 0; y < area.h; ++y)
        {
            for (int x = 0; x < area.w; ++x)
            {
                rgba[static_cast<std::size_t>(y) * area.w + x] = colours[first[static_cast<std::size_t>(y) * image.width + x]];
            }
        }
        updated = SDL_UpdateTexture(layer_parts[part], &area, rgba.data(), area.w * static_cast<int>(sizeof(SDL_Color)));
    }
    if (!updated)
    {
        // The tiles show the wrong frame, but the game goes on
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Unable to animate the room's tiles: %s", SDL_GetError());
    }
}

void RoomView::Clear()
{
    DestroyTextures();
    layer_images = {};
    animated.clear();
    animated_colours = 0;
    animated_colour_areas = {};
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
    }
}

void RoomView::SetSpritePalette(int key, const std::array<uint16_t, 16>& genesis, uint16_t undarkened)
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
    else if (found->second.genesis == genesis && found->second.undarkened == undarkened)
    {
        return;
    }
    SetPaletteColours(found->second, genesis, undarkened);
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
        SDL_DestroyPalette(it->second.palette);
        it = sprite_palettes.erase(it);
    }
}

void RoomView::SetPlayerPalette(const std::array<uint16_t, 16>& genesis)
{
    if (player_palette.version != 0 && player_palette.genesis == genesis)
    {
        return;
    }
    SetPaletteColours(player_palette, genesis, 0);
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

void RoomView::SetBrightness(int level)
{
    level = std::clamp(level, 0, BLACK);
    if (level == darkness)
    {
        return;
    }
    darkness = level;
    RefreshColours();
}

void RoomView::SetTransition(const VisualEffect& transition)
{
    if (!effect.Active() && !transition.Active())
    {
        return;
    }
    const int before = effect.PaletteKey();
    effect = transition;
    if (before != effect.PaletteKey())
    {
        RefreshColours();
    }
}

int RoomView::TickEffect()
{
    const int before = effect.PaletteKey();
    const int sound = effect.Tick();
    preview = effect.Active();
    if (before != effect.PaletteKey())
    {
        RefreshColours();
    }
    return sound;
}

void RoomView::RefreshColours()
{
    // The 8-bit textures take their colours from the palettes as they're drawn; 32-bit sprites are
    // coloured again as they're next drawn
    SetPaletteColours(room_palette, room_palette.genesis, room_palette.undarkened);
    SetPaletteColours(player_palette, player_palette.genesis, player_palette.undarkened);
    for (auto& [key, colours] : sprite_palettes)
    {
        SetPaletteColours(colours, colours.genesis, colours.undarkened);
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
        const Colours colours = ToColours(room_palette, darkness);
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

void RoomView::DrawLayerPart(SDL_Renderer* renderer, LayerPart part) const
{
    const bool background = part == BACKGROUND_LOW || part == BACKGROUND_HIGH;
    SDL_Texture* texture = layer_parts[part];
    if (!texture || !layer_visible[static_cast<std::size_t>(background ? RoomLayer::BACKGROUND : RoomLayer::FOREGROUND)])
    {
        return;
    }
    // Clip to the texture: SDL would stretch a source rectangle that runs off its edge
    SDL_FRect s{GetCameraX(), GetCameraY(), GetViewWidth(), GetViewHeight()};
    SDL_FRect d{0.0f, 0.0f, s.w * scale, s.h * scale};
    if (effect.Waves())
    {
        for (int y = 0; y < GetViewHeight(); ++y)
        {
            const float x = s.x - effect.LineOffset(y);
            const float left = std::max(0.0f, x);
            const float right = std::min(static_cast<float>(width), x + s.w);
            if (s.y + y >= 0 && s.y + y < height && right > left)
            {
                SDL_FRect src{left, s.y + y, right - left, 1};
                SDL_FRect dst{(left - x) * scale, y * scale, src.w * scale, scale};
                SDL_RenderTexture(renderer, texture, &src, &dst);
            }
        }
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
        for (auto& pixel : image.pixels)
        {
            pixel &= 0x0F;
        }
        CheckImageSize(image);
        // Made again if it's 32-bit and its palette has changed since. (One that can't be 8-bit is
        // made 32-bit, leaving the rest as they are: they may be.)
        SDL_Texture* texture = use_indexed ? CreateIndexedTexture(image, colours->palette) : nullptr;
        const bool indexed = texture != nullptr;
        if (!texture)
        {
            if (use_indexed)
            {
                LogOnce("No 8-bit texture for a sprite (" + std::string(SDL_GetError()) + "): using a 32-bit one");
            }
            texture = CreateRgbaTexture(image, ToColours(*colours, darkness));
        }
        SDL_DestroyTexture(made.texture);
        made.texture = texture;
        made.indexed = indexed;
        made.version = colours->version;
    }
    catch (const std::exception& e)
    {
        made.failed = true;
        LogOnce("Unable to show frame " + std::to_string(sprite.frame) + " of sprite sheet " + std::to_string(sprite.sheet) + ": " + e.what());
        return nullptr;
    }
    return made.texture;
}

void RoomView::DrawSprites(SDL_Renderer* renderer, bool high_priority)
{
    // Back to front, so the first is drawn over the rest
    for (auto sprite = sprites.rbegin(); sprite != sprites.rend(); ++sprite)
    {
        if (sprite->high_priority != high_priority)
        {
            continue;
        }
        SDL_Texture* texture = GetSpriteTexture(*sprite);
        if (!texture)
        {
            continue;
        }
        const SpriteSheet& sheet = *sprite_sheets.at(sprite->sheet).sheet;
        // Mirrored, the frame turns about the anchor's column, so its origin moves to the other side
        const int x = sprite->hflip ? sprite->anchor.x + sheet.origin_x - sheet.frame_width : sprite->anchor.x - sheet.origin_x;
        const int y = sprite->anchor.y - sheet.origin_y;
        // The same whole-pixel camera as the layers, so the sprite stays put on the floor as it
        // scrolls. The renderer clips whatever is off screen.
        const SDL_FRect dst{(x - GetCameraX()) * scale, (y - GetCameraY()) * scale, sheet.frame_width * scale, sheet.frame_height * scale};
        SDL_RenderTextureRotated(renderer, texture, nullptr, &dst, 0.0, nullptr, sprite->hflip ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE);
    }
}

void RoomView::Draw(SDL_Renderer* renderer)
{
    // The backdrop is palette entry zero, including during a whiteout.
    if (effect.Colour(0))
    {
        SDL_Color saved{};
        SDL_GetRenderDrawColor(renderer, &saved.r, &saved.g, &saved.b, &saved.a);
        const auto c = Palette::GenesisToSdlColour(effect.Colour(0));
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
        constexpr uint16_t colours[][2] = {{8,0x24C},{10,0x24E},{12,0x24E},{14,0x24E},
                                            {12,0x24E},{10,0x24C},{8,0x24C},{6,0x028}};
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
        for (int i = 0; i < effect.Count(); ++i)
        {
            const auto& star = effect.Stars()[i];
            const float x = std::floor(GetViewWidth() / 2) + star.x;
            const float y = std::floor(GetViewHeight() / 2) + star.y;
            for (int part = 0; part < 2; ++part)
            {
                const auto c = Palette::GenesisToSdlColour(effect.StarColour(colours[effect.Cycle()][part]));
                SDL_SetRenderDrawColor(renderer, c.r, c.g, c.b, 255);
                SDL_FRect rect{(x + 1) * scale, (y + part) * scale, 3 * scale, (3 - 2 * part) * scale};
                SDL_RenderFillRect(renderer, &rect);
                if (!part)
                {
                    SDL_FRect middle{x * scale, (y + 1) * scale, 5 * scale, scale};
                    SDL_RenderFillRect(renderer, &middle);
                }
            }
        }
    }
    SDL_SetRenderDrawBlendMode(renderer, blend);
    SDL_SetRenderDrawColor(renderer, saved.r, saved.g, saved.b, saved.a);
}
