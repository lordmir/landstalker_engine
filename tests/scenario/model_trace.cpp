// model_trace: a scenario on the reference model, printed as a trace (Trace.h, JSONL), for
// comparison with the engine's trace of the same scenario. Its room comes from a snapshot of the
// user's archive and a release's ROM (snapshot.py), which is never part of the repository.
//
//   model_trace SNAPSHOT --player CX CY Z FACING [--release US|JP|BETA] [--frames N]
//               [--input RUNS] [--set SLOT FIELD VALUE]... [--cell X Y WORD]... [--seed N] [--frozen]
//               [--flag ID]... [--rom ROM [--bgm TRACK] [--original-room ROOM] [--pad2 STATE] [--playback WORD]]
//
// CX CY: the player's centre in sixteenths; FACING: NE, SE, SW or NW. RUNS: FRAMES:BUTTONS,... with
// BUTTONS up+down+left+right+a+b+c or empty (the last run lasts to the end). --set overrides a
// snapshot field of a sprite (or adds one, as a blank row): cx, cy (sixteenths), rot, height, z,
// state, speed, graphic, interact, fall, cmd, param, attack, drop, gold, dialogue, combat, type,
// animflags, anim, frame, hflip, behaviour (which also sets cmd and param to its first two bytes: set
// param after it for behaviour 1's stagger). --cell sets a heightmap cell's word (map space). --seed
// sets g_RNG as the first frame starts; --frozen skips the behaviour scripts (:37). --flag sets a flag
// in g_Flags as the room loads. --rom runs the release's own room actions (DoCustomRoomActions, from
// that ROM: ModelDriver.h's RoomLoad) as the room loads, on g_BGM as the room before left it
// (--bgm, default 0), g_OriginalRoom (--original-room, default the room), the second pad (--pad2)
// and g_ControllerPlayback (--playback); without it the room loads as if they changed nothing.
// Example (design A-S2): model_trace Room022.txt --player 552 616 16 SW --frames 20
//   --input 3:,1:b,16:down+right

#include "ModelDriver.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace scenario;

namespace
{
    int Usage(const char* program)
    {
        std::fprintf(stderr,
                     "usage: %s SNAPSHOT --player CX CY Z FACING [--release US|JP|BETA] [--frames N] "
                     "[--input RUNS] [--set SLOT FIELD VALUE]... [--cell X Y WORD]... [--seed N] [--frozen] [--flag ID]... "
                     "[--rom ROM [--bgm TRACK] [--original-room ROOM] [--pad2 STATE] [--playback WORD]]\n",
                     program);
        return 2;
    }

    uint8_t Buttons(const std::string& text)
    {
        static const std::map<std::string, uint8_t> names = {{"up", PAD_UP}, {"down", PAD_DOWN}, {"left", PAD_LEFT},
                                                            {"right", PAD_RIGHT}, {"a", PAD_A}, {"b", PAD_B},
                                                            {"c", PAD_C}};
        uint8_t pad = 0;
        std::size_t start = 0;
        while (start < text.size())
        {
            const std::size_t end = text.find('+', start);
            const std::string name = text.substr(start, end == std::string::npos ? std::string::npos : end - start);
            const auto found = names.find(name);
            if (found == names.end())
            {
                throw std::runtime_error("unknown button " + name);
            }
            pad = static_cast<uint8_t>(pad | found->second);
            start = end == std::string::npos ? text.size() : end + 1;
        }
        return pad;
    }

    // The pad for each frame, from RUNS
    std::vector<uint8_t> Pads(const std::string& runs, int frames)
    {
        std::vector<uint8_t> pads;
        std::size_t start = 0;
        uint8_t last = 0;
        while (start < runs.size())
        {
            const std::size_t end = runs.find(',', start);
            const std::string run = runs.substr(start, end == std::string::npos ? std::string::npos : end - start);
            const std::size_t colon = run.find(':');
            if (colon == std::string::npos)
            {
                throw std::runtime_error("bad run " + run);
            }
            const int count = std::stoi(run.substr(0, colon));
            last = Buttons(run.substr(colon + 1));
            pads.insert(pads.end(), static_cast<std::size_t>(count), last);
            start = end == std::string::npos ? runs.size() : end + 1;
        }
        pads.resize(static_cast<std::size_t>(frames), last);
        return pads;
    }

