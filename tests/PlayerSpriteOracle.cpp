// player_sprite_oracle_test: the player's sprite as each frame poses it (Player::Animate) and as a room's
// load leaves it (GameRules::InitPlayerForRoomLook, Player::Arrive), in their own graphic and in a
// form's, against the game's UpdatePlayerSprite (playeranim.asm:8, all of it) and InitPlayerForRoom
// (mapload.asm:351-434, CheckPocketsTransform with it).
//
// - Frames: a Player in a room over many frames, its struct changed at random between them (what they
//   did, the appearance, the hit's flags, poses, marks); the player keeps their own pose, phase and
//   PrevAction from frame to frame. Every frame the whole $80 bytes of Player_X must be what the game
//   leaves.
// - Room loads: a random struct, room, flag and locks; InitPlayerForRoom, then UpdatePlayerSprite, as
//   LoadRoom_0 runs them (mapload.asm:165, :175). The appearance, the pose, IF_NO_DRAW, the locks, the
//   flag and whether the player's palette is loaded must be the game's.
// With a ROM, also: the own graphic its code compares is the archive's (player_actions.yaml's
// sprite.own_graphic), and is the value the engine is given (the frames again with others in its place).
//
// Usage: player_sprite_oracle_test [--cases N] [ARCHIVE.zip ROM.bin]...
// Without an archive and ROM (ctest): the forms' frames against the reference model's UpdateSpriteFrame.
// The archives and ROMs are the user's, given as arguments. Exits 1 if a check fails.
#include "Check.h"
#include "PlaybackFixture.h"
#include "RomRoutines.h"
#include "SpriteStruct.h"

#include "ActionRules.h"
#include "AssetSource.h"
#include "Player.h"
#include "combat/PlayerDamage.h"
#include "state/GameRules.h"
#include "state/GameState.h"

