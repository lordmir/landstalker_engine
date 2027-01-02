#include "ScreenView.h"

#include "ImageTexture.h"
#include "PaletteOps.h"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace screens;

namespace
{
    // A picture up to this many pixels is told from another at its address by its pixels (the island map's
    // name is made anew with each map); a bigger one is the archive's, and goes only with the view
    constexpr std::size_t KEPT_PIXELS = 1 << 17;

    SDL_Color ToSdl(uint32_t rgba)
    {
        return {RedOf(rgba), GreenOf(rgba), BlueOf(rgba), AlphaOf(rgba)};
    }

    // What a slot picture's 256 values show
    ImageTexture::Colours ColoursOf(const Picture& picture, const Shown& shown)
    {
        ImageTexture::Colours colours{}; // TRANSPARENT's alpha 0 too
        for (int slot = 0; slot < PALETTE_SLOTS; ++slot)
        {
            colours[static_cast<std::size_t>(slot)] = ToSdl(GenesisToRgb(shown.GetColour(slot)));
        }
        const int level = shown.GetLevel(picture.fade_with);
        for (int value = FIRST_OWN_COLOUR; value <= LAST_OWN_COLOUR; ++value)
        {
            if (picture.own.Has(value))
            {
                colours[static_cast<std::size_t>(value)] = ToSdl(ShadeRgb(picture.own.rgba[static_cast<std::size_t>(value)], level));
            }
        }
        return colours;
    }

    bool Same(const ImageTexture::Colours& a, const ImageTexture::Colours& b)
    {
        return std::equal(a.begin(), a.end(), b.begin(), [](const SDL_Color& x, const SDL_Color& y) { return x.r == y.r && x.g == y.g && x.b == y.b && x.a == y.a; });
    }
}

struct ScreenView::State
{
    std::shared_ptr<Graphics> graphics;
    int max_texture = 0;
    bool indexed = true;

    // A picture's textures, and what they were last made from
    struct Image
    {
        std::unique_ptr<ImageTexture> texture;
        int width = 0, height = 0;
        ImageColours kind = ImageColours::SLOTS;
        std::vector<uint8_t> slots;
        std::vector<uint32_t> rgba;
        std::optional<ImageTexture::Colours> colours; // As last set: a slot picture's
        std::optional<int> level;                     // and an rgb one's

        bool IsOf(const Picture& picture) const
        {
            const auto same = [](const auto& kept, const auto& pixels) { return pixels.size() > KEPT_PIXELS || kept == pixels; };
            return width == picture.width && height == picture.height && kind == picture.colours && same(slots, picture.slots) && same(rgba, picture.rgba);
        }
    };
    std::map<const Picture*, Image> images;

    SDL_FRect frame{};
    int frame_width = 0;
    std::vector<Placed> pictures, sprites, overlays; // In the order they are drawn: none hidden

    void Show(const Shown* shown);
    void Prepare(const Picture& picture, const Shown& shown);
    void Draw(const std::vector<Placed>& list) const;
};

void ScreenView::State::Show(const Shown* shown)
{
    pictures.clear();
    sprites.clear();
    overlays.clear();
    // Black frames keep the textures: the same ones are drawn after
    if (shown)
    {
        std::map<const Picture*, Image> kept;
        for (const auto* list : {&shown->pictures, &shown->sprites, &shown->overlays})
        {
            for (const Placed& placed : *list)
            {
                if (const auto image = images.find(placed.picture); image != images.end())
                {
                    kept.insert(images.extract(image));
                }
            }
        }
        images = std::move(kept);
    }
    else
    {
        images.clear();
    }
    if (!shown || shown->black || shown->frame_width <= 0 || shown->frame_height <= 0)
    {
        return;
    }
    frame = graphics->GetScreenFrame(shown->frame_width, shown->frame_height);
    frame_width = shown->frame_width;
    const auto take = [&](const std::vector<Placed>& from, std::vector<Placed>& to) {
        for (const Placed& placed : from)
        {
            if (placed.picture && !placed.hidden && placed.picture->width > 0 && placed.picture->height > 0)
            {
                Prepare(*placed.picture, *shown);
                to.push_back(placed);
            }
        }
    };
    take(shown->pictures, pictures);
    take(shown->sprites, sprites);
    std::reverse(sprites.begin(), sprites.end());
    take(shown->overlays, overlays);
}

