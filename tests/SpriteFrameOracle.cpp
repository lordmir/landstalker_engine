// sprite_frame_oracle_test: a sprite's pose (src/SpriteFrame.h, and RoomEntities::OnTick, which runs it
// for a room's entities) against the game's UpdateSpriteFrame and UpdateFrames (spriteanimation.asm:3-415):
// the reference model's (scenario/ModelDriver.h) and, given the releases' ROMs, each ROM's own, found by
// its code and run on the 68000 interpreter (conditions/m68k/Cpu.h).
//
// - One sprite: random structs, every kind of action, the animation flags, IF_NO_ROTATE, IF_HURT, the
//   second bank, walking backwards, held poses and marks. sprite_frame::Update's outcome written into the
//   struct must be the whole $80 bytes the game leaves: nothing else may change. Each of the routine's
//   ways out must have been taken often. With a ROM, also with its hurt flicker mask (andi.b #$07)
//   changed to others: the engine's is the value it is given.
// - A room: 15 entities in a RoomEntities, over many frames as RoomSession runs them (FinishGameFrame),
//   their bodies changed at random between frames (what they did, the AI's writes to PrevAction and
//   AnimPhase, poses, parked slots, the list's end, hidden ones listed for RF_LAYOUT_DIRTY). The
//   engine keeps its own poses, marks and PrevAction from frame to frame; every frame the fields it
//   keeps must be the sprite table's.
// With a ROM, also: the flicker mask its code holds is the archive's (player_actions.yaml's
// sprite.hurt_flicker_mask).
//
// Usage: sprite_frame_oracle_test [--cases N] [ARCHIVE.zip ROM.bin]...
// Without an archive and ROM (ctest): against the reference model. The archives and ROMs are the user's,
// given as arguments. Exits 1 if a check fails.
#include "Check.h"
#include "RomRoutines.h"
#include "SpriteStruct.h"
#include "scenario/ModelDriver.h"

#include "ActionRules.h"
#include "AssetSource.h"
#include "RoomEntities.h"
#include "SpriteFrame.h"