#include <algorithm>
#include <cstdio>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace
{
    using namespace sprite_struct;

    constexpr uint32_t SPRITE_GRAPHIC = 0x0B, SPRITE_TYPE = 0x3B;
    constexpr uint8_t FLAGS = SpriteBody::IF_NO_ROTATE | SpriteBody::IF_HURT | SpriteBody::IF_NO_DRAW;
    constexpr uint8_t NIGEL = 0x00, POCKETS = 0x41, DOG = 0x4D;
    constexpr uint8_t CARRY_HOLD = 0x18;

    // What the routines read and write besides the struct
    struct Globals
    {
        uint8_t speed = 0;       // g_PlayerSpeed's low byte
        uint8_t carry_phase = 0; // g_CarryPhase
        uint16_t room = 0;       // g_CurrentRoom
        bool pockets = false;    // FLAG_PLAYER_IS_POCKETS
        uint8_t locks = 0;       // g_LockPlayerActions
        bool palette = false;    // LoadPlayerPalette has run
    };

    class Game
    {
    public:
        virtual ~Game() = default;
        virtual void UpdatePlayerSprite(Table& table, Globals& globals) = 0;
        virtual void InitPlayerForRoom(Table&, Globals&) {}
    };

    class ModelGame : public Game // (The forms only: it has no animator of the player's own)
    {
    public:
        void UpdatePlayerSprite(Table& table, Globals&) override
        {
            std::copy(table.begin(), table.end(), ram.spr.begin());
            scenario::UpdateSpriteFrame(ram, 0);
            std::copy_n(ram.spr.begin(), table.size(), table.begin());
        }

    private:
        lsgm::Ram ram;
    };

    // The routines and RAM in one ROM
    struct Routines
    {
        uint32_t update = 0, init = 0, palette = 0;
        uint32_t own_at = 0; // cmpi.b #SpriteB_Nigel: its immediate's byte
        uint32_t player = 0, carry_phase = 0, speed = 0, room = 0, flags = 0, locks = 0;
        uint8_t flag_bit = 0;
    };

    uint32_t Long(const std::vector<uint8_t>& rom, uint32_t at)
    {
        return static_cast<uint32_t>(rom[at] << 24 | rom[at + 1] << 16 | rom[at + 2] << 8 | rom[at + 3]);
    }
    uint32_t Branch(const std::vector<uint8_t>& rom, uint32_t at) // bsr.w's target
    {
        return at + 2 + static_cast<uint32_t>(static_cast<int16_t>(rom[at + 2] << 8 | rom[at + 3]));
    }

    std::optional<Routines> Find(const std::vector<uint8_t>& rom, const std::string& name)
    {
        // UpdatePlayerSprite: lea (Player_X).l,a0; cmpi.b #own,SpriteGraphic(a0); beq.s; jsr
        // j_UpdateSpriteFrame; rts
        const std::vector<int> update = {0x41, 0xF9, -1,   -1,   -1,   -1, 0x0C, 0x28, 0x00, -1,   0x00,
                                         0x0B, 0x67, 0x08, 0x4E, 0xB9, -1, -1,   -1,   -1,   0x4E, 0x75};
        // PlayerMove: cmpi.b #$18,(g_CarryPhase).l; bcc.s; move.w #$10,AnimationIndex(a0); move.b
        // AnimPhase(a0),d0; move.b d0,d1; move.b (g_PlayerSpeed+1).l,d7
        const std::vector<int> walk = {0x0C, 0x39, 0x00, CARRY_HOLD, -1, -1, -1,   -1,   0x64, 0x06, 0x31, 0x7C, 0x00, 0x10, 0x00,
                                       0x24, 0x10, 0x28, 0x00,       -1, 0x12, 0x00, 0x1E, 0x39, -1,   -1,   -1,   -1};
        // InitPlayerForRoom: bsr.w CheckPocketsTransform; clr.b (g_CarryPhase).l; clr.w
        // (g_CarriedEntity).l; clr.b; clr.b; lea (Player_X).l,a1; move.w #ACT_PICKUP_MASK,d1
        const std::vector<int> init = {0x61, 0x00, -1, -1, 0x42, 0x39, -1,   -1,   -1, -1, 0x42, 0x79, -1,   -1,   -1,   -1,
                                       0x42, 0x39, -1, -1, -1,   -1,   0x42, 0x39, -1, -1, -1,   -1,   0x43, 0xF9, -1,   -1,
                                       -1,   -1,   0x32, 0x3C, 0x00, 0xC0};
        const auto at_update = rom_routines::FindOnce(rom, update, name, "UpdatePlayerSprite");
        const auto at_walk = rom_routines::FindOnce(rom, walk, name, "PlayerMove");
        const auto at_init = rom_routines::FindOnce(rom, init, name, "InitPlayerForRoom");
        if (!at_update || !at_walk || !at_init)
        {
            return std::nullopt;
        }
        // CheckPocketsTransform: btst #n,(g_Flags+3).l; beq.s; lea; move.w (g_CurrentRoom).l,d0; ...
        // _revertForm's andi.b #n,(g_LockPlayerActions).l; bsr.w LoadPlayerPalette; rts
        const uint32_t pockets = Branch(rom, *at_init);
        const auto is = [&rom](uint32_t at, uint8_t high, uint8_t low) { return rom[at] == high && rom[at + 1] == low; };
        if (!is(pockets, 0x08, 0x39) || !is(pockets + 14, 0x30, 0x39) || !is(pockets + 72, 0x02, 0x39) || !is(pockets + 80, 0x61, 0x00) ||
            !is(pockets + 84, 0x4E, 0x75))
        {
            std::printf("FAIL %s: CheckPocketsTransform isn't the one known\n", name.c_str());
            return std::nullopt;
        }
        Routines r;
        r.update = *at_update;
        r.own_at = *at_update + 9;
        r.player = Long(rom, *at_update + 2);
        r.carry_phase = Long(rom, *at_walk + 4);
        r.speed = Long(rom, *at_walk + 24);
        r.init = *at_init;
        r.flag_bit = rom[pockets + 3];
        r.flags = Long(rom, pockets + 4);
        r.room = Long(rom, pockets + 16);
        r.locks = Long(rom, pockets + 76);
        r.palette = Branch(rom, pockets + 80);
        return r;
    }

    class RomGame : public Game
    {
    public:
        RomGame(const std::vector<uint8_t>& rom, const Routines& at_) : at(at_), program(rom), bus(rom), cpu(program, bus) {}
        void UpdatePlayerSprite(Table& table, Globals& globals) override { Run(at.update, table, globals); }
        void InitPlayerForRoom(Table& table, Globals& globals) override { Run(at.init, table, globals); }

    private:
        Routines at;
        m68k::Program program;
        rom_routines::Machine bus;
        m68k::Cpu cpu;

        uint8_t& Ram(uint32_t address) { return bus.ram[address & 0xFFFF]; }
        void Run(uint32_t routine, Table& table, Globals& globals)
        {
            constexpr uint32_t RETURN_SENTINEL = 0xF00000;
            constexpr int MAX_STEPS = 10000;
            std::copy(table.begin(), table.end(), bus.ram.begin() + (at.player & 0xFFFF));
            Ram(at.speed) = globals.speed;
            Ram(at.carry_phase) = globals.carry_phase;
            Ram(at.room) = static_cast<uint8_t>(globals.room >> 8);
            Ram(at.room + 1) = static_cast<uint8_t>(globals.room);
            SetBit(Ram(at.flags), static_cast<uint8_t>(1 << at.flag_bit), globals.pockets);
            Ram(at.locks) = globals.locks;
            for (int d = 0; d < 8; ++d)
            {
                cpu.d[d] = 0xA5A5A5A5u * static_cast<uint32_t>(d + 1);
            }
            cpu.a[7] = 0xFFFE00;
            cpu.Push(RETURN_SENTINEL, 4);
            cpu.pc = routine;
            for (int steps = 0; cpu.pc != RETURN_SENTINEL; ++steps)
            {
                if (cpu.pc == at.palette) // (Returned from at once: its colours are the palette tests')
                {
                    globals.palette = true;
                    cpu.pc = bus.Read(cpu.a[7], 4);
                    cpu.a[7] += 4;
                    continue;
                }
                cpu.Step();
                if (steps > MAX_STEPS)
                {
                    throw std::runtime_error("no return from " + m68k::Hex(routine));
                }
            }
            std::copy_n(bus.ram.begin() + (at.player & 0xFFFF), table.size(), table.begin());
            globals.carry_phase = Ram(at.carry_phase);
            globals.pockets = (Ram(at.flags) >> at.flag_bit) & 1;
            globals.locks = Ram(at.locks);
        }
    };

    // What the engine's player is made by
    struct Rules
    {
        PhysicsRules physics;
        InputPlaybackRules playback = MakeInputPlayback();
        uint8_t own = NIGEL, mask = STOCK_MASK, hold = CARRY_HOLD;
        PlayerAnimation::AttackPose attack{14, 15, {0, 1, 2, 3}};
        std::size_t damage_away = 17, damage_towards = 18;
    };

    PhysicsRules MakePhysics()
    {
        PhysicsRules physics;
        physics.player_size = 8;
        physics.player_height = 31;
        physics.player_tile_source = 0x439E;
        physics.fall_steps = {1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 6, 7, 8};
        physics.flat_top_sprite = 28;
        physics.non_hostile_test_blocks_permanent = true;
        physics.overlapping_player_moves = PhysicsRules::OverlappingMoves::TEST_NON_HOSTILE;
        return physics;
    }

    RoomGraphics MakeRoom()
    {
        RoomGraphics room;
        room.info.index = room.info.original = 1;
        room.map.heightmap_width = room.map.heightmap_height = 9;
        room.map.heightmap.assign(81, 0);
        return room;
    }

    Player MakePlayer(const Rules& rules, const RoomGraphics& room)
    {
        Player player(rules.physics, rules.playback);
        player.SetSpriteRules(rules.own, rules.mask);
        player.SetAttackPose(rules.attack);
        player.SetDamagePose(rules.damage_away, rules.damage_towards);
        player.Enter(room, EntityPosition{16, 16, 8, 8, 0, Facing::SOUTH_EAST});
        return player;
    }

    uint8_t RandomGraphic(Rng& rng, uint8_t own, bool forms_only)
    {
        constexpr uint8_t FORMS[] = {POCKETS, DOG, 0x0E};
        if (!forms_only && OneIn(rng, 2))
        {
            return own;
        }
        const uint8_t form = OneIn(rng, 4) ? Byte(rng) : Pick(rng, FORMS);
        return form == own ? static_cast<uint8_t>(own + 1) : form;
    }

    // A struct the player may have: at random but for what the engine keeps as fixed
    void RandomPlayer(Table& t, Rng& rng, uint8_t own, bool forms_only)
    {
        RandomStruct(t, 0, rng);
        t[off::InteractFlags] &= FLAGS;
        t[off::RenderFlags] &= RF_LAYOUT_DIRTY | SpriteBody::RF_HIT_EFFECT;
        t[SPRITE_GRAPHIC] = RandomGraphic(rng, own, forms_only);
    }

    PlayerLook LookOf(const Table& t)
    {
        return PlayerLook{t[off::AnimCtrl], t[SPRITE_GRAPHIC], t[SPRITE_TYPE], t[ANIM_FLAGS]};
    }

    SpritePose PoseOf(const Table& t) { return Read(t, 0).pose; }

    // The struct into the player (RoomSession's SyncPlayerCombat, and the rest as the scripts write it)
    void Put(const Table& t, const Globals& globals, const Rules& rules, Player& player)
    {
        player.SetLook(LookOf(t));
        const uint8_t interact = t[off::InteractFlags];
        player.SetCombatFlags((interact & SpriteBody::IF_HURT) != 0, (interact & SpriteBody::IF_NO_ROTATE) != 0,
                              (interact & SpriteBody::IF_NO_DRAW) != 0, t[off::RenderFlags] & SpriteBody::RF_HIT_EFFECT);
        player.Action() = Word(t, off::QueuedAction);
        player.SetFacing(static_cast<Facing>(t[off::RotationAndSize] >> 6));
        player.SetCarryPhase(globals.carry_phase, rules.hold);
        SpriteBody& body = player.GetSprites()[0];
        body.combat_flags = t[off::CombatFlags];
        body.speed = t[off::Speed];
        body.layout_dirty = t[off::RenderFlags] & RF_LAYOUT_DIRTY;
    }

    // What the player's code writes of the struct
    void Take(Table& t, const Player& player)
    {
        const SpriteBody& body = player.GetSprites()[0];
        const PlayerLook& look = player.GetLook();
        WritePose(t, 0, player.GetPose());
        t[off::AnimPhase] = player.GetAnimation().GetPhase();
        SetWord(t, off::PrevAction, player.GetAnimation().GetPreviousAction());
        t[off::AnimCtrl] = look.anim_ctrl;
        t[SPRITE_GRAPHIC] = look.graphic;
        t[SPRITE_TYPE] = look.sprite_type;
        t[ANIM_FLAGS] = look.anim_flags;
        t[off::InteractFlags] = body.interact;
        SetBit(t[off::RenderFlags], RF_LAYOUT_DIRTY, body.layout_dirty);
    }

    void RunFrames(Game& game, const Rules& rules, int frames, uint32_t seed, const std::string& name, bool forms_only)
    {
        Rng rng(seed);
        const RoomGraphics room = MakeRoom();
        Player player = MakePlayer(rules, room);
        Joypad pad;
        pad.right = pad.down = true;
        player.OnTick(pad); // (g_PlayerSpeed as a walk leaves it)
        Table table{};
        RandomPlayer(table, rng, rules.own, forms_only);
        int own = 0, forms = 0, own_marks = 0, form_marks = 0, flickers = 0, frozen = 0;
        for (int frame = 0; frame < frames; ++frame)
        {
            // What the frame's code did
            if (OneIn(rng, 5))
            {
                SetWord(table, off::QueuedAction, RandomAction(rng));
            }
            if (OneIn(rng, 20))
            {
                table[off::RotationAndSize] = static_cast<uint8_t>(rng() & 0xC0);
            }
            if (OneIn(rng, 40))
            {
                Table other{};
                RandomPlayer(other, rng, rules.own, forms_only);
                for (const uint32_t field : {off::Speed, off::InteractFlags, off::CombatFlags, off::RenderFlags})
                {
                    table[field] = other[field];
                }
            }
            if (OneIn(rng, 60))
            {
                table[off::AnimCtrl] = static_cast<uint8_t>(rng() & 0x81);
                table[SPRITE_GRAPHIC] = RandomGraphic(rng, rules.own, forms_only);
                table[SPRITE_TYPE] = Byte(rng);
                table[ANIM_FLAGS] = RandomFlags(rng);
            }
            if (OneIn(rng, 2)) // LoadSprites
            {
                SetBit(table[off::AnimCtrl], AC_FRAME_DIRTY, false);
                SetBit(table[off::RenderFlags], RF_LAYOUT_DIRTY, false);
            }
            const bool pose = frame == 0 || OneIn(rng, 60), phase = frame == 0 || OneIn(rng, 30);
            if (pose)
            {
                WritePose(table, 0, SpritePose{rng() % 0x12, rng() % 8, OneIn(rng, 2)});
                player.SetPose(PoseOf(table));
            }
            if (phase)
            {
                table[off::AnimPhase] = OneIn(rng, 2) ? static_cast<uint8_t>(rng() % 0x48) : Byte(rng);
                player.SetAnimPhase(table[off::AnimPhase]);
            }
            SetWord(table, off::PrevAction, player.GetAnimation().GetPreviousAction());
            Globals globals;
            globals.speed = static_cast<uint8_t>(player.GetState().speed);
            globals.carry_phase = static_cast<uint8_t>(rng() % 0x30);
            Put(table, globals, rules, player);
            const Table before = table;
            game.UpdatePlayerSprite(table, globals);
            player.Animate();
            Table actual = before;
            Take(actual, player);
            const bool is_own = before[SPRITE_GRAPHIC] == rules.own;
            const bool marked = !(before[off::AnimCtrl] & AC_FRAME_DIRTY) && (table[off::AnimCtrl] & AC_FRAME_DIRTY);
            ++(is_own ? own : forms);
            own_marks += is_own && marked;
            form_marks += !is_own && marked;
            flickers += ((before[off::InteractFlags] ^ table[off::InteractFlags]) & SpriteBody::IF_NO_DRAW) != 0;
            frozen += is_own && (before[off::InteractFlags] & SpriteBody::IF_NO_ROTATE) != 0;
            const bool same = actual == table;
            CHECK_MSG(same, same ? std::string()
                                 : name + " frame " + std::to_string(frame) + " graphic " + m68k::Hex(before[SPRITE_GRAPHIC]) + ": " +
                                       Show(before, 0) + "\n    engine " + Show(actual, 0) + "\n    game   " + Show(table, 0));
            if (!same)
            {
                return;
            }
        }
        const int least = frames / 200;
        CHECK_MSG(forms > least && form_marks > least && flickers > least, name + ": forms, their marks and flickers seen");
        CHECK_MSG(forms_only || (own > least && own_marks > least && frozen > least), name + ": the own graphic, its marks and a hit's freeze seen");
    }

    void RunRoomLoads(Game& game, const Rules& rules, const std::shared_ptr<const GameStateRules>& state_rules, int cases, uint32_t seed,
                      const std::string& name)
    {
        Rng rng(seed);
        const RoomGraphics room = MakeRoom();
        const GameStateRules::PocketsRule& pockets = state_rules->pockets;
        int reverted = 0, transformed = 0, others = 0;
        for (int i = 0; i < cases; ++i)
        {
            Table table{};
            RandomPlayer(table, rng, rules.own, false);
            Globals globals;
            globals.carry_phase = static_cast<uint8_t>(rng() % 0x30);
            globals.room = OneIn(rng, 3) ? pockets.revert_rooms[rng() % pockets.revert_rooms.size()] : static_cast<uint16_t>(rng() % 816);
            globals.pockets = !OneIn(rng, 3);
            globals.locks = static_cast<uint8_t>(rng() & 7);

            GameState state(state_rules, [](uint16_t) -> uint8_t { return 9; });
            Player player = MakePlayer(rules, room);
            globals.speed = static_cast<uint8_t>(player.GetState().speed);
            player.SetPose(PoseOf(table));
            player.SetAnimPhase(table[off::AnimPhase]);
            SetWord(table, off::PrevAction, player.GetAnimation().GetPreviousAction());
            if (globals.pockets)
            {
                state.flags.Set(pockets.flag);
            }
            state.transient.look = LookOf(table);
            state.transient.pickup_locked = globals.locks & 1;
            state.transient.attack_locked = globals.locks & 2;
            state.transient.menu_locked = globals.locks & 4;
            const Table before = table;
            const Globals start = globals;
            game.InitPlayerForRoom(table, globals);
            game.UpdatePlayerSprite(table, globals);

            const bool palette = GameRules::InitPlayerForRoomLook(state, start.room);
            Put(before, start, rules, player);
            player.SetLook(state.transient.look);
            player.SetCarryPhase(0, rules.hold); // (PlayerActions::OnRoomLoad)
            FloorEvent event;
            event.kind = FloorEvent::Kind::WARP_PAD;
            player.Arrive(room, event);
            // The rest of the reset is RoomSession's and the player's place: the fields above alone
            Table actual = table;
            Take(actual, player);
            const uint8_t locks = static_cast<uint8_t>((state.transient.pickup_locked ? 1 : 0) | (state.transient.attack_locked ? 2 : 0) |
                                                       (state.transient.menu_locked ? 4 : 0));
            const bool same = actual == table && palette == globals.palette && locks == globals.locks &&
                              state.flags.IsSet(pockets.flag) == globals.pockets;
            CHECK_MSG(same, same ? std::string()
                                 : name + " room load " + std::to_string(i) + " room " + std::to_string(start.room) + " pockets " +
                                       std::to_string(start.pockets) + " locks " + std::to_string(start.locks) + ": " + Show(before, 0) +
                                       "\n    engine " + Show(actual, 0) + "\n    game   " + Show(table, 0));
            if (!same)
            {
                return;
            }
            ++(!start.pockets ? others : globals.pockets ? transformed : reverted);
        }
        CHECK_MSG(reverted > cases / 20 && transformed > cases / 20 && others > cases / 20, name + ": room loads of each kind");
    }

    void CheckRelease(const std::string& archive, const std::string& rom_path, int cases)
    {
        std::vector<uint8_t> rom = rom_routines::ReadFile(rom_path);
        const auto at = Find(rom, rom_path);
        CHECK_MSG(at.has_value(), rom_path + ": UpdatePlayerSprite and InitPlayerForRoom are found");
        if (!at)
        {
            return;
        }
        const auto source = OpenAssetSource(archive);
        const ActionRules& actions = source->GetActionRules();
        const auto damage = combat::MakePlayerDamageRules(source->GetCombatRules(), source->GetInputPlaybackRules());
        Rules rules;
        rules.physics = source->GetPhysicsRules();
        rules.playback = source->GetInputPlaybackRules();
        rules.own = actions.sprite.own_graphic;
        rules.mask = actions.sprite.hurt_flicker_mask;
        rules.hold = actions.carry.hold;
        const ActionRules::SwordPose& pose = actions.sword_pose;
        rules.attack = {pose.away, pose.towards, {0, pose.frames[0], pose.frames[1], pose.frames[2]}};
        rules.damage_away = damage.pose_away;
        rules.damage_towards = damage.pose_towards;
        CHECK_MSG(rules.own == rom[at->own_at], archive + ": sprite.own_graphic is the ROM's");
        {
            RomGame game(rom, *at);
            RunFrames(game, rules, cases, 0x5EED, rom_path, false);
            const auto state_rules = std::shared_ptr<const GameStateRules>(source, &source->GetGameStateRules());
            RunRoomLoads(game, rules, state_rules, cases / 4, 0xF0F0, rom_path);
        }
        for (const uint8_t other : {uint8_t{0x01}, DOG})
        {
            rom[at->own_at] = other;
            rules.own = other;
            RomGame game(rom, *at);
            RunFrames(game, rules, cases / 10, 0xB0B0u + other, rom_path + " with the own graphic " + m68k::Hex(other), false);
        }
    }
}

int main(int argc, char** argv)
{
    int cases = 400000;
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
        std::printf("usage: player_sprite_oracle_test [--cases N] [ARCHIVE.zip ROM.bin]...\n");
        return 2;
    }
    {
        ModelGame model;
        Rules rules;
        rules.physics = MakePhysics();
        RunFrames(model, rules, cases, 0x5EED, "(model)", true);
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
    std::printf("player_sprite_oracle_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
