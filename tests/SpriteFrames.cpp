// sprite_frames_test: the sheet frame shown for a pose (ChooseSheetFrame, SpriteGraphics.h) on
// hand-made sheets. Past an animation's end the game reads on into the frame lists after it
// (LoadSpriteFrame doesn't check, spriterender.asm:222-236; SpriteAnimationFrames lays each sprite's
// lists one after another in its animations' order), so those frames are the game's (exact); past
// the sheet's last animation, or a frame the sheet hasn't, a stand-in (not exact). And the sheet a pose
// past its own sheet's end lies in (ResolveGlobalPose), on hand-made sheets.
//
// With each release's archive and ROM, also: the frame ResolveGlobalPose finds, for every graphic and for
// poses far past its sheet, is the one the game's own LoadSpriteFrame loads, found by its code and run on
// the 68000 interpreter, and it finds one just where the game's tables hold one; and where the collapse
// (combat.yaml's faint) of a player in another form lies. And which frames' tiles are compressed
// (compressed_frames), by each frame's own tile list in the ROM.
//
// Usage: sprite_frames_test [ARCHIVE.zip ROM.bin]...
// The archives and ROMs are the user's, given as arguments (none for ctest). Exits 1 if a check fails.
#include "Check.h"
#include "playback/RomRoutines.h"

