// Link with the native engine in place of main.cpp. Run from build/ with
// SDL_VIDEO_DRIVER=dummy and a stock ROM or exported archive as argv[1].
#include "DefaultAssets.h"
#include "InventoryMenu.h"
#include "Palette.h"

#include <cassert>

static void Check(const AssetSource& assets)
{
    auto graphics = std::make_shared<Graphics>(640, 448, "Equipment test");
    auto fonts = LoadDefaultAssets("assets");
    assets.GetTextEncoding().MergeMainFont(fonts.main_font, assets.GetTileImages("MainFont"));
    assets.GetTextEncoding().MergeMenuFont(fonts.menu_font, assets.GetTileImages("MenuFont"));
    auto tiles = std::make_shared<Texture>(graphics, assets.GetTileImages("StatusBarGfx").Pack(), 8, 8, 4);
    InventoryMenu menu(graphics, assets, fonts.menu_font, fonts.main_font, tiles);
    menu.SetTop(96);
    const auto tap = [&](Joypad pad)
    {
        const int sound = menu.Tick(pad, true);
        for (int n = 0; n < 12; ++n) menu.Tick({}, true);
        return sound;
    };
    const Joypad start{.start = true}, right{.right = true}, left{.left = true}, down{.down = true};
    const Joypad confirm{.a = true}, cancel{.b = true};
    tap(start);
    tap(right);
    tap(left);
    tap(right);
    menu.Draw(graphics->GetRenderer());
    assert(menu.GetEquipment() == Player::Equipment{});
    assert(tap(confirm) == 0x68);
    tap(right);
    tap(right);
    tap(confirm);
    assert(menu.GetEquipment().sword == 3);
    tap(down);
    tap(Joypad{.c = true});
    tap(down);
    tap(confirm);
    tap(down);
    tap(confirm);
    const Player::Equipment chosen{3, 10, 5, 13};
    assert(menu.GetEquipment() == chosen);
    assert(chosen.Defence() == 0xCC);
    const auto colours = assets.GetPlayerPalette(chosen.sword, chosen.armour);
    assert(colours[13] == assets.GetPalette("SwordPalSwaps_2")[0]);
    assert(colours[11] == assets.GetPalette("ArmourPalSwaps_2")[0]);
    tap(cancel);
    assert(!menu.IsOpen());
    tap(start);
    tap(confirm); // Opens on Use every visit.
    tap(right);
    tap(confirm);
    assert(menu.GetEquipment() == chosen);
    tap(start);
    tap(start);
    tap(right);
    assert(tap(confirm) == 0x68);
    tap(left);
    tap(left);
    tap(confirm); // Saved cursor was on the ring row.
    assert((menu.GetEquipment() == Player::Equipment{3, 10, 5, 0}));
    menu.Draw(graphics->GetRenderer());

    // EkeEke is stocked, Dahl has never been collected, Detox Grass is depleted.
    tap(cancel);
    menu.SetUseStock({{0, 1}, {18, 0}});
    tap(start);
    menu.Draw(graphics->GetRenderer());
    tap(confirm);
    // The Use cursor was on slot two, now Detox Grass. No gap for Dahl.
    assert(tap(confirm) == 0x44);
    assert(menu.IsOpen());
    assert(tap(right) == 0);
    tap(left);
    assert(tap(confirm) == 0x43);
    menu.SetUseStock({{0, 0}});
    assert(tap(confirm) == 0x44);
    menu.SetUseStock({{0, 1}});
    assert(tap(confirm) == 0x43);
    menu.SetUseStock({});
    assert(tap(confirm) == 0);
    menu.Draw(graphics->GetRenderer());
}

int main(int argc, char** argv)
{
    if (argc != 2 || !SDL_Init(SDL_INIT_VIDEO)) return 1;
    Check(*OpenAssetSource(argv[1]));
    SDL_Quit();
}
