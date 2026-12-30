// tests/conditions/m68k/ConditionOracle.h: the ROM-running oracle for WaitForCondition (behaviour
// command $36). It runs a release's own bytes for trigger condition `id` on a RamState, the way
// EB_WaitForCondition does (code/sprites/spritebehaviours.asm:1733-1742: d0 = BehavParam, a5 = the
// waiting entity, jsr ProcessTriggerAction), and reports what the game would do: met (carry set)
// or not, every byte of work RAM written, every sound queued through trap #0, and every
// conditional branch taken or not.
//
// It is independent of the engine and of liblandstalker: it reads nothing but the ROM's bytes.
// Its only knowledge of the code is what the disassembly fixes for every release (and checks):
//   - ProcessTriggerAction at $10CFE, `andi.w #$FF,d0; lsl.w #2,d0; jmp table(pc,d0.w)`
//     (triggeractionjumptable.asm, the same bytes and address in all six ROMs, catalogue §2);
//   - its table of 145 `bra.w` entries, ids $00-$8B the 140 conditions, $8C-$90 dead
//     (triggeractionjumptable.asm:153-161, catalogue §9);
//   - trap #0 is followed by an inline sound word that its handler skips (startup.asm:276-280).
// Everything else (the handlers, the jump stubs, GetItemQtyAndMaxQty, CheckIfChestOpened,
// HideSprite, the trap #0 handler through the ROM's vector) is found by walking the code.
//
// Analyse walks every instruction reachable from the table's 140 live entries in one ROM and
// decodes each with Cpu.h's decoder, so an opcode the interpreter doesn't implement fails there,
// loudly, naming it. A run that reaches an instruction the walk did not find fails too.
//
// Header-only, C++20, standard library only.
#pragma once