#include "AssetSource.h"
#include "SpriteGraphics.h"
#include "combat/Faint.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace
{
    SpriteSheet MakeSheet(std::vector<std::vector<uint16_t>> animations, std::size_t frames)
    {
        SpriteSheet sheet;
        sheet.frame_width = sheet.frame_height = 8;
        sheet.frames.assign(frames, std::vector<uint8_t>(64, 1));
        sheet.animations = std::move(animations);
        return sheet;
    }

    // The frame shown for (animation, frame), and whether it's the game's; -1 none
    std::pair<int, bool> Shown(const SpriteSheet& sheet, std::size_t animation, std::size_t frame)
    {
        const std::optional<SheetFrame> shown = ChooseSheetFrame(sheet, SpritePose{animation, frame, false});
        return shown ? std::make_pair(static_cast<int>(shown->index), shown->exact) : std::make_pair(-1, false);
    }

    void CheckOverrun()
    {
        // Spinner-like: animation 1's fifth frame is animation 2's first
        const SpriteSheet sheet = MakeSheet({{0, 1, 0, 2}, {3, 4, 5, 6}, {7, 8}, {9}}, 10);
        CHECK(Shown(sheet, 1, 3) == std::make_pair(6, true));
        CHECK(Shown(sheet, 1, 4) == std::make_pair(7, true));
        CHECK(Shown(sheet, 1, 5) == std::make_pair(8, true));
        CHECK(Shown(sheet, 1, 6) == std::make_pair(9, true));
        CHECK(Shown(sheet, 0, 4) == std::make_pair(3, true));
        CHECK(Shown(sheet, 0, 10) == std::make_pair(9, true));
        // Past the last animation (the next sprite's lists): the same frame counting round its own
        CHECK(Shown(sheet, 1, 7) == std::make_pair(6, false));
        CHECK(Shown(sheet, 3, 1) == std::make_pair(9, false));
        // An empty list in between has no frames to read
        const SpriteSheet gap = MakeSheet({{0}, {}, {2, 3}}, 4);
        CHECK(Shown(gap, 0, 1) == std::make_pair(2, true));
        CHECK(Shown(gap, 0, 2) == std::make_pair(3, true));
        // A frame the sheet hasn't (an edited archive): a stand-in
        const SpriteSheet missing = MakeSheet({{0, 1}, {5, 2}}, 3);
        CHECK(Shown(missing, 0, 2) == std::make_pair(0, false));
        CHECK(Shown(missing, 0, 3) == std::make_pair(2, true));
        CHECK(Shown(missing, 1, 0) == std::make_pair(0, false));
    }

    void CheckCompressed()
    {
        SpriteSheet sheet = MakeSheet({{0, 1}, {2}}, 3);
        CHECK(!sheet.IsCompressed(SpritePose{0, 1, false}));
        sheet.compressed_frames = {1};
        CHECK(sheet.IsCompressed(SpritePose{0, 1, false}));
        CHECK(!sheet.IsCompressed(SpritePose{0, 0, false}));
        CHECK(!sheet.IsCompressed(SpritePose{1, 0, true}));
        CHECK(!SpriteSheet{}.IsCompressed(SpritePose{}));
    }

    // A pose by the graphic whose sheet has it
    using Place = std::tuple<int, std::size_t, std::size_t>;
    Place Resolve(const SpriteSheetLookup& sheets, uint8_t graphic, std::size_t animation, std::size_t frame)
    {
        const GlobalPose found = ResolveGlobalPose(sheets, graphic, SpritePose{animation, frame, false});
        return {found.graphic, found.pose.animation, found.pose.frame};
    }

    void CheckGlobalPoses()
    {
        std::map<uint8_t, std::shared_ptr<const SpriteSheet>> made;
        const auto add = [&made](uint8_t id, std::vector<std::vector<uint16_t>> animations, std::size_t frames) {
            made[id] = std::make_shared<const SpriteSheet>(MakeSheet(std::move(animations), frames));
        };
        add(4, {{0, 1}, {2, 3}}, 4);
        add(5, {{0}, {}, {1, 1, 1}}, 2);
        add(6, {}, 0);
        add(7, {{0, 1}}, 2);
        add(8, {{0, 9}, {1}}, 2);
        add(0xFF, {{0}}, 1);
        int asked = 0;
        const SpriteSheetLookup sheets = [&made, &asked](uint8_t id) {
            ++asked;
            const auto found = made.find(id);
            return found == made.end() ? nullptr : found->second;
        };
        // Its own: as it is, no other sheet looked at
        CHECK(Resolve(sheets, 4, 1, 1) == Place(4, 1, 1));
        CHECK_EQ(asked, 1);
        // Past an animation's end: the next one's frame
        CHECK(Resolve(sheets, 4, 0, 3) == Place(4, 1, 1));
        // Past the sheet's animations: the following sheets', from the first
        CHECK(Resolve(sheets, 4, 2, 0) == Place(5, 0, 0));
        CHECK(Resolve(sheets, 4, 4, 2) == Place(5, 2, 2));
        // (A sheet with none takes no place)
        CHECK(Resolve(sheets, 4, 5, 1) == Place(7, 0, 1));
        // Past the last frame of a sheet: the following sheets' first lists, an empty one passed
        CHECK(Resolve(sheets, 4, 1, 2) == Place(5, 0, 0));
        CHECK(Resolve(sheets, 4, 1, 3) == Place(5, 2, 0));
        CHECK(Resolve(sheets, 5, 1, 0) == Place(5, 2, 0));
        // Both
        CHECK(Resolve(sheets, 4, 4, 4) == Place(7, 0, 1));
        // The flip is the pose's
        CHECK(ResolveGlobalPose(sheets, 4, SpritePose{2, 0, true}).pose.hflip);
        CHECK(!ResolveGlobalPose(sheets, 4, SpritePose{2, 0, false}).pose.hflip);
        // No frame there (an edited sheet's), no sheet there, no more ids, no sheets at all: as it was
        CHECK(Resolve(sheets, 7, 1, 1) == Place(7, 1, 1));
        CHECK(Resolve(sheets, 7, 3, 0) == Place(7, 3, 0));
        CHECK(Resolve(sheets, 9, 1, 2) == Place(9, 1, 2));
        CHECK(Resolve(sheets, 0xFF, 1, 2) == Place(0xFF, 1, 2));
        CHECK(Resolve(SpriteSheetLookup{}, 4, 2, 0) == Place(4, 2, 0));
    }

    // The ROM's LoadSpriteFrame, and the table it reads
    class LoadSpriteFrame
    {
    public:
        // What it loads: the frame's address, or none if it reads past its two tables
        explicit LoadSpriteFrame(const std::vector<uint8_t>& rom, const std::string& name) : program(rom), bus(rom), cpu(program, bus)
        {
            // movea.l (a4),a0; moveq #0,d0; move.b SpriteGraphic(a1),d0; lsl.w #2,d0; move.w 6(a4,d0.w),d1;
            // move.w 4(a4,d0.w),d0; lsl.w #2,d0; adda.l d0,a0; move.w AnimationIndex(a1),d0; movea.l
            // (a0,d0.w),a0; move.w AnimationFrame(a1),d0; movea.l (a0,d0.w),a0; movem.l d7/a1/a3,-(sp)
            const std::vector<int> routine = {0x20, 0x54, 0x70, 0x00, 0x10, 0x29, 0x00, 0x0B, 0xE5, 0x48, 0x32, 0x34, 0x00, 0x06,
                                              0x30, 0x34, 0x00, 0x04, 0xE5, 0x48, 0xD1, 0xC0, 0x30, 0x29, 0x00, 0x24, 0x20, 0x70,
                                              0x00, 0x00, 0x30, 0x29, 0x00, 0x26, 0x20, 0x70, 0x00, 0x00, 0x48, 0xE7, 0x01, 0x50};
            // InitSpriteLoad: lea (g_VDPSpr16_Y).l,a2; lea (g_SpriteDrawList).l,a3; lea (SpriteGfxPtrPtr).l,a4;
            // move.w #$3A8,d2
            const std::vector<int> init = {0x45, 0xF9, -1, -1, -1, -1, 0x47, 0xF9, -1, -1, -1,
                                           -1,   0x49, 0xF9, -1, -1, -1, -1, 0x34, 0x3C, 0x03, 0xA8};
            const auto at = rom_routines::FindOnce(rom, routine, name, "LoadSpriteFrame");
            const auto before = rom_routines::FindOnce(rom, init, name, "InitSpriteLoad");
            if (!at || !before)
            {
                throw std::runtime_error("LoadSpriteFrame isn't found");
            }
            entry = *at;
            pointer = bus.Read(*before + 14, 4);
            // The tables one after the other: the animations up to the first list, the lists up to the
            // first frame's data
            animations = bus.Read(pointer, 4);
            lists = bus.Read(animations, 4);
            data = bus.Read(lists, 4);
            for (uint32_t entry_at = lists; entry_at < data; entry_at += 4)
            {
                data = std::min(data, bus.Read(entry_at, 4));
            }
        }
        std::optional<uint32_t> Run(uint8_t graphic, std::size_t animation, std::size_t frame)
        {
            constexpr uint32_t SPRITE = 0xFF5400;
            constexpr uint32_t ANIMATION_READ = 0x1A, FRAME_READ = 0x22, READ = 0x26;
            bus.Write(SPRITE + 0x0B, 1, graphic);
            bus.Write(SPRITE + 0x24, 2, static_cast<uint32_t>(animation * 4));
            bus.Write(SPRITE + 0x26, 2, static_cast<uint32_t>(frame * 4));
            for (uint32_t& d : cpu.d)
            {
                d = 0xA5A5A5A5;
            }
            cpu.a[1] = SPRITE;
            cpu.a[4] = pointer;
            cpu.pc = entry;
            const auto within = [this](uint32_t from, uint32_t to) {
                const uint32_t at = cpu.a[0] + m68k::SignExtend(cpu.d[0], 2);
                return at >= from && at < to;
            };
            while (cpu.pc != entry + READ)
            {
                if ((cpu.pc == entry + ANIMATION_READ && !within(animations, lists)) || (cpu.pc == entry + FRAME_READ && !within(lists, data)))
                {
                    return std::nullopt;
                }
                cpu.Step();
            }
            return cpu.a[0];
        }

    private:
        m68k::Program program;
        rom_routines::Machine bus;
        m68k::Cpu cpu;
        uint32_t entry = 0, pointer = 0, animations = 0, lists = 0, data = 0;
    };

    // Whether LoadSpriteTiles comes back with D0 -1 for the frame at address (spriterender.asm:777-829):
    // past its pieces (to the second byte with bit 7), a word per run of tiles: $8000 none, $2000
    // compressed (the last), else its tiles follow; $4000 the last
    bool IsCompressedInRom(const std::vector<uint8_t>& rom, std::size_t at)
    {
        do
        {
            at += 2;
        } while (!(rom.at(at - 1) & 0x80));
        for (;;)
        {
            const int word = rom.at(at) << 8 | rom.at(at + 1);
            at += 2;
            if (!(word & 0x8000))
            {
                if (word & 0x2000)
                {
                    return true;
                }
                at += static_cast<std::size_t>(word & 0x0FFF) * 2;
            }
            if (word & 0x4000)
            {
                return false;
            }
        }
    }

    void CheckRelease(const std::string& archive, const std::string& rom_path)
    {
        const std::vector<uint8_t> rom = rom_routines::ReadFile(rom_path);
        LoadSpriteFrame game(rom, rom_path);
        const auto source = OpenAssetSource(archive);
        std::vector<std::shared_ptr<const SpriteSheet>> read;
        try
        {
            while (read.size() <= 0xFF)
            {
                read.push_back(std::make_shared<const SpriteSheet>(source->GetSprite(static_cast<uint8_t>(read.size()))));
            }
        }
        catch (const std::out_of_range&)
        {
            // (No more)
        }
        const SpriteSheetLookup sheets = [&read](uint8_t id) { return id < read.size() ? read[id] : nullptr; };
        // Each sheet's frames where the game has them, by the poses within their own animations
        std::map<std::pair<int, int>, uint32_t> frames;
        std::size_t animations = 0;
        for (std::size_t id = 0; id < read.size(); ++id)
        {
            animations += read[id]->animations.size();
            for (std::size_t a = 0; a < read[id]->animations.size(); ++a)
            {
                for (std::size_t f = 0; f < read[id]->animations[a].size(); ++f)
                {
                    const auto loaded = game.Run(static_cast<uint8_t>(id), a, f);
                    CHECK_MSG(loaded.has_value(), archive + ": sprite " + std::to_string(id) + "'s own pose is in the game's tables");
                    const auto [known, added] = frames.try_emplace({static_cast<int>(id), read[id]->animations[a][f]}, loaded.value_or(0));
                    CHECK_MSG(added || known->second == loaded, archive + ": sprite " + std::to_string(id) + "'s frame is one frame of the game's");
                }
            }
        }
        int compressed = 0;
        for (const auto& [frame, address] : frames)
        {
            const bool is = read[static_cast<std::size_t>(frame.first)]->compressed_frames.count(static_cast<uint16_t>(frame.second)) != 0;
            CHECK_MSG(is == IsCompressedInRom(rom, address), archive + ": sprite " + std::to_string(frame.first) + "'s frame " +
                                                                 std::to_string(frame.second) + (is ? " isn't" : " is") + " compressed in the game");
            compressed += is;
        }
        CHECK_MSG(compressed > 50, archive + ": compressed frames (" + std::to_string(compressed) + ")");
        long own = 0, others = 0, outside = 0;
        const auto compare = [&](uint8_t graphic, std::size_t animation, std::size_t frame) {
            const std::string what = archive + ": sprite " + std::to_string(graphic) + " animation " + std::to_string(animation) + " frame " +
                                     std::to_string(frame);
            const auto loaded = game.Run(graphic, animation, frame);
            const GlobalPose found = ResolveGlobalPose(sheets, graphic, SpritePose{animation, frame, false});
            const SpriteSheet& sheet = *read[found.graphic];
            const bool has = found.pose.animation < sheet.animations.size() && found.pose.frame < sheet.animations[found.pose.animation].size();
            CHECK_MSG(has == loaded.has_value(), what + (loaded ? " isn't found" : " is past the game's tables"));
            if (!has || !loaded)
            {
                CHECK_MSG(found.graphic == graphic && found.pose.animation == animation && found.pose.frame == frame, what + " is left as it is");
                ++outside;
                return;
            }
            const auto shown = ChooseSheetFrame(sheet, found.pose);
            CHECK_MSG(shown && shown->exact && frames.at({found.graphic, static_cast<int>(shown->index)}) == *loaded,
                      what + " is the game's (" + m68k::Hex(*loaded) + "), found in sprite " + std::to_string(found.graphic));
            ++(found.graphic == graphic ? own : others);
        };
        // Every graphic's poses well past a small sheet's, as the collapse's are, then any at all
        constexpr std::size_t ANIMATIONS = 0x20, FRAMES = 0x14;
        for (std::size_t id = 0; id < read.size(); ++id)
        {
            for (std::size_t a = 0; a < ANIMATIONS; ++a)
            {
                for (std::size_t f = 0; f < FRAMES; ++f)
                {
                    compare(static_cast<uint8_t>(id), a, f);
                }
            }
        }
        std::mt19937 rng(0x5EED);
        constexpr int ANY = 20000;
        constexpr std::size_t MOST_FRAMES = 0x600;
        for (int i = 0; i < ANY; ++i)
        {
            compare(static_cast<uint8_t>(rng() % read.size()), rng() % (animations + 8), rng() % MOST_FRAMES);
        }
        CHECK_MSG(own > 1000 && others > 1000 && outside > 1000, archive + ": poses of each kind");

        // The collapse of a player in another form: facing away, then towards the camera
        constexpr uint8_t POCKETS = 0x41, DOG = 0x4D;
        const combat::FaintRules faint = combat::MakeFaintRules(source->GetCombatRules(), source->GetInputPlaybackRules());
        const auto collapse = [&](uint8_t graphic, std::size_t towards) {
            std::vector<Place> places;
            for (const uint16_t frame : faint.frames)
            {
                places.push_back(Resolve(sheets, graphic, faint.animation / 4u + towards, frame / 4u));
            }
            return places;
        };
        CHECK_MSG(collapse(POCKETS, 0) == (std::vector<Place>{{73, 1, 1}, {73, 1, 2}, {73, 1, 3}, {74, 0, 0}}), archive);
        CHECK_MSG(collapse(POCKETS, 1) == (std::vector<Place>{{74, 0, 1}, {74, 0, 2}, {74, 0, 3}, {74, 1, 0}}), archive);
        CHECK_MSG(collapse(DOG, 0) == (std::vector<Place>{{86, 0, 1}, {86, 0, 2}, {86, 0, 3}, {86, 1, 0}}), archive);
        CHECK_MSG(collapse(DOG, 1) == (std::vector<Place>{{86, 1, 1}, {86, 1, 2}, {86, 1, 3}, {87, 0, 0}}), archive);
        // (Nigel's own are his sheet's)
        CHECK_MSG(collapse(0, 0) == (std::vector<Place>{{0, 17, 1}, {0, 17, 2}, {0, 17, 3}, {0, 17, 4}}), archive);
        CHECK_MSG(collapse(0, 1) == (std::vector<Place>{{0, 18, 1}, {0, 18, 2}, {0, 18, 3}, {0, 18, 4}}), archive);
        std::printf("%s: %zu sprites, %zu animations; poses in their own sheet %ld, in a later one %ld, past the tables %ld\n",
                    archive.c_str(), read.size(), animations, own, others, outside);
    }
}

int main(int argc, char** argv)
{
    if (argc % 2 != 1)
    {
        std::printf("usage: sprite_frames_test [ARCHIVE.zip ROM.bin]...\n");
        return 2;
    }
    CheckOverrun();
    CheckCompressed();
    try
    {
        CheckGlobalPoses();
    }
    catch (const std::exception& e)
    {
        CHECK_MSG(false, std::string("ResolveGlobalPose: ") + e.what());
    }
    for (int i = 1; i < argc; i += 2)
    {
        try
        {
            CheckRelease(argv[i], argv[i + 1]);
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, std::string(argv[i + 1]) + ": " + e.what());
        }
    }
    std::printf("sprite_frames_test: %d checks, %d failed\n", check::passed + check::failed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