void ScreenView::State::Prepare(const Picture& picture, const Shown& shown)
{
    Image& image = images[&picture];
    const bool slots = picture.colours == ImageColours::SLOTS;
    if (!image.texture || !image.IsOf(picture))
    {
        const auto keep = [](const auto& pixels) { return pixels.size() > KEPT_PIXELS ? std::decay_t<decltype(pixels)>() : pixels; };
        image = {nullptr, picture.width, picture.height, picture.colours, keep(picture.slots), keep(picture.rgba), std::nullopt, std::nullopt};
        const ImageTexture::Limits limits{max_texture, picture.pixel_scale, indexed};
        SDL_Renderer* renderer = graphics->GetRenderer();
        image.texture = slots ? std::make_unique<ImageTexture>(renderer, picture.width, picture.height, picture.slots, limits)
                              : std::make_unique<ImageTexture>(renderer, picture.width, picture.height, limits);
    }
    // Written again only when the colours change
    if (slots)
    {
        const ImageTexture::Colours colours = ColoursOf(picture, shown);
        if (!image.colours || !Same(*image.colours, colours))
        {
            image.texture->SetColours(picture.slots, colours);
            image.colours = colours;
        }
        return;
    }
    const int level = shown.GetLevel(picture.fade_with);
    if (image.level != level)
    {
        std::vector<uint32_t> shaded(picture.rgba.size());
        std::transform(picture.rgba.begin(), picture.rgba.end(), shaded.begin(), [level](uint32_t rgba) { return ShadeRgb(rgba, level); });
        image.texture->SetPixels(shaded);
        image.level = level;
    }
}

void ScreenView::State::Draw(const std::vector<Placed>& list) const
{
    for (const Placed& placed : list)
    {
        const Picture& picture = *placed.picture;
        const Picture::Rect part = picture.GetFrame(placed.frame);
        const double unit = static_cast<double>(frame.w) / frame_width; // A game pixel
        images.at(&picture).texture->Draw({part.x, part.y, part.width, part.height}, frame.x + (placed.x - picture.origin_x) * unit,
                                          frame.y + (placed.y - picture.origin_y) * unit, unit / picture.pixel_scale);
    }
}

namespace
{
    class Part : public IDrawable
    {
    public:
        explicit Part(std::function<void()> draw) : draw(std::move(draw)) {}
        void OnTick(unsigned int) override {}
        void OnUpdate(double) override {}
        void Draw(SDL_Renderer*) override { draw(); }

    private:
        std::function<void()> draw;
    };
}

ScreenView::ScreenView(std::shared_ptr<Graphics> graphics, int max_texture) : state(std::make_shared<State>())
{
    // The software renderer draws 8-bit textures several times slower than 32-bit ones (see RoomView)
    const char* name = SDL_GetRendererName(graphics->GetRenderer());
    state->indexed = !(name && std::string(name) == SDL_SOFTWARE_RENDERER);
    state->graphics = std::move(graphics);
    state->max_texture = max_texture;
    const auto part = [this](std::vector<Placed> State::*list) { return std::make_shared<Part>([shared = state, list] { shared->Draw((*shared).*list); }); };
    pictures = part(&State::pictures);
    sprites = part(&State::sprites);
    overlays = part(&State::overlays);
}

ScreenView::~ScreenView()
{
    // (The parts, if they outlive this, draw nothing)
    state->Show(nullptr);
}

void ScreenView::Show(const Shown* shown)
{
    state->Show(shown);
}

void ScreenView::UseIndexedTextures(bool indexed)
{
    if (indexed != state->indexed)
    {
        state->indexed = indexed;
        for (auto& [picture, image] : state->images)
        {
            image.texture.reset(); // Made again when next shown
        }
    }
}
