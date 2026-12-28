// tests/rooms/RoomActionOracle.h: the ROM-running oracle for the room actions. It runs a release's own
// DoCustomRoomActions (customroomactions1.asm and 2) on a RamState, as CheckFlags calls it
// (loadroomsprites.asm:655-663: lea (Sprite1_X).l,a5; bsr.s DoCustomRoomActions), and reports every
// byte of work RAM it wrote and every conditional branch taken or not (and, if asked, the compares
// its branches act on, as hints for the state generators: ConditionOracle.h's HintTracker).
//
// It is independent of the engine and of liblandstalker: it reads nothing but the ROM's bytes. The
// chain is found by CheckFlags' own bytes, `4BF9 00FF5480 61xx 6100` (lea (Sprite1_X).l,a5; bsr.s
// DoCustomRoomActions; bsr.w CheckRoomFlagsToHideSprites), which occur once in each release, not by
// an address or by the first entry's guard (which an archive may change). Every instruction
// reachable from it (the chain, HideSpriteAtD0, MoveSprite, SetSpriteZ, SetSpriteFacing,
// SetSpriteRotationAnimFlags, j_HideSprite, HideSprite, MoveSpriteOffscreen) is decoded as the ROM
// is analysed, so an opcode the interpreter lacks fails there, naming it; a run that reaches an
// instruction the walk didn't find fails too.
//
// Chain::CHECK_FLAGS runs CheckFlags whole instead, from its lea (its passes, in its order:
// DoCustomRoomActions, CheckRoomFlagsToHideSprites, CheckFlagsToHideMultipleSprites,
// CheckLockedDoorSpriteFlags, CheckPermanentSwitchFlags, CheckSacredTreeFlags: Passes()), the last
// one stubbed (a call to it returns at once) until the engine applies the sacred trees.
//
// Header-only, C++20, standard library only.
#pragma once

#include "../conditions/m68k/ConditionOracle.h"

