// debug_menu_test [ARCHIVE.zip...]: the game's debug menu (misc/debugmenu.asm) as DebugMenu runs it.
//
// Always (hand-made menus):
// - JmpToDebugActionTableEntry: each level drawn as it opens (its title, then the cursor's name or
//   number), the latch cleared, not seeded: a button held as a menu opens is a new press at its
//   first poll (a held A goes on from the top into the map menu and warps to its first map; a
//   held C plays the sound menu's first sound at once)
// - _pollInput: only newly pressed buttons (pad & (pad ^ latch)), the highest one's action
//   (Start over A over C over B over Right over Left), _buttonActions' map; Up and Down nothing
// - IncrementVar, DecrementVar: the cursor wraps within the level's count, a redraw after
// - the exits: ClearTextbox and DBGF_CLOSE, which closes every level (a menu's B closes the top)
// - SoundMenu, MusicMenu: SND_FadeOut as they open; their enter plays the id, the menu staying
// - MapMenuEnter: the box closed, the menu closed, the map's room and cell
// - FlagMenuEnter: the box closed, the menu closed, clear_bytes, FlagsToSet up to and including
//   the option's flag; a negative option none
// - ParseDebugMenu: the format's refusals (a kind twice, an unknown key, a short buttons list)
// With archives (the six releases'): state/debug_menu.yaml as each release's code has it: the
// titles, MapList's 26 maps (MASSAN first), FlagMenuOpts' 16 options (17 in DE and FR: the $0021
// LITHOGRAPH option fourth), SfxList's 47, MusicList's 40, 32 flag bytes cleared, SND_FadeOut $FD,
// _buttonActions.

#include "Check.h"