    void Set(Snapshot& snapshot, int slot, const std::string& field, int value)
    {
        Snapshot::Row* row = nullptr;
        for (Snapshot::Row& r : snapshot.rows)
        {
            row = r.v[0] == slot ? &r : row;
        }
        if (!row)
        {
            snapshot.rows.emplace_back();
            row = &snapshot.rows.back();
            row->v[0] = slot;
            row->v[5] = 8;  // size 8
            row->v[21] = 1; // one idle frame
        }
        static const std::map<std::string, int> fields = {
            {"rot", 5},     {"height", 6},  {"z", 7},         {"state", 8},   {"speed", 9},   {"graphic", 10},
            {"interact", 11}, {"fall", 12}, {"cmd", 13},      {"param", 14},  {"attack", 15}, {"drop", 16},
            {"gold", 17},   {"dialogue", 18}, {"combat", 19}, {"type", 20},   {"animflags", 21}, {"anim", 22},
            {"frame", 23},  {"hflip", 24},  {"behaviour", 25}};
        if (field == "behaviour")
        {
            // LoadSpriteBehaviour's BehavCmd and BehavParam: the script's first two bytes
            const auto& blob = snapshot.behaviours;
            std::size_t at = 0x400;
            for (int i = 0; i < value && i < 0x400; ++i)
            {
                at += blob.at(static_cast<std::size_t>(i));
            }
            row->v[13] = at < blob.size() ? blob[at] : 0;
            row->v[14] = at + 1 < blob.size() ? blob[at + 1] : 0;
        }
        if (field == "cx" || field == "cy")
        {
            const int axis = field == "cx" ? 1 : 2;
            row->v[axis] = value >> 4;
            row->v[axis + 2] = value & 15;
            return;
        }
        const auto found = fields.find(field);
        if (found == fields.end())
        {
            throw std::runtime_error("unknown field " + field);
        }
        row->v[found->second] = value;
    }
}

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        return Usage(argv[0]);
    }
    try
    {
        World world;
        std::string error;
        if (!LoadSnapshot(argv[1], world.room, error))
        {
            std::fprintf(stderr, "%s\n", error.c_str());
            return 1;
        }
        PlayerStart start;
        bool have_player = false;
        Config config = Config::US();
        int frames = 30;
        std::string runs;
        uint16_t seed = 0;
        std::vector<uint8_t> flags;
        RoomLoad load;
        std::unique_ptr<const room_action_oracle::Oracle> room_actions;
        for (int i = 2; i < argc; ++i)
        {
            const std::string arg = argv[i];
            const auto next = [&]() -> std::string
            {
                if (i + 1 >= argc)
                {
                    throw std::runtime_error(arg + " needs a value");
                }
                return argv[++i];
            };
            if (arg == "--player")
            {
                start.cx = std::stoi(next());
                start.cy = std::stoi(next());
                start.z = std::stoi(next());
                const std::string facing = next();
                start.facing = facing == "NE" ? DIR_NE : facing == "SE" ? DIR_SE : facing == "SW" ? DIR_SW : DIR_NW;
                have_player = true;
            }
            else if (arg == "--release")
            {
                const std::string release = next();
                config = release == "JP" ? Config::JP() : release == "BETA" ? Config::BETA() : Config::US();
            }
            else if (arg == "--frames")
            {
                frames = std::stoi(next());
            }
            else if (arg == "--input")
            {
                runs = next();
            }
            else if (arg == "--set")
            {
                const int slot = std::stoi(next());
                const std::string field = next();
                Set(world.room, slot, field, std::stoi(next(), nullptr, 0));
            }
            else if (arg == "--seed")
            {
                seed = static_cast<uint16_t>(std::stoi(next(), nullptr, 0));
            }
            else if (arg == "--frozen")
            {
                world.behaviours = false;
            }
            else if (arg == "--flag")
            {
                const int flag = std::stoi(next(), nullptr, 0);
                if (flag < 0 || flag >= 0x800)
                {
                    throw std::runtime_error("--flag " + std::to_string(flag) + " isn't a flag");
                }
                flags.resize(std::max<std::size_t>(flags.size(), static_cast<std::size_t>(flag >> 3) + 1));
                flags[static_cast<std::size_t>(flag >> 3)] |= static_cast<uint8_t>(1u << (flag & 7));
            }
            else if (arg == "--rom")
            {
                room_actions = std::make_unique<const room_action_oracle::Oracle>(cond_oracle::LoadRom(next()));
                load.room_actions = room_actions.get();
            }
            else if (arg == "--bgm")
            {
                load.previous_bgm = static_cast<uint8_t>(std::stoi(next(), nullptr, 0));
            }
            else if (arg == "--original-room")
            {
                load.original_room = static_cast<uint16_t>(std::stoi(next(), nullptr, 0));
            }
            else if (arg == "--pad2")
            {
                load.pad2 = static_cast<uint8_t>(std::stoi(next(), nullptr, 0));
            }
            else if (arg == "--playback")
            {
                load.playback = static_cast<uint16_t>(std::stoi(next(), nullptr, 0));
            }
            else if (arg == "--cell")
            {
                const int x = std::stoi(next());
                const int y = std::stoi(next());
                const int word = std::stoi(next(), nullptr, 0);
                world.room.heightmap.set(x, y, static_cast<uint8_t>(word >> 8), static_cast<uint8_t>(word));
            }
            else
            {
                return Usage(argv[0]);
            }
        }
        if (!have_player)
        {
            return Usage(argv[0]);
        }
        Make(world, config, start, {}, seed, {}, flags, load);
        const std::vector<uint8_t> pads = Pads(runs, frames);
        int extra_vblanks = 0;
        for (int frame = 0; frame < frames; ++frame)
        {
            world.r.vblankCounterLow = static_cast<uint8_t>(frame + extra_vblanks); // as scenario_test counts frames
            const FrameOut out = Frame(world, pads[static_cast<std::size_t>(frame)]);
            extra_vblanks += out.vblanks;
            std::printf("%s\n", trace::ToJson(Capture(world, out, frame)).c_str());
            if (out.floor.kind != FloorTransition::None)
            {
                break;
            }
        }
        if (world.r.anomaly)
        {
            std::fprintf(stderr, "the model left what it models (an anomaly): see game_model.h, behav_model.h\n");
            return 1;
        }
    }
    catch (const std::exception& e)
    {
        std::fprintf(stderr, "%s\n", e.what());
        return 2;
    }
    return 0;
}