#include <array>
#include <cstdio>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace
{
    using namespace sprite_struct;

    // The game's side
    class Game
    {
    public:
        virtual ~Game() = default;
        virtual void UpdateSpriteFrame(Table& table, int slot) = 0;
        virtual void UpdateFrames(Table& table) = 0;
    };

    class ModelGame : public Game
    {
    public:
        void UpdateSpriteFrame(Table& table, int slot) override
        {
            Run(table, [slot](lsgm::Ram& r) { scenario::UpdateSpriteFrame(r, static_cast<uint32_t>(slot) * STRUCT_SIZE); });
        }
        void UpdateFrames(Table& table) override
        {
            Run(table, [](lsgm::Ram& r) { scenario::UpdateFrames(r); });
        }

    private:
        lsgm::Ram ram;
        template <class Routine> void Run(Table& table, Routine routine)
        {
            std::copy(table.begin(), table.end(), ram.spr.begin());
            routine(ram);
            std::copy_n(ram.spr.begin(), table.size(), table.begin());
        }
    };

    // UpdateFrames and UpdateSpriteFrame in one ROM
    struct Routines
    {
        uint32_t update_frames = 0, update_sprite_frame = 0;
        uint32_t sprite1 = 0;   // Sprite1_X
        uint32_t mask_at = 0;   // UpdateSpriteFrame's andi.b #$07,d1: its immediate's byte
    };

    std::optional<Routines> Find(const std::vector<uint8_t>& rom, const std::string& name)
    {
        // UpdateFrames (:3-10): lea (Sprite1_X).l,a0; moveq #14,d7; move.b (a0),d0; bmi.s; cmpi.b #$7F,d0;
        // beq.s; movem.l d7-a0,-(sp); bsr.s UpdateSpriteFrame
        const std::vector<int> frames = {0x41, 0xF9, -1, -1, -1, -1, 0x7E, 0x0E, 0x10, 0x10, 0x6B, -1, 0x0C, 0x00, 0x00, 0x7F,
                                         0x67, -1, 0x48, 0xE7, 0x01, 0x80, 0x61, -1};
        // UpdateSpriteFrame (:32-41): move.w PrevAction(a0),d2; move.w QueuedAction(a0),d0; move.w
        // d0,PrevAction(a0); btst #IF_HURT,InteractFlags(a0); beq.s; move.b RenderFlags(a0),d1; andi.b
        // #mask,d1; bne.s; bchg #IF_NO_DRAW,InteractFlags(a0)
        const std::vector<int> sprite = {0x34, 0x28, 0x00, 0x2E, 0x30, 0x28, 0x00, 0x2C, 0x31, 0x40, 0x00, 0x2E, 0x08, 0x28,
                                         0x00, 0x01, 0x00, 0x0C, 0x67, -1,   0x12, 0x28, 0x00, 0x48, 0x02, 0x01, 0x00, -1,
                                         0x66, -1,   0x08, 0x68, 0x00, 0x06, 0x00, 0x0C};
        constexpr uint32_t MASK_OFFSET = 27;
        const auto at_frames = rom_routines::FindOnce(rom, frames, name, "UpdateFrames");
        const auto at_sprite = rom_routines::FindOnce(rom, sprite, name, "UpdateSpriteFrame");
        if (!at_frames || !at_sprite)
        {
            return std::nullopt;
        }
        const uint32_t called = *at_frames + 24 + static_cast<uint32_t>(static_cast<int8_t>(rom[*at_frames + 23]));
        if (called != *at_sprite)
        {
            std::printf("FAIL %s: UpdateFrames calls %s, not UpdateSpriteFrame\n", name.c_str(), m68k::Hex(called).c_str());
            return std::nullopt;
        }
        const uint32_t sprite1 = static_cast<uint32_t>(rom[*at_frames + 2] << 24 | rom[*at_frames + 3] << 16 | rom[*at_frames + 4] << 8 |
                                                       rom[*at_frames + 5]);
        return Routines{*at_frames, *at_sprite, sprite1, *at_sprite + MASK_OFFSET};
    }

    class RomGame : public Game
    {
    public:
        RomGame(const std::vector<uint8_t>& rom, const Routines& at_) : at(at_), program(rom), bus(rom), cpu(program, bus) {}
        void UpdateSpriteFrame(Table& table, int slot) override
        {
            Load(table);
            // (Whatever its callers leave in the data registers)
            for (int d = 0; d < 8; ++d)
            {
                cpu.d[d] = 0xA5A5A5A5u * static_cast<uint32_t>(d + 1);
            }
            cpu.a[0] = Base() + static_cast<uint32_t>(slot) * STRUCT_SIZE;
            rom_routines::Call(cpu, at.update_sprite_frame);
            Store(table);
        }
        void UpdateFrames(Table& table) override
        {
            Load(table);
            rom_routines::Call(cpu, at.update_frames);
            Store(table);
        }

    private:
        Routines at;
        m68k::Program program;
        rom_routines::Machine bus;
        m68k::Cpu cpu;

        uint32_t Base() const { return at.sprite1 - STRUCT_SIZE; } // Player_X
        void Load(const Table& table) { std::copy(table.begin(), table.end(), bus.ram.begin() + (Base() & 0xFFFF)); }
        void Store(Table& table) const { std::copy_n(bus.ram.begin() + (Base() & 0xFFFF), table.size(), table.begin()); }
    };

    // Which of the routine's ways a state takes (from the asm, for the coverage alone)
    std::string Way(const Table& t, uint32_t a)
    {
        const uint16_t action = Word(t, a + off::QueuedAction), previous = Word(t, a + off::PrevAction);
        const uint8_t flags = t[a + ANIM_FLAGS], ctrl = t[a + off::AnimCtrl];
        const bool changed = action != previous, kept = t[a + off::InteractFlags] & SpriteBody::IF_NO_ROTATE;
        const bool backwards = t[a + off::CombatFlags] & SpriteBody::CF_WALK_BACKWARDS;
        const bool bank = t[a + off::CombatFlags] & SpriteBody::CF_ALT_ANIM_BANK;
        const std::string tail = changed ? "" : ", no change";
        const auto idle = [&]() -> std::string {
            if (!(flags & 0x01))
            {
                return t[a + off::AnimPhase] > 0x3F ? "idle cycle, flip" : "idle cycle";
            }
            return kept ? "idle, kept" : "idle" + tail;
        };
        if ((ctrl & 0x7F) == 0)
        {
            return ctrl ? "held, marked" : "held";
        }
        if ((flags & 0x20) && (action & 0x2000))
        {
            return std::string(ctrl & 0x80 ? "damage over a reset" : "damage") + (flags & 0x04 ? " (after jumps)" : "") + tail;
        }
        if (ctrl & 0x80)
        {
            return std::string("reset") + (flags & 0x10 ? ", single" : "") + (bank ? ", bank" : "") + (flags & 0x02 ? ", dedicated" : "");
        }
        if ((action & 0xFF) == 0xFF)
        {
            if (kept || !changed)
            {
                return kept ? "pick-up, kept" : "pick-up" + tail;
            }
            return previous == 0xFFFF                 ? "pick-up from $FFFF"
                   : (previous & 0x07C0) == 0         ? "pick-up, idle"
                   : flags & 0x02                     ? "pick-up, second bank"
                                                      : "pick-up";
        }
        if (action == 0)
        {
            return idle();
        }
        if (kept)
        {
            return "kept";
        }
        if (action & 0x2000)
        {
            return "damage, no frames";
        }
        if (action & 0x0700)
        {
            return "attack " + std::to_string((action >> 8) & 7) + (flags & 0x40 ? " full" : "") + (backwards ? " backwards" : "") + tail;
        }
        if (action & 0x0030)
        {
            return flags & 0x04 ? std::string("jump") + (flags & 0x40 ? " full" : "") + (backwards ? " backwards" : "") + tail
                                : "jump as " + idle();
        }
        if (action & 0x000F)
        {
            return std::string("walk ") + (flags & 0x40 ? "8" : flags & 0x08 ? "2" : "4") + (backwards ? " backwards" : "") +
                   (bank && !(flags & 0x40) ? " bank" : "") + (t[a + off::AnimPhase] > 7 ? ", step" : "") +
                   ((action & 0xF) != (previous & 0xF) ? ", turned" : "");
        }
        return "nothing";
    }

    // One sprite, cases times: the whole struct after the frame. False at the first difference
    bool RunSprite(Game& game, uint8_t mask, int cases, uint32_t seed, const std::string& name, bool coverage)
    {
        Rng rng(seed);
        std::map<std::string, int> ways;
        int flickers = 0, steady = 0;
        for (int i = 0; i < cases; ++i)
        {
            Table before{};
            const int slot = 1 + static_cast<int>(rng() % SLOTS);
            const uint32_t a = static_cast<uint32_t>(slot) * STRUCT_SIZE;
            RandomStruct(before, a, rng);
            ++ways[Way(before, a)];
            if (before[a + off::InteractFlags] & SpriteBody::IF_HURT)
            {
                ++((before[a + off::RenderFlags] & mask) ? steady : flickers);
            }
            Table expected = before;
            game.UpdateSpriteFrame(expected, slot);
            sprite_frame::AnimatedSprite sprite = Read(before, a);
            sprite_frame::Update(sprite, mask);
            Table actual = before;
            Write(actual, a, sprite);
            if (actual != expected)
            {
                CHECK_MSG(false, name + " case " + std::to_string(i) + " (" + Way(before, a) + "): " + Show(before, a) + "\n    engine " +
                                     Show(actual, a) + "\n    game   " + Show(expected, a));
                return false;
            }
            CHECK(true);
        }
        if (!coverage)
        {
            return true;
        }
        // Every one Way names: held 2, a reset 8, damage 9, the pick-up 6, idle 5, kept and nothing 2,
        // attacks 56, jumps 12, walks 40
        constexpr std::size_t WAYS = 140;
        int least = cases;
        std::string rarest;
        for (const auto& [way, count] : ways)
        {
            if (count < least)
            {
                least = count;
                rarest = way;
            }
        }
        CHECK_MSG(ways.size() == WAYS, name + ": " + std::to_string(ways.size()) + " ways taken, not " + std::to_string(WAYS));
        CHECK_MSG(least >= cases / 50000, name + ": '" + rarest + "' taken " + std::to_string(least) + " times");
        CHECK_MSG(flickers > cases / 100 && steady > cases / 100, name + ": hurt ones flickering and not");
        return true;
    }

    // A RoomEntities of 15 entities, whose sprite has any pose the frames give
    std::unique_ptr<RoomEntities> MakeEntities(RoomGraphics& room, std::shared_ptr<const ActionRules> actions)
    {
        constexpr uint16_t TYPE = 1;
        constexpr uint8_t SPRITE = 1;
        auto types = std::make_shared<EntityTypes>();
        (*types)[TYPE] = EntityType{"Sprite", SPRITE, {}, {}, 0, {}, {}};
        auto rules = std::make_shared<EntitySpawnRules>();
        rules->first_item_type = 0xC0;
        rules->item_sprite = 2;
        rules->item_limit_exempt_room = 0xFFFF;
        rules->wide_min_size = 0x40;
        rules->speeds = {0, 1, 2, 4, 8, 0, 0, 0};
        auto sheet = std::make_shared<SpriteSheet>();
        sheet->frame_width = sheet->frame_height = 16;
        sheet->origin_x = sheet->origin_y = 8;
        sheet->frames = {std::vector<uint8_t>(256, 1)};
        sheet->animations.assign(0x12, std::vector<uint16_t>(8, 0));
        BehaviourProgram::Commands commands;
        commands[0] = BehaviourProgram::Command{"Pause", 2, 0};
        RoomEntities::Data data;
        data.behaviours = std::make_shared<BehaviourData>(BehaviourData{BehaviourProgram({2}, {0, 40}, commands), {}, {}});
        data.types = types;
        data.rules = rules;
        data.sheets = [sheet](uint8_t id) { return id == SPRITE ? sheet : nullptr; };
        data.actions = std::move(actions);
        room.info.index = room.info.original = 100;
        room.map.heightmap_width = room.map.heightmap_height = 20;
        room.map.heightmap.assign(400, 0);
        for (int i = 0; i < SLOTS; ++i)
        {
            RoomEntity entity;
            entity.type = TYPE;
            entity.position = EntityPosition{16, 16, 8, 8, 0, Facing::NORTH_EAST};
            entity.speed = 1;
            entity.no_pickup = true;
            room.entities.push_back(entity);
        }
        auto entities = std::make_unique<RoomEntities>(std::move(data));
        entities->Spawn(room, nullptr);
        entities->ApplyFlagTables(room, nullptr);
        entities->Place(room);
        return entities;
    }

    // The body of a struct, as far as Sync and OnTick read it
    SpriteBody MakeBody(const Table& t, uint32_t a)
    {
        SpriteBody body;
        body.parked = t[a] == PARKED_X ? SpriteBody::Parked::X : SpriteBody::Parked::NO;
        body.list_end = t[a] == END_X;
        body.centre_x = body.centre_y = 16 * 16 + 8;
        body.action = Word(t, a + off::QueuedAction);
        body.prev_action = Word(t, a + off::PrevAction);
        body.speed = t[a + off::Speed];
        body.facing = t[a + off::RotationAndSize] & SpriteBody::FACING_MASK;
        body.interact = t[a + off::InteractFlags];
        body.combat_flags = t[a + off::CombatFlags];
        body.state_flags = t[a + off::StateFlags];
        body.anim_ctrl = static_cast<uint8_t>(t[a + off::AnimCtrl] & ~AC_FRAME_DIRTY);
        body.anim_phase = t[a + off::AnimPhase];
        body.hit_effect = t[a + off::RenderFlags] & SpriteBody::RF_HIT_EFFECT;
        body.layout_dirty = t[a + off::RenderFlags] & RF_LAYOUT_DIRTY;
        return body;
    }

    // The room over frames, the table kept by the game
    void RunRoom(Game& game, std::shared_ptr<const ActionRules> actions, int frames, uint32_t seed, const std::string& name)
    {
        Rng rng(seed);
        RoomGraphics room;
        const auto entities = MakeEntities(room, std::move(actions));
        CHECK_EQ(entities->GetEntities().size(), static_cast<std::size_t>(SLOTS));
        if (entities->GetEntities().size() != SLOTS)
        {
            return;
        }
        Table table{};
        for (int slot = 1; slot <= SLOTS; ++slot)
        {
            const uint32_t a = static_cast<uint32_t>(slot) * STRUCT_SIZE;
            const std::size_t index = static_cast<std::size_t>(slot - 1);
            RandomStruct(table, a, rng);
            table[a] = 16;
            table[a + off::AnimCtrl] = 1;
            table[a + off::StateFlags] = 0;
            entities->SetAnimationFlags(index, table[a + ANIM_FLAGS]);
            entities->SetAiPose(index, Read(table, a).pose);
        }
        int marks_kept = 0, ended = 0, parked = 0, unchanged = 0;
        for (int frame = 0; frame < frames; ++frame)
        {
            // What the frame's scripts and AI did
            int end = SLOTS + 1;
            std::array<bool, SLOTS> reset{};
            for (int slot = 1; slot <= SLOTS; ++slot)
            {
                const uint32_t a = static_cast<uint32_t>(slot) * STRUCT_SIZE;
                const std::size_t index = static_cast<std::size_t>(slot - 1);
                if (OneIn(rng, 30))
                {
                    table[a] = OneIn(rng, 3) ? PARKED_X : OneIn(rng, 8) ? END_X : uint8_t{16};
                }
                if (table[a] == END_X && end > slot)
                {
                    end = slot;
                }
                if (OneIn(rng, 5))
                {
                    SetWord(table, a + off::QueuedAction, RandomAction(rng));
                }
                if (OneIn(rng, 25)) // An AI's
                {
                    SetWord(table, a + off::PrevAction, RandomPrevious(rng, Word(table, a + off::QueuedAction)));
                }
                if (OneIn(rng, 25))
                {
                    table[a + off::AnimPhase] = Byte(rng);
                }
                if (OneIn(rng, 20))
                {
                    table[a + off::RotationAndSize] = static_cast<uint8_t>(rng() & 0xC0);
                }
                if (OneIn(rng, 40))
                {
                    Table other{};
                    RandomStruct(other, a, rng);
                    for (const uint32_t field : {off::Speed, off::InteractFlags, off::CombatFlags, off::RenderFlags})
                    {
                        table[a + field] = other[a + field];
                    }
                    table[a + off::StateFlags] = OneIn(rng, 3) ? SpriteBody::SF_HIDDEN : uint8_t{0};
                    table[a + off::AnimCtrl] = static_cast<uint8_t>((table[a + off::AnimCtrl] & AC_FRAME_DIRTY) | (OneIn(rng, 6) ? 0 : 1));
                }
                if (OneIn(rng, 60))
                {
                    table[a + ANIM_FLAGS] = RandomFlags(rng);
                    entities->SetAnimationFlags(index, table[a + ANIM_FLAGS]);
                }
                if (OneIn(rng, 60))
                {
                    const SpritePose pose{rng() % 0x12, rng() % 8, OneIn(rng, 2)};
                    WritePose(table, a, pose);
                    entities->SetAiPose(index, pose);
                }
                if (table[a] != PARKED_X && OneIn(rng, 30)) // A turn's AC_FRAME_DIRTY
                {
                    table[a + off::AnimCtrl] |= AC_FRAME_DIRTY;
                    reset[index] = true;
                }
            }
            const Table before = table;
            game.UpdateFrames(table);

            // The engine's frame, as RoomSession runs it
            SpriteList bodies(1);
            std::vector<uint16_t> previous(1);
            for (int slot = 1; slot <= SLOTS; ++slot)
            {
                bodies.push_back(MakeBody(before, static_cast<uint32_t>(slot) * STRUCT_SIZE));
                SpriteBody& body = bodies.back();
                entities->Sync(static_cast<std::size_t>(slot - 1), body, room.map, reset[static_cast<std::size_t>(slot - 1)]);
                previous.push_back(body.prev_action);
                if (body.parked == SpriteBody::Parked::NO)
                {
                    body.prev_action = body.action;
                }
            }
            const bool changed = entities->OnTick(bodies, &previous);

            bool any = false, same = true;
            for (int slot = 1; slot <= SLOTS; ++slot)
            {
                const uint32_t a = static_cast<uint32_t>(slot) * STRUCT_SIZE;
                const RoomEntities::Entity& entity = entities->GetEntities()[static_cast<std::size_t>(slot - 1)];
                const SpriteBody& body = bodies[static_cast<std::size_t>(slot)];
                Table actual = before;
                WritePose(actual, a, entity.pose);
                actual[a + off::AnimPhase] = body.anim_phase;
                actual[a + off::InteractFlags] = body.interact;
                // (A slot behind the list's end: RoomSession takes its action into PrevAction too)
                if (slot < end)
                {
                    SetWord(actual, a + off::PrevAction, body.prev_action);
                }
                SetBit(actual[a + off::AnimCtrl], AC_FRAME_DIRTY, entity.tiles_reload || entity.frame_dirty);
                const bool equal = std::equal(actual.begin() + a, actual.begin() + a + STRUCT_SIZE, table.begin() + a) &&
                                   entity.no_draw == ((table[a + off::InteractFlags] & SpriteBody::IF_NO_DRAW) != 0) &&
                                   (table[a] == PARKED_X || slot >= end ||
                                    (entity.phase == table[a + off::AnimPhase] && entity.previous_action == Word(table, a + off::PrevAction)));
                CHECK_MSG(equal, equal ? std::string()
                                       : name + " frame " + std::to_string(frame) + " slot " + std::to_string(slot) + " (" + Way(before, a) +
                                             "): " + Show(before, a) + "\n    engine " + Show(actual, a) + "\n    game   " + Show(table, a));
                same = same && equal;
                for (const uint32_t field : {off::AnimationIndex, off::AnimationFrame})
                {
                    any = any || Word(before, a + field) != Word(table, a + field);
                }
                any = any || ((before[a + off::TileSource] ^ table[a + off::TileSource]) & TS_HFLIP);
                // LoadSprites, after it: the marks clear to the list's end, but a hidden one's that
                // RF_LAYOUT_DIRTY lists
                const bool keeps = (table[a + off::RenderFlags] & RF_LAYOUT_DIRTY) && (table[a + off::StateFlags] & SpriteBody::SF_HIDDEN);
                if (slot < end)
                {
                    marks_kept += keeps && (table[a + off::AnimCtrl] & AC_FRAME_DIRTY);
                    parked += table[a] == PARKED_X;
                    if (!keeps)
                    {
                        table[a + off::AnimCtrl] &= static_cast<uint8_t>(~AC_FRAME_DIRTY);
                    }
                    const bool mark = entity.frame_dirty == ((table[a + off::AnimCtrl] & AC_FRAME_DIRTY) != 0);
                    CHECK_MSG(mark, mark ? std::string()
                                         : name + " frame " + std::to_string(frame) + " slot " + std::to_string(slot) +
                                               ": its mark after LoadSprites");
                }
            }
            ended += end <= SLOTS;
            unchanged += !any;
            CHECK_MSG(changed == any, name + " frame " + std::to_string(frame) + ": OnTick says " + (changed ? "a" : "no") + " pose changed");
            if (!same || changed != any)
            {
                return;
            }
            entities->ReloadSpriteTiles({}, {}, static_cast<std::size_t>(end - 1));
        }
        CHECK_MSG(marks_kept > 20 && ended > 20 && parked > 20 && unchanged > 0,
                  name + ": " + std::to_string(marks_kept) + " marks kept, " + std::to_string(ended) + " frames with an end, " +
                      std::to_string(parked) + " slots parked, " + std::to_string(unchanged) + " frames without a change");
    }

    std::shared_ptr<const ActionRules> MakeActions(uint8_t mask)
    {
        auto actions = std::make_shared<ActionRules>();
        actions->sprite.hurt_flicker_mask = mask;
        return actions;
    }

    constexpr int ROOM_FRAMES = 20000;

    void CheckRelease(const std::string& archive, const std::string& rom_path, int cases)
    {
        std::vector<uint8_t> rom = rom_routines::ReadFile(rom_path);
        const auto at = Find(rom, rom_path);
        CHECK_MSG(at.has_value(), rom_path + ": UpdateFrames and UpdateSpriteFrame are found");
        if (!at)
        {
            return;
        }
        const auto source = OpenAssetSource(archive);
        const auto actions = std::shared_ptr<const ActionRules>(source, &source->GetActionRules());
        const uint8_t mask = actions->sprite.hurt_flicker_mask;
        CHECK_MSG(mask == rom[at->mask_at], archive + ": sprite.hurt_flicker_mask is the ROM's");
        {
            RomGame game(rom, *at);
            if (RunSprite(game, mask, cases, 0x5EED, rom_path, true))
            {
                RunRoom(game, actions, ROOM_FRAMES, 0xF0F0, rom_path + " room");
            }
        }
        // The mask is a value: the same code with others
        for (const uint8_t other : {uint8_t{0x00}, uint8_t{0x01}, uint8_t{0x06}, uint8_t{0xFF}})
        {
            rom[at->mask_at] = other;
            RomGame game(rom, *at);
            RunSprite(game, other, cases / 20, 0xB0B0u + other, rom_path + " with the mask " + m68k::Hex(other), false);
            if ((other & ~SpriteBody::RF_HIT_EFFECT) == 0) // (A body keeps RenderFlags' hit effect bits)
            {
                RunRoom(game, MakeActions(other), ROOM_FRAMES / 4, 0x1F1Fu + other, rom_path + " room with the mask " + m68k::Hex(other));
            }
        }
    }
}

int main(int argc, char** argv)
{
    int cases = 1000000;
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--cases" && i + 1 < argc)
        {
            cases = std::stoi(argv[++i]);
        }
        else
        {
            args.push_back(arg);
        }
    }
    if (args.size() % 2 != 0)
    {
        std::printf("usage: sprite_frame_oracle_test [--cases N] [ARCHIVE.zip ROM.bin]...\n");
        return 2;
    }
    {
        ModelGame model;
        if (RunSprite(model, STOCK_MASK, cases, 0x5EED, "(model)", true))
        {
            RunRoom(model, MakeActions(STOCK_MASK), ROOM_FRAMES, 0xF0F0, "(model) room");
            // Without the action rules, the hit effect bits themselves
            RunRoom(model, nullptr, ROOM_FRAMES / 4, 0xABCD, "(model) room without rules");
        }
    }
    for (std::size_t i = 0; i < args.size(); i += 2)
    {
        try
        {
            CheckRelease(args[i], args[i + 1], cases);
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, args[i + 1] + ": " + e.what());
        }
    }
    std::printf("sprite_frame_oracle_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