#include "AssetSource.h"
#include "DebugMenu.h"
#include "DebugMenuData.h"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace
{
    using Effect = DebugMenu::Effect;
    using Kind = DebugMenu::Effect::Kind;
    using Button = DebugMenuData::Button;

    constexpr uint8_t UP = 0x01, DOWN = 0x02, LEFT = 0x04, RIGHT = 0x08, B = 0x10, C = 0x20, A = 0x40, START = 0x80;

    std::shared_ptr<const DebugMenuData> MakeMenu()
    {
        auto data = std::make_shared<DebugMenuData>();
        data->title = 0x1D;
        data->buttons = {Button::NONE, Button::NONE, Button::PREVIOUS, Button::NEXT, Button::EXIT, Button::ENTER, Button::ENTER, Button::ENTER};
        DebugMenuData::Menu map;
        map.kind = DebugMenuData::Kind::MAP;
        map.name = map.title = 0x21;
        map.option_names = 0x22;
        map.maps = {{0x250, 0x21, 0x30}, {0xB4, 0x26, 0x1D}, {0x259, 0x2D, 0x13}};
        DebugMenuData::Menu flag;
        flag.kind = DebugMenuData::Kind::FLAG;
        flag.name = flag.title = 0x3C;
        flag.option_names = 0x3D;
        flag.clear_bytes = 0x20;
        flag.options = {0xFFFF, 0x14, 0x22};
        flag.to_set = {0x07, 0x10, 0x11, 0x00, 0x14, 0x06, 0x15, 0x16, 0x22, 0xFFFF};
        DebugMenuData::Menu sound;
        sound.kind = DebugMenuData::Kind::SOUND;
        sound.name = sound.title = 0x1F;
        sound.number = 0x20;
        sound.fade_out = 0xFD;
        sound.options = {0x41, 0x42};
        DebugMenuData::Menu music;
        music.kind = DebugMenuData::Kind::MUSIC;
        music.name = music.title = 0x1E;
        music.number = 0x20;
        music.fade_out = 0xFD;
        music.options = {0x01, 0x02, 0x03};
        data->menus = {map, flag, sound, music};
        return data;
    }

    std::vector<DebugMenu::Text> Texts(const std::vector<Effect>& effects)
    {
        std::vector<DebugMenu::Text> out;
        for (const Effect& e : effects)
        {
            if (e.kind == Kind::DRAW)
            {
                out.insert(out.end(), e.texts.begin(), e.texts.end());
            }
        }
        return out;
    }

    bool Has(const std::vector<Effect>& effects, Kind kind)
    {
        for (const Effect& e : effects)
        {
            if (e.kind == kind)
            {
                return true;
            }
        }
        return false;
    }

    // The top menu drawn as it opens; Right and Left wrap its cursor, each a redraw; held buttons
    // do nothing after their first poll; Up and Down nothing at all
    void TestTopMenu()
    {
        DebugMenu menu(MakeMenu());
        auto out = menu.Open();
        CHECK(Texts(out) == (std::vector<DebugMenu::Text>{{0x1D, std::nullopt}, {0x21, std::nullopt}}));
        CHECK(menu.Poll(0).empty());
        CHECK(Texts(menu.Poll(LEFT)) == (std::vector<DebugMenu::Text>{{0x1D, std::nullopt}, {0x1E, std::nullopt}}));
        CHECK_EQ(menu.Levels().back().cursor, 3u);
        CHECK(menu.Poll(LEFT).empty()); // Held: no new press
        CHECK(menu.Poll(0).empty());
        menu.Poll(RIGHT);
        CHECK_EQ(menu.Levels().back().cursor, 0u);
        menu.Poll(0);
        menu.Poll(RIGHT);
        CHECK_EQ(menu.Levels().back().cursor, 1u);
        menu.Poll(0);
        CHECK(menu.Poll(UP).empty());
        CHECK(menu.Poll(DOWN | UP).empty());
        CHECK_EQ(menu.Levels().back().cursor, 1u);
        CHECK(!menu.Closed());
        // B exits: the box closed, the menu over
        menu.Poll(0);
        out = menu.Poll(B);
        CHECK(out.size() == 1 && out[0].kind == Kind::CLOSE_TEXT);
        CHECK(menu.Closed());
        CHECK(menu.Poll(A).empty());
    }

    // The highest newly pressed bit wins: Start (enter) over B (exit), Right (next) over Left; a
    // held button's newly pressed partner alone counts
    void TestPriority()
    {
        DebugMenu menu(MakeMenu());
        menu.Open();
        menu.Poll(LEFT | RIGHT);
        CHECK_EQ(menu.Levels().back().cursor, 1u);
        menu.Poll(0);
        auto out = menu.Poll(B | START);
        CHECK(!menu.Closed());
        CHECK_EQ(menu.Levels().size(), 2u); // The flag menu
        CHECK(Texts(out) == (std::vector<DebugMenu::Text>{{0x3C, std::nullopt}, {0x3D, std::nullopt}}));
        // Right held: Left pressed with it alone counts (previous), then C with both (enter: the
        // first option's, no flags set)
        menu.Poll(0);
        menu.Poll(RIGHT);
        CHECK_EQ(menu.Levels().back().cursor, 1u);
        menu.Poll(RIGHT | LEFT);
        CHECK(!menu.Closed());
        CHECK_EQ(menu.Levels().back().cursor, 0u);
        out = menu.Poll(RIGHT | LEFT | C);
        CHECK(menu.Closed());
        CHECK(Has(out, Kind::FLAGS));
        CHECK(out.size() == 2 && out[1].set.empty());
    }

    // The latch cleared as each menu opens: A held from before the menu opened goes from the top
    // into the map menu (its first poll), and on into the warp to the first map (the next)
    void TestCascade()
    {
        DebugMenu menu(MakeMenu());
        menu.Open();
        CHECK_EQ(menu.Latch(), 0);
        auto out = menu.Poll(A);
        CHECK_EQ(menu.Levels().size(), 2u);
        CHECK_EQ(menu.Latch(), 0); // Cleared as the map menu opened
        CHECK(Texts(out) == (std::vector<DebugMenu::Text>{{0x21, std::nullopt}, {0x22, std::nullopt}}));
        out = menu.Poll(A);
        CHECK(menu.Closed());
        CHECK(out.size() == 2 && out[0].kind == Kind::CLOSE_TEXT && out[1].kind == Kind::WARP);
        CHECK(out.size() == 2 && out[1].map.room == 0x250 && out[1].map.x == 0x21 && out[1].map.y == 0x30);
        // C held into the sound menu: at its first poll C is new again (and over Right), the first
        // sound played
        DebugMenu sound(MakeMenu());
        sound.Open();
        sound.Poll(LEFT);
        sound.Poll(0);
        sound.Poll(LEFT);
        sound.Poll(0);
        out = sound.Poll(C);
        CHECK(out.size() == 2 && out[0].kind == Kind::SOUND && out[0].sound == 0xFD); // SND_FadeOut first
        CHECK(Texts(out) == (std::vector<DebugMenu::Text>{{0x1F, std::nullopt}, {0x20, 0x41}}));
        out = sound.Poll(C | RIGHT);
        // (C is new to the cleared latch too, and the higher bit: enter, the first sound played)
        CHECK(out.size() == 1 && out[0].kind == Kind::SOUND && out[0].sound == 0x41);
        out = sound.Poll(C | RIGHT);
        CHECK(out.empty());
        sound.Poll(0);
        out = sound.Poll(RIGHT);
        CHECK(Texts(out) == (std::vector<DebugMenu::Text>{{0x1F, std::nullopt}, {0x20, 0x42}}));
        sound.Poll(0);
        sound.Poll(RIGHT);
        CHECK_EQ(sound.Levels().back().cursor, 0u); // Wrapped
        sound.Poll(0);
        out = sound.Poll(START);
        CHECK(out.size() == 1 && out[0].sound == 0x41);
        CHECK(!sound.Closed()); // The sound menu stays
        sound.Poll(0);
        // B in a menu closes it and the top menu
        out = sound.Poll(B);
        CHECK(out.size() == 1 && out[0].kind == Kind::CLOSE_TEXT);
        CHECK(sound.Closed());
        CHECK(sound.Levels().empty());
    }

    // FlagMenuEnter's flags: none for a negative option, else FlagsToSet up to and including it
    void TestFlags()
    {
        const std::vector<std::vector<uint16_t>> expected = {{}, {0x07, 0x10, 0x11, 0x00, 0x14}, {0x07, 0x10, 0x11, 0x00, 0x14, 0x06, 0x15, 0x16, 0x22}};
        for (std::size_t option = 0; option < expected.size(); ++option)
        {
            DebugMenu menu(MakeMenu());
            menu.Open();
            menu.Poll(RIGHT);
            menu.Poll(A);
            for (std::size_t k = 0; k < option; ++k)
            {
                menu.Poll(0);
                menu.Poll(RIGHT);
            }
            menu.Poll(0);
            const auto out = menu.Poll(A);
            CHECK(menu.Closed());
            CHECK(out.size() == 2 && out[1].kind == Kind::FLAGS && out[1].clear_bytes == 0x20);
            CHECK_MSG(out.size() == 2 && out[1].set == expected[option], "option " + std::to_string(option));
        }
        // The music menu: its fade out, its number string with the track
        DebugMenu menu(MakeMenu());
        menu.Open();
        menu.Poll(LEFT);
        menu.Poll(0);
        const auto out = menu.Poll(A);
        CHECK(out.size() == 2 && out[0].kind == Kind::SOUND && out[0].sound == 0xFD);
        CHECK(Texts(out) == (std::vector<DebugMenu::Text>{{0x1E, std::nullopt}, {0x20, 0x01}}));
    }

    std::string Refusal(const std::string& yaml)
    {
        try
        {
            ParseDebugMenu(YAML::Load(yaml), "debug_menu.yaml");
        }
        catch (const std::exception& e)
        {
            return e.what();
        }
        return {};
    }

    void TestParse()
    {
        const std::string head = "title: 0x1d\nbuttons: [none, none, previous, next, exit, enter, enter, enter]\nmenus:\n";
        const std::string map = "  - {kind: map, name: 0x21, title: 0x21, option_names: 0x22, options: [{room: 0x250, x: 0x21, y: 0x30}]}\n";
        const std::string sound = "  - {kind: sound, name: 0x1f, title: 0x1f, number: 0x20, fade_out: 0xfd, options: [0x41]}\n";
        const DebugMenuData data = ParseDebugMenu(YAML::Load(head + map + sound), "debug_menu.yaml");
        CHECK_EQ(data.menus.size(), 2u);
        CHECK(data.menus[1].fade_out == 0xFD);
        CHECK(data.buttons[2] == Button::PREVIOUS);
        CHECK(Refusal(head + map + map).find("map twice") != std::string::npos);
        CHECK(Refusal(head + map + "  - {kind: sound, name: 0x1f, title: 0x1f, number: 0x20, options: [0x41]}\n").find("fade_out") !=
              std::string::npos);
        CHECK(Refusal(head + "  - {kind: map, name: 0x21, title: 0x21, option_names: 0x22, extra: 1, options: [{room: 1, x: 2, y: 3}]}\n")
                  .find("extra") != std::string::npos);
        CHECK(!Refusal("title: 0x1d\nbuttons: [none]\nmenus:\n" + map).empty());
    }

    // The archive's menu, as each release's code has it
    void CheckArchive(const std::string& path)
    {
        const auto assets = OpenAssetSource(path);
        CHECK_MSG(assets->GetDebugMenuError().empty(), path + ": " + assets->GetDebugMenuError());
        if (!assets->GetDebugMenuError().empty())
        {
            return;
        }
        const DebugMenuData& data = assets->GetDebugMenu();
        CHECK_EQ(data.title, 0x1D);
        CHECK(data.buttons == (std::array<Button, 8>{Button::NONE, Button::NONE, Button::PREVIOUS, Button::NEXT, Button::EXIT, Button::ENTER,
                                                     Button::ENTER, Button::ENTER}));
        CHECK_EQ(data.menus.size(), 4u);
        if (data.menus.size() != 4)
        {
            return;
        }
        const bool de_fr = path.find("_de") != std::string::npos || path.find("_fr") != std::string::npos;
        const DebugMenuData::Menu& map = data.menus[0];
        CHECK(map.kind == DebugMenuData::Kind::MAP);
        CHECK_EQ(map.title, 0x21);
        CHECK_EQ(map.option_names, 0x22);
        CHECK_EQ(map.maps.size(), 26u);
        CHECK(!map.maps.empty() && map.maps[0].room == 0x250 && map.maps[0].x == 0x21 && map.maps[0].y == 0x30);
        const DebugMenuData::Menu& flag = data.menus[1];
        CHECK(flag.kind == DebugMenuData::Kind::FLAG);
        CHECK_EQ(flag.title, 0x3C);
        CHECK_EQ(flag.option_names, 0x3D);
        CHECK_EQ(flag.clear_bytes, 32);
        CHECK_EQ(flag.options.size(), de_fr ? 17u : 16u);
        CHECK(flag.options.size() > 3 && flag.options[3] == (de_fr ? 0x21 : 0x23));
        CHECK(!flag.to_set.empty() && flag.to_set.back() == 0xFFFF);
        const DebugMenuData::Menu& sound = data.menus[2];
        CHECK(sound.kind == DebugMenuData::Kind::SOUND);
        CHECK_EQ(sound.options.size(), 47u);
        CHECK_EQ(sound.number, 0x20);
        CHECK_EQ(sound.fade_out, 0xFD);
        const DebugMenuData::Menu& music = data.menus[3];
        CHECK(music.kind == DebugMenuData::Kind::MUSIC);
        CHECK_EQ(music.options.size(), 40u);
        CHECK_EQ(music.title, 0x1E);
        CHECK_EQ(music.fade_out, 0xFD);
        // Each option a flag in to_set, so FlagMenuEnter's loop ends
        for (const uint16_t option : flag.options)
        {
            CHECK_MSG((option & 0x8000) || std::find(flag.to_set.begin(), flag.to_set.end(), option) != flag.to_set.end(),
                      path + ": option " + std::to_string(option) + " is in FlagsToSet");
        }
    }
}

int main(int argc, char** argv)
{
    TestTopMenu();
    TestPriority();
    TestCascade();
    TestFlags();
    TestParse();
    for (int i = 1; i < argc; ++i)
    {
        const int failed = check::failed;
        try
        {
            CheckArchive(argv[i]);
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, std::string(argv[i]) + ": " + e.what());
        }
        std::printf("%s: %s\n", argv[i], check::failed == failed ? "passed" : "FAILED");
    }
    std::printf("debug_menu_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
