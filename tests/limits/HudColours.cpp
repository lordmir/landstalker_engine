// hud_colours_test (T8, T10): the UI's colours without a ROM or archive, drawn by SDL's software
// renderer under its dummy video driver (no window shows).
//
// - StatusBarColours: the code's colours and the line's own under a fade of all 64 colours, the Nole
//   warp's whitening and the flashes, which leave the status bar's line alone; a room fade's 58 colours
//   leave it too (RoomSession::GetStatusBarDarkness gives no level).
// - Palette: its colours always worked out from its words, past 16 of them too; a line's own colours.
// - Texture: a line's own colours over the image's, an image's own shaded, an rgb image's pixels.
// - FpsBox's pulse is its own: the HUD made of the same tiles and palette stays as it was.
#include "Check.h"

#include "Font.h"
#include "FpsBox.h"
#include "Graphics.h"
#include "Hud.h"
#include "Palette.h"
#include "PaletteOps.h"
#include "Texture.h"

#include <SDL3/SDL.h>

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace
{
    constexpr uint32_t RICH = Rgba(0x5A, 0x9B, 0xF2, 0x80);

    bool Same(SDL_Color a, SDL_Color b)
    {
        return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
    }

    PaletteLine StatusLine()
    {
        PaletteLine line;
        line.words[10] = 0x842;
        line.words[11] = 0xEEE;
        line.words[12] = 0x00A;
        line.words[13] = 0xA6E;
        line.words[14] = 0x666;
        line.own.Set(70, RICH);
        line.own.Set(254, Rgba(250, 0, 40));
        return line;
    }

    void StatusBar()
    {
        using Id = VisualEffect::Id;
        const PaletteLine line = StatusLine();
        const Palette palette(line, 10, 14);
        struct Case
        {
            const char* what;
            VisualEffect effect;
            int level;
            uint32_t own70, own254;
        };
        for (const Case& c : {Case{"as it is (a room fade's 58 colours)", {}, 0, RICH, Rgba(250, 0, 40)},
                              Case{"a whole fade at 2", {}, 2, Rgba(30, 95, 182, 0x80), Rgba(190, 0, 0)},
                              Case{"a whole fade at 7", {}, 7, Rgba(0, 0, 0, 0x80), Rgba(0, 0, 0)},
                              Case{"a whole white fade at 7", {}, -7, Rgba(210, 210, 242, 0x80), Rgba(250, 210, 210)},
                              Case{"the Nole warp's whitening", VisualEffect::WithColours(Id::NOLE_OUT, 0, 1, 0), 0,
                                   Rgba(120, 185, 242, 0x80), Rgba(250, 30, 70)},
                              Case{"the red flash", VisualEffect::WithColours(Id::RED, 0, 0, 3), 0, RICH, Rgba(250, 0, 40)},
                              Case{"the black flash", VisualEffect::WithColours(Id::BLACK, 0, 0, 1), 0, RICH, Rgba(250, 0, 40)}})
        {
            const ShownLine shown = StatusBarColours(palette, c.effect, c.level);
            CHECK_EQ(shown.own.rgba[70], c.own70);
            CHECK_EQ(shown.own.rgba[254], c.own254);
            CHECK_MSG(shown.own.set == line.own.set, std::string(c.what) + ": the same own colours");
            // An image's own colour goes as the line's does
            CHECK_MSG(shown.shade && shown.shade(RICH) == c.own70, std::string(c.what) + ": an image's own colour");
            // And as a colour with no slot does everywhere (ShowOwn)
            CHECK_MSG(shown.shade(RICH) == ShowOwn(RICH, LineTone{}, c.level, true, c.effect, VisualEffect::Line::STATUS_BAR),
                      std::string(c.what) + ": as ShowOwn");
            CHECK_MSG(shown.code.size() == 16 && shown.code[0].a == 0, std::string(c.what) + ": colour 0 transparent");
            for (std::size_t i = 1; i < shown.code.size(); ++i)
            {
                const uint16_t word = palette.GetGenesisColour(static_cast<unsigned>(i));
                const uint16_t expected = c.effect.Colour(Palette::Shade(word, c.level), VisualEffect::Line::STATUS_BAR);
                CHECK_MSG(Same(shown.code[i], Palette::GenesisToSdlColour(expected)), std::string(c.what) + ": colour " + std::to_string(i));
            }
        }
    }

    void Palettes()
    {
        const Palette status(StatusLine(), 10, 14);
        CHECK(status.GetColourCount() == 16 && status.GetSdlColours().size() == 16);
        CHECK(status.GetGenesisColour(1) == 0xCCC && status.GetGenesisColour(2) == 0 && status.GetGenesisColour(10) == 0x842);
        CHECK(Same(status.GetSdlColour(0), SDL_Color{0, 0, 0, 0}));
        CHECK(Same(status.GetSdlColour(15), SDL_Color{0, 0, 0, 255})); // Opaque, for the outlines
        CHECK(Same(status.GetSdlColour(16), SDL_Color{0, 0, 0, 0}) && status.GetGenesisColour(16) == 0);
        CHECK(status.GetOwn() == StatusLine().own && Palette(std::vector<uint16_t>{0, 0x246}).GetOwn().Empty());
        // The whole line
        PaletteLine whole = StatusLine();
        whole.words[1] = 0x246;
        CHECK(Palette(whole).GetGenesisColour(1) == 0x246);
        // More than a line's words: as many as they need, each in its place
        std::vector<uint16_t> words;
        for (uint16_t i = 0; i < 40; ++i)
        {
            words.push_back(static_cast<uint16_t>(i * 2 % 16 << 4));
        }
        const Palette many(words, 10);
        bool placed = many.GetColourCount() == 50 && many.GetSdlColours().size() == 50;
        for (unsigned int i = 0; placed && i < words.size(); ++i)
        {
            placed = many.GetGenesisColour(10 + i) == words[i] && Same(many.GetSdlColour(10 + i), Palette::GenesisToSdlColour(words[i]));
        }
        CHECK_MSG(placed, "40 words from colour 10");
        // The colours shown follow the words
        Palette changed(StatusLine(), 10, 14);
        changed.SetGenesisColour(12, 0x0E0);
        changed.SetGenesisColour(16, 0x0E0); // (No such colour: nothing)
        CHECK(changed.GetGenesisColour(12) == 0x0E0 && Same(changed.GetSdlColour(12), Palette::GenesisToSdlColour(0x0E0)));
    }

    std::shared_ptr<Graphics> MakeGraphics()
    {
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
        SDL_SetHint(SDL_HINT_RENDER_DRIVER, SDL_SOFTWARE_RENDERER);
        if (!SDL_Init(SDL_INIT_VIDEO))
        {
            throw std::runtime_error(std::string("SDL_Init: ") + SDL_GetError());
        }
        return std::make_shared<Graphics>(640, 448, "hud colours");
    }

    // What draw draws over magenta, as 0xRRGGBBAA
    template <class F> std::vector<uint32_t> Drawn(Graphics& graphics, F draw)
    {
        SDL_Renderer* renderer = graphics.GetRenderer();
        SDL_SetRenderDrawColor(renderer, 255, 0, 255, 255);
        SDL_RenderClear(renderer);
        draw(renderer);
        SDL_Surface* read = SDL_RenderReadPixels(renderer, nullptr);
        SDL_Surface* rgba = read ? SDL_ConvertSurface(read, SDL_PIXELFORMAT_RGBA32) : nullptr;
        SDL_DestroySurface(read);
        std::vector<uint32_t> out;
        for (int y = 0; rgba && y < rgba->h; ++y)
        {
            const auto* row = static_cast<const uint8_t*>(rgba->pixels) + static_cast<std::ptrdiff_t>(y) * rgba->pitch;
            for (int x = 0; x < rgba->w; ++x)
            {
                out.push_back(Rgba(row[4 * x], row[4 * x + 1], row[4 * x + 2]));
            }
        }
        SDL_DestroySurface(rgba);
        CHECK_MSG(!out.empty(), "drawn and read back");
        return out;
    }

    void Textures(const std::shared_ptr<Graphics>& graphics)
    {
        // Two 8x1 tiles: the code's 11, own 70 (in the line too) and 71 (the image's alone), 0
        TileImages images;
        images.width = 8;
        images.height = 1;
        images.bpp = 4;
        images.tiles = {{11, 11, 70, 70, 71, 71, 0, 0}, {71, 0, 70, 0, 11, 0, 15, 0}};
        images.own.Set(70, Rgba(1, 2, 3));
        images.own.Set(71, Rgba(100, 33, 250));
        CHECK_EQ(images.PackedBpp(), 8);
        const Palette palette(StatusLine(), 10, 14);
        const auto row = [&](Texture& texture, int tile) {
            const auto pixels = Drawn(*graphics, [&](SDL_Renderer* r) { texture.DrawTile(r, tile, 0, 0); });
            return std::vector<uint32_t>(pixels.begin(), pixels.begin() + std::min<std::ptrdiff_t>(8, static_cast<std::ptrdiff_t>(pixels.size())));
        };
        const uint32_t magenta = Rgba(255, 0, 255), white = Rgba(210, 210, 210), black = Rgba(0, 0, 0);
        PaletteLine opaque = StatusLine();
        opaque.own.Set(70, Rgba(0x5A, 0x9B, 0xF2));
        const Palette line(opaque, 10, 14);
        Texture texture(graphics, images);
        texture.Show(line.Shown());
        const uint32_t own70 = Rgba(0x5A, 0x9B, 0xF2), own71 = Rgba(100, 33, 250);
        CHECK_MSG(row(texture, 0) == std::vector<uint32_t>({white, white, own70, own70, own71, own71, magenta, magenta}),
                  "the line's own colour over the image's, the image's where the line has none");
        CHECK_MSG(row(texture, 1) == std::vector<uint32_t>({own71, magenta, own70, magenta, white, magenta, black, magenta}), "the second tile");
        Texture copy(texture);
        copy.Show(StatusBarColours(line, {}, 1));
        CHECK_MSG(row(copy, 0) == std::vector<uint32_t>({Rgba(180, 180, 180), Rgba(180, 180, 180), Rgba(60, 125, 212), Rgba(60, 125, 212),
                                                         Rgba(70, 3, 220), Rgba(70, 3, 220), magenta, magenta}),
                  "a fade's step on each");
        CHECK_MSG(row(texture, 0)[2] == own70, "the copy's colours are its own");

        // The same in rgb: each pixel its own colour, shaded, whatever the line
        TileImages rgb;
        rgb.width = 8;
        rgb.height = 1;
        rgb.bpp = 4;
        rgb.colours = ImageColours::RGB;
        rgb.rgba = {{white, white, own70, own70, own71, own71, 0, 0}, {black, black, black, black, black, black, black, black}};
        rgb.tiles = {{1, 1, 1, 1, 1, 1, 0, 0}, {1, 1, 1, 1, 1, 1, 1, 1}};
        Texture painted(graphics, rgb);
        CHECK(painted.IsRgb() && painted.GetTileCount() == 2 && !texture.IsRgb());
        painted.Show(line.Shown());
        CHECK_MSG(row(painted, 0) == row(texture, 0), "rgb pixels as they are");
        painted.Show(StatusBarColours(line, {}, 1));
        CHECK_MSG(row(painted, 0) == row(copy, 0), "rgb pixels under a fade's step");
        painted.SetColours(line.GetSdlColours()); // (No colours of a palette to set)
        painted.Show(line.Shown());
        CHECK_MSG(row(painted, 0) == row(texture, 0), "rgb pixels once the fade is over");

        // Without own colours, the ROM's depth, as ever
        images.tiles = {{11, 11, 10, 10, 12, 12, 0, 0}};
        images.own = {};
        CHECK_EQ(images.PackedBpp(), 4);
        CHECK_EQ(images.Pack().size(), std::size_t{4});
        CHECK_EQ(Texture(graphics, images).GetTileBitdepth(), 4u);
    }

    void Boxes(const std::shared_ptr<Graphics>& graphics)
    {
        // Every tile filled with the box's background, colour 10
        TileImages images;
        images.width = 8;
        images.height = 8;
        images.bpp = 4;
        images.tiles.assign(80, std::vector<uint8_t>(64, 10));
        const auto tiles = std::make_shared<Texture>(graphics, images);
        const auto palette = std::make_shared<Palette>(StatusLine(), 10, 14);
        tiles->Show(palette->Shown());
        images.width = 8;
        images.tiles.assign(1, std::vector<uint8_t>(64, 0));
        const auto font = std::make_shared<Font>(std::make_shared<Texture>(graphics, images), U" ", std::unordered_map<char32_t, Font::CONTROL_CHAR>{});
        Hud hud(tiles, palette, 0, 0, 0, 8);
        FpsBox fps(tiles, palette, font);
        const auto draw_hud = [&] { return Drawn(*graphics, [&](SDL_Renderer* r) { hud.UIBox::Draw(r); }); };
        const auto draw_fps = [&] { return Drawn(*graphics, [&](SDL_Renderer* r) { fps.UIBox::Draw(r); }); };
        const auto hud_before = draw_hud(), fps_before = draw_fps();
        const uint32_t background = GenesisToRgb(0x842);
        CHECK_MSG(!hud_before.empty() && hud_before[0] == background && !fps_before.empty() && fps_before[0] == background, "both in colour 10");
        fps.OnUpdate(0.7);
        CHECK_MSG(draw_fps() != fps_before, "the FPS box pulses");
        CHECK_MSG(!Same(fps.GetBackgroundColour(), palette->GetSdlColour(10)), "in a colour that is no word's");
        CHECK_MSG(draw_hud() == hud_before, "the FPS box's pulse leaves the HUD's colours");
        CHECK_MSG(palette->GetGenesisColour(10) == 0x842 && Same(palette->GetSdlColour(10), Palette::GenesisToSdlColour(0x842)),
                  "and the palette they were made from");
        hud.ShowEffect({}, 0);
        CHECK_MSG(draw_hud() == hud_before, "so the HUD's next frame is as it was");
        // The line's own colour over the tiles' stays through the pulse
        images.tiles.assign(80, std::vector<uint8_t>(64, 254));
        images.own.Set(254, Rgba(1, 2, 3));
        FpsBox own(std::make_shared<Texture>(graphics, images), palette, font);
        const auto draw_own = [&] { return Drawn(*graphics, [&](SDL_Renderer* r) { own.UIBox::Draw(r); }); };
        const auto own_before = draw_own();
        CHECK_MSG(!own_before.empty() && own_before[0] == Rgba(250, 0, 40), "the FPS box in the line's own colour");
        own.OnUpdate(0.7);
        CHECK_MSG(draw_own() == own_before, "the FPS box's own colour as it pulses");
    }
}

int main()
{
    try
    {
        StatusBar();
        Palettes();
        const auto graphics = MakeGraphics();
        Textures(graphics);
        Boxes(graphics);
    }
    catch (const std::exception& e)
    {
        CHECK_MSG(false, std::string("threw: ") + e.what());
    }
    std::printf("%d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