#include "Cpu.h"
#include "RamState.h"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace cond_oracle
{
    constexpr uint32_t PROCESS_TRIGGER_ACTION = 0x10CFE; // triggeractionjumptable.asm; .lst of all six releases
    constexpr int TABLE_ENTRIES = 0x91;                  // bra.w TA_00 ... TA_8B, then 5 x ProcessDialogueScriptAction
    constexpr int CONDITION_COUNT = 0x8C;                // the live ids $00-$8B
    // An address no code lives at: the run ends when the handler returns to it
    constexpr uint32_t RETURN_SENTINEL = 0xF00000;

    inline std::string IdName(int id)
    {
        char buffer[16];
        std::snprintf(buffer, sizeof(buffer), "TA_%02X", id);
        return buffer;
    }

    inline std::vector<uint8_t> LoadRom(const std::string& path)
    {
        std::ifstream file(path, std::ios::binary);
        if (!file)
        {
            throw std::runtime_error("Can't open " + path);
        }
        return std::vector<uint8_t>(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    }

    // ---------------------------------------------------------------------------------------
    // Static analysis of one ROM
    // ---------------------------------------------------------------------------------------

    struct HandlerInfo
    {
        int id = 0;
        uint32_t entry = 0;
        // The handler's own instructions (not its callees'), by address, the shared exits
        // _met/_notMet included
        std::vector<uint32_t> code;
        // Its conditional branches (Bcc, DBcc): each must be seen taken and not taken
        std::vector<uint32_t> branch_sites;
        // The routines it calls (jsr/bsr targets, the trap handlers)
        std::vector<uint32_t> callees;
        // Immediate operands of its instructions, by size (1, 2, 4), for the state generators
        std::vector<std::pair<int, uint32_t>> immediates;
        // Absolute work-RAM addresses its operands name
        std::vector<uint32_t> ram_addresses;
    };

    struct Analysis
    {
        uint32_t table = 0;
        std::vector<uint32_t> entries;         // all 145 table targets
        uint32_t dead_target = 0;              // the target of ids $8C-$90
        std::vector<HandlerInfo> handlers;     // ids $00-$8B
        std::map<uint32_t, uint32_t> callees;  // every routine reached by a call or trap: address -> its instruction count
        std::set<uint32_t> callee_code;        // their instructions
        std::set<uint32_t> callee_branch_sites;
        uint32_t region_start = PROCESS_TRIGGER_ACTION;
        uint32_t region_end = 0;               // end of the last handler instruction
        std::vector<std::pair<uint32_t, uint32_t>> region_gaps; // bytes in the region no walk reached
        std::map<std::string, int> mnemonics;  // every reachable instruction, counted by mnemonic and size
        size_t instruction_count = 0;
    };

    class Oracle;

    // ---------------------------------------------------------------------------------------
    // A run's result
    // ---------------------------------------------------------------------------------------

    struct RamWrite
    {
        uint32_t address = 0;
        int size = 0;
        uint32_t old_value = 0;
        uint32_t new_value = 0;
        uint32_t pc = 0;
        bool by_sound_trap = false; // written by the trap #0 handler (the sound queue)

        bool SameEffect(const RamWrite& other) const
        {
            return address == other.address && size == other.size && old_value == other.old_value &&
                   new_value == other.new_value && by_sound_trap == other.by_sound_trap;
        }
    };
    struct QueuedSound
    {
        uint16_t id = 0;      // the word trap #0 stored
        uint32_t address = 0; // where: the first empty slot of g_SoundQueue, or its last when all four are
                              // taken (startup.asm:286-292: dbeq runs out with a0 past the end)
        bool operator==(const QueuedSound&) const = default;
    };
    struct BranchEvent
    {
        uint32_t pc = 0;
        bool taken = false;
    };
    // A value that would decide a comparison the run made, for the generators: writing `value`
    // into the bits `mask` of the `size` bytes at `address` (big-endian) makes the compare at `pc`
    // come out equal, or one either side of equal. Found by following each data register back to
    // the RAM it was loaded from, through andi masks and add/sub offsets.
    struct Hint
    {
        uint32_t pc = 0;
        uint32_t address = 0;
        int size = 1;
        uint32_t value = 0;
        uint32_t mask = 0xFF;
    };

    struct Result
    {
        int id = 0;
        bool met = false;
        std::vector<RamWrite> writes;      // in order, the stack's excluded
        std::vector<QueuedSound> sounds;   // in order
        std::vector<BranchEvent> branches; // in order, the callees' included
        std::vector<uint32_t> reads;       // every work-RAM byte read (sorted, unique; the stack's excluded)
        std::vector<Hint> hints;           // if asked (RunOptions::hints), in order
        uint64_t steps = 0;
        std::vector<uint32_t> trace;       // the instructions run, if asked

        // The state after the run
        void ApplyTo(RamState& state) const
        {
            for (const RamWrite& w : writes)
            {
                for (int i = 0; i < w.size; ++i)
                {
                    state.ram.SetU8(w.address + static_cast<uint32_t>(i),
                                    static_cast<uint8_t>(w.new_value >> (8 * (w.size - 1 - i))));
                }
            }
        }
        RamState After(const RamState& before) const
        {
            RamState after = before;
            ApplyTo(after);
            return after;
        }
        // The game-visible outcome (not the addresses of the code that did it)
        bool SameEffects(const Result& other) const
        {
            if (met != other.met || writes.size() != other.writes.size() || sounds != other.sounds)
            {
                return false;
            }
            for (size_t i = 0; i < writes.size(); ++i)
            {
                if (!writes[i].SameEffect(other.writes[i]))
                {
                    return false;
                }
            }
            return true;
        }
        std::string Describe() const
        {
            std::ostringstream out;
            out << IdName(id) << ": " << (met ? "met" : "not met");
            for (const RamWrite& w : writes)
            {
                out << "; " << Symbol(w.address) << " (" << m68k::Hex(w.address, 6) << "." << w.size << ") "
                    << m68k::Hex(w.old_value) << " -> " << m68k::Hex(w.new_value);
            }
            for (const QueuedSound& s : sounds)
            {
                out << "; sound " << m68k::Hex(s.id, 2) << " at " << Symbol(s.address);
            }
            return out.str();
        }
    };

    struct RunOptions
    {
        // What the registers hold that the caller didn't set: EB_WaitForCondition only sets
        // d0's low byte (move.b) and a5. A result must not depend on it.
        uint32_t register_fill = 0xA5A5A5A5;
        uint64_t max_steps = 100000;
        bool trace = false;
        bool hints = false; // record Result::hints
    };

    namespace detail
    {
        // Work RAM and the ROM, with the run's writes kept aside (the RamState is not copied)
        class RunBus : public m68k::Bus
        {
        public:
            RunBus(const std::vector<uint8_t>& rom_, const Ram& base_, Result& result_)
                : rom(rom_), base(base_), result(result_)
            {
            }
            uint32_t current_pc = 0;
            int sound_trap_depth = 0;

            uint32_t Read(uint32_t address, int size) override
            {
                address &= 0xFFFFFF;
                if (size > 1 && (address & 1))
                {
                    throw m68k::Error(current_pc, "address error: read." + std::to_string(size) + " at " + m68k::Hex(address, 6));
                }
                uint32_t value = 0;
                for (int i = 0; i < size; ++i)
                {
                    value = (value << 8) | Byte(address + static_cast<uint32_t>(i), true);
                }
                return value;
            }
            void Write(uint32_t address, int size, uint32_t value) override
            {
                address &= 0xFFFFFF;
                if (size > 1 && (address & 1))
                {
                    throw m68k::Error(current_pc, "address error: write." + std::to_string(size) + " at " + m68k::Hex(address, 6));
                }
                if (address < ram::BASE)
                {
                    throw m68k::Error(current_pc, "write to " + m68k::Hex(address, 6) + ": not work RAM");
                }
                if (InStack(address))
                {
                    if (!InStack(address + static_cast<uint32_t>(size) - 1))
                    {
                        throw m68k::Error(current_pc, "write across the stack's edge");
                    }
                    for (int i = 0; i < size; ++i)
                    {
                        stack[address + static_cast<uint32_t>(i) - ram::STACK_BOTTOM] =
                            static_cast<uint8_t>(value >> (8 * (size - 1 - i)));
                    }
                    return;
                }
                if (address < ram::STACK_TOP && address + static_cast<uint32_t>(size) > ram::STACK_BOTTOM)
                {
                    throw m68k::Error(current_pc, "write across the stack's edge");
                }
                if (address < ram::STACK_BOTTOM && address >= ram::STACK_BOTTOM - 0x100)
                {
                    throw m68k::Error(current_pc, "stack overflow");
                }
                RamWrite w;
                w.address = address;
                w.size = size;
                w.pc = current_pc;
                w.by_sound_trap = sound_trap_depth > 0;
                w.new_value = value & m68k::SizeMask(size);
                for (int i = 0; i < size; ++i)
                {
                    w.old_value = (w.old_value << 8) | Byte(address + static_cast<uint32_t>(i), false);
                }
                for (int i = 0; i < size; ++i)
                {
                    Store(address + static_cast<uint32_t>(i), static_cast<uint8_t>(value >> (8 * (size - 1 - i))));
                }
                result.writes.push_back(w);
                if (w.by_sound_trap)
                {
                    result.sounds.push_back({static_cast<uint16_t>(w.new_value), address});
                }
            }

            // A read that is not the handler's (not logged)
            uint32_t Peek(uint32_t address, int size)
            {
                uint32_t value = 0;
                for (int i = 0; i < size; ++i)
                {
                    value = (value << 8) | Byte((address + static_cast<uint32_t>(i)) & 0xFFFFFF, false);
                }
                return value;
            }

        private:
            const std::vector<uint8_t>& rom;
            const Ram& base;
            Result& result;
            std::vector<std::pair<uint32_t, uint8_t>> overlay;
            std::array<uint8_t, ram::STACK_TOP - ram::STACK_BOTTOM + 0x100> stack{};

            static bool InStack(uint32_t address)
            {
                return address >= ram::STACK_BOTTOM && address < ram::STACK_TOP + 0x100;
            }
            uint8_t Byte(uint32_t address, bool log)
            {
                if (address < rom.size())
                {
                    return rom[address];
                }
                if (address < ram::BASE)
                {
                    throw m68k::Error(current_pc, "read of " + m68k::Hex(address, 6) + ": not ROM or work RAM");
                }
                if (InStack(address))
                {
                    return stack[address - ram::STACK_BOTTOM];
                }
                if (log)
                {
                    result.reads.push_back(address);
                }
                for (auto it = overlay.rbegin(); it != overlay.rend(); ++it)
                {
                    if (it->first == address)
                    {
                        return it->second;
                    }
                }
                return base.U8(address);
            }
            void Store(uint32_t address, uint8_t value)
            {
                for (auto& entry : overlay)
                {
                    if (entry.first == address)
                    {
                        entry.second = value;
                        return;
                    }
                }
                overlay.emplace_back(address, value);
            }
        };

        // Follows each data register back to the RAM it was loaded from, and turns the compares
        // the run makes into Hints (see Hint)
        class HintTracker
        {
        public:
            HintTracker(m68k::Cpu& cpu_, RunBus& bus_, Result& result_) : cpu(cpu_), bus(bus_), result(result_) {}

            void Step(const m68k::Instr& in)
            {
                using m68k::Mode;
                using m68k::Op;
                const int size = in.size;
                switch (in.op)
                {
                case Op::MOVE:
                    if (in.dst.mode == Mode::DREG)
                    {
                        Source& d = sources[in.dst.reg];
                        if (in.src.IsMemory() && RamAddress(in.src, size, d.address))
                        {
                            d = {true, d.address, size, m68k::SizeMask(size), 0};
                        }
                        else if (in.src.mode == Mode::DREG && sources[in.src.reg].valid && sources[in.src.reg].size >= size)
                        {
                            d = sources[in.src.reg];
                            d.mask &= m68k::SizeMask(size);
                        }
                        else
                        {
                            d.valid = false;
                        }
                    }
                    return;
                case Op::ANDI:
                    if (in.dst.mode == Mode::DREG && sources[in.dst.reg].offset == 0)
                    {
                        sources[in.dst.reg].mask &= in.src.value;
                    }
                    else
                    {
                        Clobber(in);
                    }
                    return;
                case Op::SUBI:
                case Op::SUBQ:
                case Op::ADDI:
                case Op::ADDQ:
                    if (in.dst.mode == Mode::DREG)
                    {
                        const bool sub = in.op == Op::SUBI || in.op == Op::SUBQ;
                        sources[in.dst.reg].offset += sub ? in.src.value : 0u - in.src.value;
                    }
                    return;
                case Op::CMPI:
                    Compare(in, in.dst, in.src.value, size);
                    return;
                case Op::CMP:
                {
                    // dst (a data register) - src
                    const uint32_t d = cpu.d[in.dst.reg] & m68k::SizeMask(size);
                    Compare(in, in.src, d, size);
                    uint32_t s = 0;
                    if (Value(in.src, size, s))
                    {
                        Compare(in, in.dst, s, size);
                    }
                    return;
                }
                case Op::TST:
                    Compare(in, in.dst, 0, size);
                    Compare(in, in.dst, m68k::SignBit(size), size, false);
                    return;
                case Op::BTST:
                {
                    const uint32_t bit = (in.src.mode == Mode::IMM ? in.src.value : cpu.d[in.src.reg]) & (size == 4 ? 31 : 7);
                    Bit(in, in.dst, bit, size);
                    return;
                }
                default:
                    Clobber(in);
                    return;
                }
            }

        private:
            struct Source
            {
                bool valid = false;
                uint32_t address = 0;
                int size = 1;
                uint32_t mask = 0xFF;
                uint32_t offset = 0; // the register holds (RAM & mask) - offset
            };
            m68k::Cpu& cpu;
            RunBus& bus;
            Result& result;
            std::array<Source, 8> sources{};

            void Clobber(const m68k::Instr& in)
            {
                using m68k::Mode;
                using m68k::Op;
                if (in.op == Op::MOVEM_MR)
                {
                    for (int r = 0; r < 8; ++r)
                    {
                        if (in.reglist & (1 << r))
                        {
                            sources[static_cast<size_t>(r)].valid = false;
                        }
                    }
                }
                if (in.op == Op::EXG)
                {
                    for (const m68k::Ea* ea : {&in.src, &in.dst})
                    {
                        if (ea->mode == Mode::DREG)
                        {
                            sources[ea->reg].valid = false;
                        }
                    }
                }
                if (in.op == Op::DBCC)
                {
                    sources[in.reg].valid = false;
                }
                if (in.dst.mode == Mode::DREG && in.op != Op::BTST && in.op != Op::CMPI && in.op != Op::CMP &&
                    in.op != Op::TST && in.op != Op::BCC && in.op != Op::BRA && in.op != Op::BSR)
                {
                    sources[in.dst.reg].valid = false;
                }
            }
            uint32_t RegisterAddress(const m68k::Ea& ea, int size) const
            {
                using m68k::Mode;
                const uint32_t an = cpu.a[ea.reg];
                switch (ea.mode)
                {
                case Mode::IND:
                case Mode::POSTINC:
                    return an;
                case Mode::PREDEC:
                    return an - static_cast<uint32_t>(size);
                case Mode::DISP:
                    return an + static_cast<uint32_t>(ea.disp);
                case Mode::INDEX:
                {
                    const uint32_t r = ea.index_reg < 8 ? cpu.d[ea.index_reg] : cpu.a[ea.index_reg - 8];
                    return an + static_cast<uint32_t>(ea.disp) + (ea.index_long ? r : m68k::SignExtend(r, 2));
                }
                default:
                    return ea.value;
                }
            }
            bool RamAddress(const m68k::Ea& ea, int size, uint32_t& address) const
            {
                if (!ea.IsMemory() || ea.mode == m68k::Mode::PC_DISP || ea.mode == m68k::Mode::PC_INDEX)
                {
                    return false;
                }
                address = RegisterAddress(ea, size) & 0xFFFFFF;
                return Ram::Contains(address) && !(address >= ram::STACK_BOTTOM - 0x100);
            }
            bool Value(const m68k::Ea& ea, int size, uint32_t& value)
            {
                using m68k::Mode;
                if (ea.mode == Mode::DREG)
                {
                    value = cpu.d[ea.reg] & m68k::SizeMask(size);
                    return true;
                }
                if (ea.mode == Mode::IMM)
                {
                    value = ea.value & m68k::SizeMask(size);
                    return true;
                }
                uint32_t address = 0;
                if (RamAddress(ea, size, address))
                {
                    value = bus.Peek(address, size);
                    return true;
                }
                return false;
            }
            void Add(uint32_t pc, uint32_t address, int size, uint32_t value, uint32_t mask)
            {
                if (result.hints.size() < 256)
                {
                    result.hints.push_back({pc, address, size, value & mask, mask});
                }
            }
            // Hints making `ea` (compared at `size`) equal `want`, and one either side if `around`
            void Compare(const m68k::Instr& in, const m68k::Ea& ea, uint32_t want, int size, bool around = true)
            {
                const uint32_t full = m68k::SizeMask(size);
                uint32_t address = 0;
                for (int delta = around ? -1 : 0; delta <= (around ? 1 : 0); ++delta)
                {
                    const uint32_t v = (want + static_cast<uint32_t>(delta)) & full;
                    if (ea.mode == m68k::Mode::DREG)
                    {
                        const Source& source = sources[ea.reg];
                        if (source.valid && source.size >= size)
                        {
                            // (RAM & mask) - offset == v
                            Add(in.pc, source.address, source.size, (v + source.offset) & source.mask & full, source.mask & full);
                        }
                    }
                    else if (RamAddress(ea, size, address))
                    {
                        Add(in.pc, address, size, v, full);
                    }
                }
            }
            void Bit(const m68k::Instr& in, const m68k::Ea& ea, uint32_t bit, int size)
            {
                const uint32_t mask = 1u << bit;
                uint32_t address = 0;
                if (ea.mode == m68k::Mode::DREG)
                {
                    const Source& source = sources[ea.reg];
                    if (source.valid && source.offset == 0 && (source.mask & mask))
                    {
                        Add(in.pc, source.address, source.size, 0, mask);
                        Add(in.pc, source.address, source.size, mask, mask);
                    }
                }
                else if (RamAddress(ea, size, address))
                {
                    Add(in.pc, address, size, 0, mask);
                    Add(in.pc, address, size, mask, mask);
                }
            }
        };
    } // namespace detail

    // ---------------------------------------------------------------------------------------
    // The oracle for one release
    // ---------------------------------------------------------------------------------------

    class Oracle
    {
    public:
        // Analyses the ROM: throws m68k::Unsupported if any reachable instruction is one the
        // interpreter lacks, std::runtime_error if the fixed code isn't where the game has it
        explicit Oracle(std::vector<uint8_t> rom_bytes, std::string release_ = "")
            : rom(std::move(rom_bytes)), release(std::move(release_)), program(rom)
        {
            Analyse();
        }
        Oracle(const Oracle&) = delete;
        Oracle& operator=(const Oracle&) = delete;

        const Analysis& GetAnalysis() const
        {
            return analysis;
        }
        const HandlerInfo& Handler(int id) const
        {
            CheckId(id);
            return analysis.handlers[static_cast<size_t>(id)];
        }
        const std::string& Release() const
        {
            return release;
        }
        const std::vector<uint8_t>& Rom() const
        {
            return rom;
        }
        // The decoded instruction at an address the analysis reached
        const m68k::Instr& InstructionAt(uint32_t address) const
        {
            const auto found = decoded.find(address);
            if (found == decoded.end())
            {
                throw m68k::Error(address, "not an instruction the analysis reached");
            }
            return found->second;
        }

        // Runs condition `id` on `state`, as EB_WaitForCondition calls it. Thread-safe.
        Result Run(int id, const RamState& state, const RunOptions& options = {}) const
        {
            CheckId(id);
            Result result;
            result.id = id;
            detail::RunBus bus(rom, state.ram, result);
            FrozenCode code(decoded);
            m68k::Cpu cpu(code, bus);
            for (int i = 0; i < 8; ++i)
            {
                cpu.d[static_cast<size_t>(i)] = options.register_fill ^ static_cast<uint32_t>(i * 0x01010101);
                cpu.a[static_cast<size_t>(i)] = options.register_fill ^ static_cast<uint32_t>((i + 8) * 0x01010101);
            }
            cpu.d[0] = (cpu.d[0] & 0xFFFFFF00u) | static_cast<uint32_t>(id);
            cpu.a[5] = state.SelfAddress();
            cpu.a[7] = ram::STACK_TOP;
            cpu.Push(RETURN_SENTINEL, 4);
            cpu.pc = PROCESS_TRIGGER_ACTION;
            cpu.on_branch = [&](const m68k::Instr& in, bool taken) { result.branches.push_back({in.pc, taken}); };
            cpu.on_trap = [&](const m68k::Instr& in) {
                if (in.data == 0)
                {
                    ++bus.sound_trap_depth;
                }
            };
            cpu.on_rte = [&](const m68k::Instr&) {
                if (bus.sound_trap_depth > 0)
                {
                    --bus.sound_trap_depth;
                }
            };
            detail::HintTracker tracker(cpu, bus, result);
            if (options.hints)
            {
                cpu.on_step = [&](const m68k::Instr& in) { tracker.Step(in); };
            }
            while (cpu.pc != RETURN_SENTINEL)
            {
                if (++result.steps > options.max_steps)
                {
                    throw m68k::Error(cpu.pc, IdName(id) + " ran " + std::to_string(options.max_steps) + " steps");
                }
                bus.current_pc = cpu.pc;
                if (options.trace)
                {
                    result.trace.push_back(cpu.pc);
                }
                cpu.Step();
            }
            if (cpu.a[7] != ram::STACK_TOP)
            {
                throw m68k::Error(cpu.pc, IdName(id) + " returned with the stack unbalanced");
            }
            result.met = cpu.Flag(m68k::CCR_C);
            // Only the compares a conditional branch acts on (not _notMet's tst.b d0, say)
            std::erase_if(result.hints, [&](const Hint& h) {
                const m68k::Instr& compare = decoded.at(h.pc);
                const auto next = decoded.find(h.pc + compare.length);
                return next == decoded.end() ||
                       (next->second.op != m68k::Op::BCC && next->second.op != m68k::Op::DBCC && next->second.op != m68k::Op::SCC);
            });
            std::sort(result.reads.begin(), result.reads.end());
            result.reads.erase(std::unique(result.reads.begin(), result.reads.end()), result.reads.end());
            return result;
        }

    private:
        std::vector<uint8_t> rom;
        std::string release;
        m68k::Program program; // used only while analysing
        std::unordered_map<uint32_t, m68k::Instr> decoded;
        Analysis analysis;

        static void CheckId(int id)
        {
            if (id < 0 || id >= CONDITION_COUNT)
            {
                throw std::out_of_range("condition id " + std::to_string(id) + " (the game's are $00-$8B)");
            }
        }

        // The decoded instructions, read-only (so runs can share them across threads): a run
        // may only execute what the analysis reached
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

        uint16_t Word(uint32_t address) const
        {
            return static_cast<uint16_t>((rom.at(address) << 8) | rom.at(address + 1));
        }
        const m68k::Instr& Decode(uint32_t address)
        {
            const auto found = decoded.find(address);
            if (found != decoded.end())
            {
                return found->second;
            }
            const m68k::Instr& in = program.At(address);
            ++analysis.mnemonics[std::string(m68k::Mnemonic(in.op)) +
                                 (in.op == m68k::Op::BCC   ? std::string(m68k::ConditionName(in.cond))
                                  : in.op == m68k::Op::DBCC ? std::string(in.cond == 1 ? "f" : m68k::ConditionName(in.cond))
                                  : in.size ? std::string(".") + (in.size == 1 ? "b" : in.size == 2 ? "w" : "l")
                                            : std::string())];
            return decoded.emplace(address, in).first->second;
        }

        void Fail(const std::string& what) const
        {
            throw std::runtime_error((release.empty() ? std::string() : release + ": ") + what);
        }

        // Walks code from `root`: its own instructions (calls and traps are recorded, not
        // followed). Returns the instruction addresses.
        std::vector<uint32_t> Walk(uint32_t root, std::vector<uint32_t>& calls, std::set<uint32_t>& inline_words)
        {
            std::vector<uint32_t> code;
            std::set<uint32_t> seen;
            std::vector<uint32_t> work{root};
            while (!work.empty())
            {
                const uint32_t pc = work.back();
                work.pop_back();
                if (!seen.insert(pc).second)
                {
                    continue;
                }
                if (pc >= rom.size())
                {
                    Fail("code at " + m68k::Hex(pc, 6) + " is outside the ROM");
                }
                const m68k::Instr& in = Decode(pc);
                code.push_back(pc);
                const uint32_t next = pc + in.length;
                uint32_t target = 0;
                switch (in.GetFlow())
                {
                case m68k::Flow::NEXT:
                    work.push_back(next);
                    break;
                case m68k::Flow::COND_BRANCH:
                    in.StaticTarget(target);
                    work.push_back(target);
                    work.push_back(next);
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
                    calls.push_back(target);
                    work.push_back(next);
                    break;
                case m68k::Flow::JUMP:
                    if (!in.StaticTarget(target))
                    {
                        Fail("computed jump at " + m68k::Hex(pc, 6) + ": " + m68k::Disassemble(in));
                    }
                    work.push_back(target);
                    break;
                case m68k::Flow::RETURN:
                    break;
                case m68k::Flow::TRAP:
                {
                    // Only trap #0 is understood: its handler reads the word after the trap and
                    // returns past it (startup.asm:276-280)
                    if (in.data != 0)
                    {
                        Fail("trap #" + std::to_string(in.data) + " at " + m68k::Hex(pc, 6) + " (only trap #0 is modelled)");
                    }
                    calls.push_back(Long(static_cast<uint32_t>(32 + in.data) * 4) & 0xFFFFFF);
                    inline_words.insert(next);
                    work.push_back(next + 2);
                    break;
                }
                }
            }
            std::sort(code.begin(), code.end());
            return code;
        }
        uint32_t Long(uint32_t address) const
        {
            return (static_cast<uint32_t>(Word(address)) << 16) | Word(address + 2);
        }

        void Analyse()
        {
            if (rom.size() < 0x20000)
            {
                Fail("the ROM is too small (" + std::to_string(rom.size()) + " bytes)");
            }
            // ProcessTriggerAction: andi.w #$00FF,d0; lsl.w #2,d0; jmp table(pc,d0.w)
            static const uint16_t dispatch[] = {0x0240, 0x00FF, 0xE548, 0x4EFB, 0x0002};
            for (int i = 0; i < 5; ++i)
            {
                if (Word(PROCESS_TRIGGER_ACTION + static_cast<uint32_t>(i) * 2) != dispatch[i])
                {
                    Fail("ProcessTriggerAction at $10CFE is not the game's (andi.w #$FF,d0; lsl.w #2,d0; jmp (pc,d0.w))");
                }
            }
            const m68k::Instr& andi = Decode(PROCESS_TRIGGER_ACTION);
            const m68k::Instr& lsl = Decode(andi.pc + andi.length);
            const m68k::Instr& jmp = Decode(lsl.pc + lsl.length);
            analysis.table = jmp.dst.value;
            std::set<uint32_t> inline_words;
            std::set<uint32_t> table_bytes;
            for (int id = 0; id < TABLE_ENTRIES; ++id)
            {
                const uint32_t at = analysis.table + static_cast<uint32_t>(id) * 4;
                const m68k::Instr& entry = Decode(at);
                if (entry.op != m68k::Op::BRA || entry.length != 4)
                {
                    Fail("jump table entry " + m68k::Hex(static_cast<uint32_t>(id), 2) + " at " + m68k::Hex(at, 6) +
                         " is not a bra.w");
                }
                analysis.entries.push_back(entry.target);
                for (uint32_t b = 0; b < 4; ++b)
                {
                    table_bytes.insert(at + b);
                }
            }
            analysis.dead_target = analysis.entries[CONDITION_COUNT];
            for (int id = CONDITION_COUNT; id < TABLE_ENTRIES; ++id)
            {
                if (analysis.entries[static_cast<size_t>(id)] != analysis.dead_target)
                {
                    Fail("dead entries $8C-$90 don't share one target");
                }
            }

            std::set<uint32_t> callee_roots;
            std::set<uint32_t> handler_code;
            for (int id = 0; id < CONDITION_COUNT; ++id)
            {
                HandlerInfo info;
                info.id = id;
                info.entry = analysis.entries[static_cast<size_t>(id)];
                if (info.entry == analysis.dead_target)
                {
                    Fail(IdName(id) + " targets the dead entries' routine");
                }
                std::vector<uint32_t> calls;
                info.code = Walk(info.entry, calls, inline_words);
                std::sort(calls.begin(), calls.end());
                calls.erase(std::unique(calls.begin(), calls.end()), calls.end());
                info.callees = calls;
                for (uint32_t pc : info.code)
                {
                    handler_code.insert(pc);
                    const m68k::Instr& in = decoded.at(pc);
                    if (in.op == m68k::Op::BCC || in.op == m68k::Op::DBCC)
                    {
                        info.branch_sites.push_back(pc);
                    }
                    for (const m68k::Ea* ea : {&in.src, &in.dst})
                    {
                        if (ea->mode == m68k::Mode::IMM && in.op != m68k::Op::ADDQ && in.op != m68k::Op::SUBQ &&
                            in.op != m68k::Op::LSL && in.op != m68k::Op::LSR && in.op != m68k::Op::ASL &&
                            in.op != m68k::Op::ASR && in.op != m68k::Op::ROL && in.op != m68k::Op::ROR && ea == &in.src)
                        {
                            const bool bit_number = in.op == m68k::Op::BTST || in.op == m68k::Op::BSET ||
                                                    in.op == m68k::Op::BCLR || in.op == m68k::Op::BCHG;
                            info.immediates.emplace_back(bit_number ? 1 : in.size,
                                                         bit_number ? (1u << (ea->value & 7)) : ea->value);
                        }
                        if ((ea->mode == m68k::Mode::ABS_L || ea->mode == m68k::Mode::ABS_W) &&
                            Ram::Contains(ea->value) && in.op != m68k::Op::JSR && in.op != m68k::Op::JMP)
                        {
                            info.ram_addresses.push_back(ea->value & 0xFFFFFF);
                        }
                    }
                }
                for (uint32_t c : calls)
                {
                    callee_roots.insert(c);
                }
                analysis.handlers.push_back(std::move(info));
            }
            // The callees, and theirs
            std::vector<uint32_t> pending(callee_roots.begin(), callee_roots.end());
            while (!pending.empty())
            {
                const uint32_t root = pending.back();
                pending.pop_back();
                if (analysis.callees.count(root))
                {
                    continue;
                }
                std::vector<uint32_t> calls;
                const std::vector<uint32_t> code = Walk(root, calls, inline_words);
                analysis.callees[root] = static_cast<uint32_t>(code.size());
                for (uint32_t pc : code)
                {
                    analysis.callee_code.insert(pc);
                    const m68k::Instr& in = decoded.at(pc);
                    if (in.op == m68k::Op::BCC || in.op == m68k::Op::DBCC)
                    {
                        analysis.callee_branch_sites.insert(pc);
                    }
                }
                for (uint32_t c : calls)
                {
                    if (!analysis.callees.count(c))
                    {
                        pending.push_back(c);
                    }
                }
            }
            // Every byte of the handlers' region is the dispatch, the table, an instruction or a
            // trap's inline word: report what isn't
            std::set<uint32_t> covered = table_bytes;
            for (uint32_t pc = PROCESS_TRIGGER_ACTION; pc < analysis.table; ++pc)
            {
                covered.insert(pc);
            }
            for (uint32_t pc : handler_code)
            {
                const m68k::Instr& in = decoded.at(pc);
                analysis.region_end = std::max(analysis.region_end, pc + in.length);
                for (uint32_t b = 0; b < in.length; ++b)
                {
                    covered.insert(pc + b);
                }
            }
            for (uint32_t w : inline_words)
            {
                covered.insert(w);
                covered.insert(w + 1);
                if (w >= PROCESS_TRIGGER_ACTION && w + 2 > analysis.region_end && handler_code.count(w - 2))
                {
                    analysis.region_end = w + 2;
                }
            }
            for (uint32_t pc = analysis.region_start; pc < analysis.region_end;)
            {
                if (covered.count(pc))
                {
                    ++pc;
                    continue;
                }
                const uint32_t start = pc;
                while (pc < analysis.region_end && !covered.count(pc))
                {
                    ++pc;
                }
                analysis.region_gaps.emplace_back(start, pc);
            }
            analysis.instruction_count = decoded.size();
        }
    };

    // A run without keeping an Oracle (analyses the ROM each call: prefer Oracle for many runs)
    inline Result RunCondition(const std::vector<uint8_t>& rom, int id, const RamState& state, const RunOptions& options = {})
    {
        const Oracle oracle(rom);
        return oracle.Run(id, state, options);
    }
} // namespace cond_oracle