#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace room_action_oracle
{
    using namespace cond_oracle;

    // ram.inc's addresses the chain reads, besides the sprite table, the flags and the playback
    namespace address
    {
        constexpr uint32_t CONTROLLER1_STATE = 0xFF0F8E; // ram.inc:429
        constexpr uint32_t CONTROLLER2_STATE = 0xFF0F8F; // ram.inc:430
        constexpr uint32_t BGM = 0xFF1156;               // ram.inc:554
        constexpr uint32_t CURRENT_ROOM = 0xFF1204;      // ram.inc:594
        constexpr uint32_t ORIGINAL_ROOM = 0xFF1206;     // ram.inc:598
    }
    // entity.inc's offsets the chain and its helpers write, besides RamState.h's
    namespace offset
    {
        constexpr uint32_t TILE_SOURCE = 0x06, SPRITE_GRAPHIC = 0x0B, ANIMATION_INDEX = 0x24, ANIMATION_FRAME = 0x26,
                           BEHAV_PARAM = 0x2A, BEHAV_CMD = 0x2B, AI_STATE = 0x37, DIALOGUE = 0x3A, SPRITE_TYPE = 0x3B,
                           RENDER_FLAGS = 0x48, ANIM_FLAGS = 0x6F;
    }

    // What an Oracle runs: DoCustomRoomActions alone, or CheckFlags whole (its last pass stubbed)
    enum class Chain
    {
        ROOM_ACTIONS,
        CHECK_FLAGS,
    };

    class Oracle
    {
    public:
        // CheckFlags' calls, in its order (Passes())
        static constexpr std::size_t PASS_COUNT = 6;
        static constexpr std::size_t SACRED_TREES = 5; // CheckSacredTreeFlags: stubbed in Chain::CHECK_FLAGS

        // Analyses the ROM: throws m68k::Unsupported if any reachable instruction is one the
        // interpreter lacks, std::runtime_error if CheckFlags' bytes aren't found exactly once, or
        // it isn't PASS_COUNT calls and an rts
        explicit Oracle(std::vector<uint8_t> rom_bytes, std::string release_ = "", Chain chain_ = Chain::ROOM_ACTIONS)
            : rom(std::move(rom_bytes)), release(std::move(release_)), chain(chain_), program(rom)
        {
            Analyse();
        }
        Oracle(const Oracle&) = delete;
        Oracle& operator=(const Oracle&) = delete;

        const std::string& Release() const { return release; }
        uint32_t CheckFlags() const { return check_flags; }
        uint32_t Head() const { return head; }
        // The routines CheckFlags calls, in its order (PASS_COUNT of them; Chain::CHECK_FLAGS only)
        const std::vector<uint32_t>& Passes() const { return passes; }
        // The conditional branches reachable from entry (one the analysis reached), its callees' too
        std::vector<uint32_t> BranchSitesFrom(uint32_t entry) const
        {
            std::vector<uint32_t> sites;
            std::vector<uint32_t> work{entry};
            std::set<uint32_t> seen;
            while (!work.empty())
            {
                const uint32_t pc = work.back();
                work.pop_back();
                const auto found = decoded.find(pc);
                if (!seen.insert(pc).second || found == decoded.end())
                {
                    continue;
                }
                const m68k::Instr& in = found->second;
                uint32_t target = 0;
                switch (in.GetFlow())
                {
                case m68k::Flow::COND_BRANCH:
                    sites.push_back(pc);
                    [[fallthrough]];
                case m68k::Flow::CALL:
                    if (in.StaticTarget(target))
                    {
                        work.push_back(target);
                    }
                    work.push_back(pc + in.length);
                    break;
                case m68k::Flow::NEXT: work.push_back(pc + in.length); break;
                case m68k::Flow::BRANCH:
                case m68k::Flow::JUMP:
                    if (in.StaticTarget(target))
                    {
                        work.push_back(target);
                    }
                    break;
                default: break;
                }
            }
            std::sort(sites.begin(), sites.end());
            return sites;
        }
        // Every conditional branch reachable from the chain (its own and its helpers')
        const std::vector<uint32_t>& BranchSites() const { return branch_sites; }
        std::size_t InstructionCount() const { return decoded.size(); }

        // Runs the chain on state (a5 = Sprite1_X), as CheckFlags calls it. Thread-safe.
        Result Run(const RamState& state, bool hints = false, uint64_t max_steps = 100000) const
        {
            Result result;
            detail::RunBus bus(rom, state.ram, result);
            FrozenCode code(decoded);
            m68k::Cpu cpu(code, bus);
            for (int i = 0; i < 8; ++i)
            {
                cpu.d[static_cast<size_t>(i)] = 0xA5A5A5A5u ^ static_cast<uint32_t>(i * 0x01010101);
                cpu.a[static_cast<size_t>(i)] = 0xA5A5A5A5u ^ static_cast<uint32_t>((i + 8) * 0x01010101);
            }
            cpu.a[5] = ram::SPRITE1_X;
            cpu.a[7] = ram::STACK_TOP;
            cpu.Push(RETURN_SENTINEL, 4);
            cpu.pc = head;
            cpu.on_branch = [&](const m68k::Instr& in, bool taken) { result.branches.push_back({in.pc, taken}); };
            detail::HintTracker tracker(cpu, bus, result);
            if (hints)
            {
                cpu.on_step = [&](const m68k::Instr& in) { tracker.Step(in); };
            }
            while (cpu.pc != RETURN_SENTINEL)
            {
                if (cpu.pc == stub && stub != 0)
                {
                    // The stubbed pass: returns at once (rts)
                    cpu.pc = cpu.Pop(4) & 0xFFFFFF;
                    continue;
                }
                if (++result.steps > max_steps)
                {
                    throw m68k::Error(cpu.pc, "the room actions ran " + std::to_string(max_steps) + " steps");
                }
                bus.current_pc = cpu.pc;
                cpu.Step();
            }
            if (cpu.a[7] != ram::STACK_TOP)
            {
                throw m68k::Error(cpu.pc, "the room actions returned with the stack unbalanced");
            }
            std::erase_if(result.hints, [&](const Hint& h) {
                const m68k::Instr& compare = decoded.at(h.pc);
                const auto next = decoded.find(h.pc + compare.length);
                return next == decoded.end() || (next->second.op != m68k::Op::BCC && next->second.op != m68k::Op::DBCC);
            });
            std::sort(result.reads.begin(), result.reads.end());
            result.reads.erase(std::unique(result.reads.begin(), result.reads.end()), result.reads.end());
            return result;
        }

    private:
        std::vector<uint8_t> rom;
        std::string release;
        Chain chain;
        m68k::Program program; // used only while analysing
        std::unordered_map<uint32_t, m68k::Instr> decoded;
        uint32_t check_flags = 0;
        uint32_t head = 0;
        uint32_t stub = 0; // a pass not run (Chain::CHECK_FLAGS: CheckSacredTreeFlags), or 0
        std::vector<uint32_t> passes;
        std::vector<uint32_t> branch_sites;

        struct FrozenCode : m68k::Code
        {
            explicit FrozenCode(const std::unordered_map<uint32_t, m68k::Instr>& decoded_) : decoded(decoded_) {}
            const m68k::Instr& At(uint32_t address) override
            {
                const auto found = decoded.find(address & 0xFFFFFF);
                if (found == decoded.end())
                {
                    throw m68k::Error(address, "the run reached code the analysis did not");
                }
                return found->second;
            }
            const std::unordered_map<uint32_t, m68k::Instr>& decoded;
        };

        void Fail(const std::string& what) const
        {
            throw std::runtime_error((release.empty() ? std::string() : release + ": ") + what);
        }

        void Analyse()
        {
            // lea (Sprite1_X).l,a5 ; bsr.s DoCustomRoomActions ; bsr.w CheckRoomFlagsToHideSprites
            static const uint8_t pattern[] = {0x4B, 0xF9, 0x00, 0xFF, 0x54, 0x80, 0x61};
            std::vector<uint32_t> found;
            for (uint32_t at = 0; at + sizeof(pattern) + 3 <= rom.size(); at += 2)
            {
                if (std::equal(std::begin(pattern), std::end(pattern), rom.begin() + at) && rom[at + 7] != 0 && rom[at + 8] == 0x61 &&
                    rom[at + 9] == 0x00)
                {
                    found.push_back(at);
                }
            }
            if (found.size() != 1)
            {
                Fail("CheckFlags' lea (Sprite1_X).l,a5; bsr.s; bsr.w occurs " + std::to_string(found.size()) + " times, not once");
            }
            check_flags = found[0];
            const m68k::Instr& bsr = program.At(check_flags + 6);
            if (bsr.op != m68k::Op::BSR)
            {
                Fail("CheckFlags' second instruction isn't a bsr.s");
            }
            // Its calls, then its rts (read for Chain::CHECK_FLAGS only)
            for (uint32_t pc = check_flags + 6; chain == Chain::CHECK_FLAGS;)
            {
                const m68k::Instr& in = program.At(pc);
                if (in.op == m68k::Op::BSR)
                {
                    passes.push_back(in.target);
                }
                else if (in.GetFlow() == m68k::Flow::RETURN)
                {
                    break;
                }
                else
                {
                    Fail("CheckFlags has " + m68k::Disassemble(in) + " at " + m68k::Hex(pc, 6) + ", not a bsr or its rts");
                }
                pc += in.length;
            }
            if (chain == Chain::CHECK_FLAGS && passes.size() != PASS_COUNT)
            {
                Fail("CheckFlags calls " + std::to_string(passes.size()) + " routines, not " + std::to_string(PASS_COUNT));
            }
            head = bsr.target;
            if (chain == Chain::CHECK_FLAGS)
            {
                head = check_flags;
                stub = passes[SACRED_TREES];
            }
            // Every instruction reachable from the chain's head, its callees and theirs
            std::vector<uint32_t> work{head};
            std::set<uint32_t> seen;
            while (!work.empty())
            {
                const uint32_t pc = work.back();
                work.pop_back();
                if (!seen.insert(pc).second || (stub != 0 && pc == stub))
                {
                    continue;
                }
                if (pc >= rom.size())
                {
                    Fail("code at " + m68k::Hex(pc, 6) + " is outside the ROM");
                }
                const m68k::Instr& in = program.At(pc);
                decoded.emplace(pc, in);
                const uint32_t next = pc + in.length;
                uint32_t target = 0;
                switch (in.GetFlow())
                {
                case m68k::Flow::NEXT: work.push_back(next); break;
                case m68k::Flow::COND_BRANCH:
                    in.StaticTarget(target);
                    work.push_back(target);
                    work.push_back(next);
                    branch_sites.push_back(pc);
                    break;
                case m68k::Flow::BRANCH:
                    in.StaticTarget(target);
                    work.push_back(target);
                    break;
                case m68k::Flow::CALL:
                    if (!in.StaticTarget(target))
                    {
                        Fail("computed call at " + m68k::Hex(pc, 6) + ": " + m68k::Disassemble(in));
                    }
                    work.push_back(target);
                    work.push_back(next);
                    break;
                case m68k::Flow::JUMP:
                    if (!in.StaticTarget(target))
                    {
                        Fail("computed jump at " + m68k::Hex(pc, 6) + ": " + m68k::Disassemble(in));
                    }
                    work.push_back(target);
                    break;
                case m68k::Flow::RETURN: break;
                case m68k::Flow::TRAP: Fail("a trap at " + m68k::Hex(pc, 6) + " in the room actions"); break;
                }
            }
            std::sort(branch_sites.begin(), branch_sites.end());
        }
    };

    // Every conditional branch of the analysis, each seen taken and not taken over the runs added
    class Coverage
    {
    public:
        explicit Coverage(const Oracle& oracle)
        {
            for (const uint32_t site : oracle.BranchSites())
            {
                seen[site];
            }
        }
        void Add(const Result& result)
        {
            for (const BranchEvent& b : result.branches)
            {
                auto& s = seen[b.pc];
                (b.taken ? s.first : s.second) = true;
            }
        }
        // Whether the run saw a (site, way) not seen before (Add not called for it yet)
        bool Adds(const Result& result) const
        {
            for (const BranchEvent& b : result.branches)
            {
                const auto it = seen.find(b.pc);
                if (it == seen.end() || !(b.taken ? it->second.first : it->second.second))
                {
                    return true;
                }
            }
            return false;
        }
        // The (site, taken) pairs never seen
        std::vector<std::pair<uint32_t, bool>> Missing() const
        {
            std::vector<std::pair<uint32_t, bool>> missing;
            for (const auto& [site, ways] : seen)
            {
                if (!ways.first)
                {
                    missing.emplace_back(site, true);
                }
                if (!ways.second)
                {
                    missing.emplace_back(site, false);
                }
            }
            return missing;
        }

    private:
        std::map<uint32_t, std::pair<bool, bool>> seen;
    };
}
