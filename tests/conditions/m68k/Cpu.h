// tests/conditions/m68k/Cpu.h: a small hand-written 68000 interpreter, the core of the
// WaitForCondition oracle (ConditionOracle.h). It runs the game's own bytes: the 140 trigger
// handlers (code/scripthandling/triggeractions.asm), their dispatch (triggeractionjumptable.asm),
// and what they call (GetItemQtyAndMaxQty, CheckIfChestOpened, HideSprite through their jump
// stubs, the trap #0 sound handler in system/startup.asm:276-294).
//
// Written from the M68000 Programmer's Reference Manual (Motorola M68000PM/AD), user-level
// integer instructions only. It decodes an instruction completely before running it, and any
// encoding it does not implement (BCD, ADDX/SUBX/NEGX, the ROX rotates, MOVEP, CHK, MOVE USP,
// TAS, STOP/RESET/RTR/TRAPV, line A/F, 68010+ forms) throws m68k::Unsupported naming the
// address and the opcode word: the oracle never guesses. LINK and UNLK, the stack frames of
// DisplayIslandMap and the title's loc_399CC (the static screens' oracle), are implemented. ConditionOracle.h's Analyse decodes
// every instruction reachable from ProcessTriggerAction's table in a ROM, so an instruction this
// core lacks fails there, before anything runs.
//
// Timing, interrupts, the bus error, privilege and the trace mode are not modelled: the handlers
// run in supervisor mode (as the game does) on one stack, a7. A word or long access at an odd
// address throws (the 68000's address error), as does a divide by zero (the zero divide trap).
// The SR moves (move sr,<ea>, move <ea>,ccr/sr, ori/andi/eori #,sr) only change the register:
// an interrupt mask written there masks nothing, there being no interrupts.
//
// Header-only, C++20, standard library only. No engine or liblandstalker code.
#pragma once

#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <functional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace m68k
{
    inline uint32_t SizeMask(int size)
    {
        return size == 1 ? 0xFFu : size == 2 ? 0xFFFFu : 0xFFFFFFFFu;
    }
    inline uint32_t SignBit(int size)
    {
        return size == 1 ? 0x80u : size == 2 ? 0x8000u : 0x80000000u;
    }
    inline uint32_t SignExtend(uint32_t value, int size)
    {
        if (size == 1)
        {
            return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(value & 0xFF)));
        }
        if (size == 2)
        {
            return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(value & 0xFFFF)));
        }
        return value;
    }
    inline std::string Hex(uint32_t value, int digits = 0)
    {
        char buffer[16];
        if (digits > 0)
        {
            std::snprintf(buffer, sizeof(buffer), "$%0*X", digits, value);
        }
        else
        {
            std::snprintf(buffer, sizeof(buffer), "$%X", value);
        }
        return buffer;
    }

    // Anything the run can't do faithfully
    class Error : public std::runtime_error
    {
    public:
        Error(uint32_t pc_, const std::string& what) : std::runtime_error(Hex(pc_, 6) + ": " + what), pc(pc_) {}
        uint32_t pc;
    };
    // An opcode this core does not implement
    class Unsupported : public Error
    {
    public:
        Unsupported(uint32_t pc_, uint16_t opcode_, const std::string& why)
            : Error(pc_, "unsupported opcode " + Hex(opcode_, 4) + " (" + why + ")"), opcode(opcode_)
        {
        }
        uint16_t opcode;
    };

    // The memory the core runs against. Code is fetched only through Fetch (the ROM).
    class Bus
    {
    public:
        virtual ~Bus() = default;
        virtual uint32_t Read(uint32_t address, int size) = 0;
        virtual void Write(uint32_t address, int size, uint32_t value) = 0;
    };

    enum class Mode : uint8_t
    {
        DREG,
        AREG,
        IND,
        POSTINC,
        PREDEC,
        DISP,
        INDEX,
        ABS_W,
        ABS_L,
        PC_DISP,
        PC_INDEX,
        IMM
    };

    // An effective address as decoded. For ABS_W/ABS_L/PC_DISP `value` is the address; for
    // PC_INDEX the base (extension word's address + d8); for IMM the operand.
    struct Ea
    {
        Mode mode = Mode::DREG;
        uint8_t reg = 0;
        int32_t disp = 0;
        uint8_t index_reg = 0; // 0-7 Dn, 8-15 An
        bool index_long = false;
        uint32_t value = 0;

        bool IsMemory() const
        {
            return mode != Mode::DREG && mode != Mode::AREG && mode != Mode::IMM;
        }
    };

    enum class Op : uint8_t
    {
        ORI, ANDI, SUBI, ADDI, EORI, CMPI,
        ORI_CCR, ANDI_CCR, EORI_CCR,
        BTST, BCHG, BCLR, BSET,
        MOVE, MOVEA, MOVEQ,
        CLR, NEG, NOT, TST,
        LEA, PEA, MOVEM_RM, MOVEM_MR, EXT, SWAP,
        JSR, JMP, RTS, RTE, NOP, TRAP,
        ADDQ, SUBQ, SCC, DBCC, BCC, BRA, BSR,
        OR, AND, EOR, SUB, SUBA, ADD, ADDA, CMP, CMPA, EXG, MULU, MULS,
        ASL, ASR, LSL, LSR, ROL, ROR,
        DIVU, DIVS, MOVE_FROM_SR, MOVE_TO_CCR, MOVE_TO_SR, ORI_SR, ANDI_SR, EORI_SR,
        LINK, UNLK
    };

    inline const char* Mnemonic(Op op)
    {
        static const char* const names[] = {
            "ori", "andi", "subi", "addi", "eori", "cmpi",
            "ori", "andi", "eori",
            "btst", "bchg", "bclr", "bset",
            "move", "movea", "moveq",
            "clr", "neg", "not", "tst",
            "lea", "pea", "movem", "movem", "ext", "swap",
            "jsr", "jmp", "rts", "rte", "nop", "trap",
            "addq", "subq", "s", "db", "b", "bra", "bsr",
            "or", "and", "eor", "sub", "suba", "add", "adda", "cmp", "cmpa", "exg", "mulu", "muls",
            "asl", "asr", "lsl", "lsr", "rol", "ror",
            "divu", "divs", "move", "move", "move", "ori", "andi", "eori",
            "link", "unlk"};
        return names[static_cast<int>(op)];
    }
    inline const char* ConditionName(int cond)
    {
        static const char* const names[] = {"t", "f", "hi", "ls", "cc", "cs", "ne", "eq",
                                            "vc", "vs", "pl", "mi", "ge", "lt", "gt", "le"};
        return names[cond & 15];
    }

    // How control leaves an instruction, for the static walk
    enum class Flow : uint8_t
    {
        NEXT,        // falls through
        COND_BRANCH, // Bcc / DBcc: target and fall through
        BRANCH,      // BRA: target only
        CALL,        // BSR / JSR: target, then returns to the next instruction
        JUMP,        // JMP: target only (may be computed)
        RETURN,      // RTS / RTE
        TRAP         // TRAP #n: the vector's handler, then the next instruction
    };

    struct Instr
    {
        uint32_t pc = 0;
        uint16_t opcode = 0;
        uint8_t length = 0; // bytes, opcode and extension words
        Op op = Op::NOP;
        uint8_t size = 0;   // 1, 2, 4 (0: none)
        Ea src, dst;
        uint8_t cond = 0;   // Bcc/DBcc/Scc
        uint32_t target = 0; // Bcc/BRA/BSR/DBcc
        uint16_t reglist = 0; // MOVEM, as encoded
        uint8_t reg = 0;    // DBcc's counter
        int32_t data = 0;   // TRAP vector

        Flow GetFlow() const
        {
            switch (op)
            {
            case Op::BCC:
            case Op::DBCC:
                return Flow::COND_BRANCH;
            case Op::BRA:
                return Flow::BRANCH;
            case Op::BSR:
            case Op::JSR:
                return Flow::CALL;
            case Op::JMP:
                return Flow::JUMP;
            case Op::RTS:
            case Op::RTE:
                return Flow::RETURN;
            case Op::TRAP:
                return Flow::TRAP;
            default:
                return Flow::NEXT;
            }
        }
        // The target of a branch, call or jump known without running it
        bool StaticTarget(uint32_t& out) const
        {
            switch (op)
            {
            case Op::BCC:
            case Op::DBCC:
            case Op::BRA:
            case Op::BSR:
                out = target;
                return true;
            case Op::JSR:
            case Op::JMP:
                if (dst.mode == Mode::ABS_W || dst.mode == Mode::ABS_L || dst.mode == Mode::PC_DISP)
                {
                    out = dst.value & 0xFFFFFF;
                    return true;
                }
                return false;
            default:
                return false;
            }
        }
    };

    // ---------------------------------------------------------------------------------------
    // Decoding
    // ---------------------------------------------------------------------------------------

    // Decodes one instruction from code bytes (big-endian), reading through `fetch`
    class Decoder
    {
    public:
        explicit Decoder(std::function<uint16_t(uint32_t)> fetch_) : fetch(std::move(fetch_)) {}

        Instr Decode(uint32_t address)
        {
            if (address & 1)
            {
                throw Error(address, "instruction fetch at an odd address");
            }
            start = address;
            pc = address;
            Instr in;
            in.pc = address;
            in.opcode = Next();
            DecodeInto(in);
            in.length = static_cast<uint8_t>(pc - start);
            return in;
        }

    private:
        std::function<uint16_t(uint32_t)> fetch;
        uint32_t start = 0;
        uint32_t pc = 0;

        uint16_t Next()
        {
            const uint16_t word = fetch(pc);
            pc += 2;
            return word;
        }
        [[noreturn]] void Bad(uint16_t opcode, const std::string& why) const
        {
            throw Unsupported(start, opcode, why);
        }

        Ea DecodeEa(uint16_t opcode, int mode, int reg, int size)
        {
            Ea ea;
            ea.reg = static_cast<uint8_t>(reg);
            switch (mode)
            {
            case 0:
                ea.mode = Mode::DREG;
                return ea;
            case 1:
                ea.mode = Mode::AREG;
                return ea;
            case 2:
                ea.mode = Mode::IND;
                return ea;
            case 3:
                ea.mode = Mode::POSTINC;
                return ea;
            case 4:
                ea.mode = Mode::PREDEC;
                return ea;
            case 5:
                ea.mode = Mode::DISP;
                ea.disp = static_cast<int16_t>(Next());
                return ea;
            case 6:
                ea.mode = Mode::INDEX;
                DecodeBrief(ea);
                return ea;
            default:
                break;
            }
            switch (reg)
            {
            case 0:
                ea.mode = Mode::ABS_W;
                ea.value = SignExtend(Next(), 2);
                return ea;
            case 1:
            {
                ea.mode = Mode::ABS_L;
                const uint32_t high = Next();
                ea.value = (high << 16) | Next();
                return ea;
            }
            case 2:
            {
                ea.mode = Mode::PC_DISP;
                const uint32_t base = pc;
                ea.disp = static_cast<int16_t>(Next());
                ea.value = base + static_cast<uint32_t>(ea.disp);
                return ea;
            }
            case 3:
            {
                ea.mode = Mode::PC_INDEX;
                const uint32_t base = pc;
                DecodeBrief(ea);
                ea.value = base + static_cast<uint32_t>(ea.disp);
                return ea;
            }
            case 4:
            {
                ea.mode = Mode::IMM;
                if (size == 4)
                {
                    const uint32_t high = Next();
                    ea.value = (high << 16) | Next();
                }
                else if (size == 2)
                {
                    ea.value = Next();
                }
                else if (size == 1)
                {
                    ea.value = Next() & 0xFF;
                }
                else
                {
                    Bad(opcode, "immediate operand without a size");
                }
                return ea;
            }
            default:
                Bad(opcode, "addressing mode 7/" + std::to_string(reg));
            }
        }
        void DecodeBrief(Ea& ea)
        {
            const uint16_t ext = Next();
            if (ext & 0x0100)
            {
                Bad(ext, "68020 full extension word");
            }
            ea.index_reg = static_cast<uint8_t>((ext >> 12) & 15); // bit 15 = A, so 8-15 = An
            ea.index_long = (ext & 0x0800) != 0;
            ea.disp = static_cast<int8_t>(ext & 0xFF);
        }

        // Addressing-mode categories (PRM table 2-4)
        static bool IsData(const Ea& ea)
        {
            return ea.mode != Mode::AREG;
        }
        static bool IsAlterable(const Ea& ea)
        {
            return ea.mode != Mode::PC_DISP && ea.mode != Mode::PC_INDEX && ea.mode != Mode::IMM;
        }
        static bool IsDataAlterable(const Ea& ea)
        {
            return IsData(ea) && IsAlterable(ea);
        }
        static bool IsMemoryAlterable(const Ea& ea)
        {
            return ea.IsMemory() && IsAlterable(ea);
        }
        static bool IsControl(const Ea& ea)
        {
            return ea.mode == Mode::IND || ea.mode == Mode::DISP || ea.mode == Mode::INDEX || ea.mode == Mode::ABS_W ||
                   ea.mode == Mode::ABS_L || ea.mode == Mode::PC_DISP || ea.mode == Mode::PC_INDEX;
        }
        static Ea DReg(int n)
        {
            Ea ea;
            ea.mode = Mode::DREG;
            ea.reg = static_cast<uint8_t>(n);
            return ea;
        }
        static Ea AReg(int n)
        {
            Ea ea;
            ea.mode = Mode::AREG;
            ea.reg = static_cast<uint8_t>(n);
            return ea;
        }
        static Ea Imm(uint32_t value)
        {
            Ea ea;
            ea.mode = Mode::IMM;
            ea.value = value;
            return ea;
        }
        static int SizeBits76(int bits)
        {
            return bits == 0 ? 1 : bits == 1 ? 2 : bits == 2 ? 4 : 0;
        }

        void DecodeInto(Instr& in)
        {
            const uint16_t op = in.opcode;
            const int mode = (op >> 3) & 7;
            const int reg = op & 7;
            const int reg9 = (op >> 9) & 7;
            switch (op >> 12)
            {
            case 0x0:
                DecodeGroup0(in, mode, reg, reg9);
                return;
            case 0x1:
            case 0x2:
            case 0x3:
            {
                const int size = (op >> 12) == 1 ? 1 : (op >> 12) == 3 ? 2 : 4;
                in.size = static_cast<uint8_t>(size);
                in.src = DecodeEa(op, mode, reg, size);
                const int dst_mode = (op >> 6) & 7;
                if (dst_mode == 1)
                {
                    if (size == 1)
                    {
                        Bad(op, "movea.b");
                    }
                    in.op = Op::MOVEA;
                    in.dst = AReg(reg9);
                    return;
                }
                if (size == 1 && in.src.mode == Mode::AREG)
                {
                    Bad(op, "move.b from An");
                }
                in.op = Op::MOVE;
                in.dst = DecodeEa(op, dst_mode, reg9, size);
                if (!IsDataAlterable(in.dst))
                {
                    Bad(op, "move to a non-alterable destination");
                }
                return;
            }
            case 0x4:
                DecodeGroup4(in, mode, reg, reg9);
                return;
            case 0x5:
            {
                const int size_bits = (op >> 6) & 3;
                if (size_bits == 3)
                {
                    in.cond = static_cast<uint8_t>((op >> 8) & 15);
                    if (mode == 1)
                    {
                        in.op = Op::DBCC;
                        in.reg = static_cast<uint8_t>(reg);
                        const uint32_t base = pc;
                        in.target = base + SignExtend(Next(), 2);
                        return;
                    }
                    in.op = Op::SCC;
                    in.size = 1;
                    in.dst = DecodeEa(op, mode, reg, 1);
                    if (!IsDataAlterable(in.dst))
                    {
                        Bad(op, "scc on a non-alterable operand");
                    }
                    return;
                }
                in.op = (op & 0x0100) ? Op::SUBQ : Op::ADDQ;
                in.size = static_cast<uint8_t>(SizeBits76(size_bits));
                in.src = Imm(reg9 == 0 ? 8 : static_cast<uint32_t>(reg9));
                in.dst = DecodeEa(op, mode, reg, in.size);
                if (!IsAlterable(in.dst) || (in.dst.mode == Mode::AREG && in.size == 1))
                {
                    Bad(op, "addq/subq operand");
                }
                return;
            }
            case 0x6:
            {
                const int cond = (op >> 8) & 15;
                const uint32_t base = pc;
                int32_t disp = static_cast<int8_t>(op & 0xFF);
                if ((op & 0xFF) == 0)
                {
                    disp = static_cast<int16_t>(Next());
                }
                else if ((op & 0xFF) == 0xFF)
                {
                    Bad(op, "68020 long branch");
                }
                in.target = base + static_cast<uint32_t>(disp);
                in.cond = static_cast<uint8_t>(cond);
                in.op = cond == 0 ? Op::BRA : cond == 1 ? Op::BSR : Op::BCC;
                return;
            }
            case 0x7:
                if (op & 0x0100)
                {
                    Bad(op, "line 7 with bit 8 set");
                }
                in.op = Op::MOVEQ;
                in.size = 4;
                in.src = Imm(SignExtend(op & 0xFF, 1));
                in.dst = DReg(reg9);
                return;
            case 0x8:
            case 0x9:
            case 0xB:
            case 0xC:
            case 0xD:
                DecodeArith(in, mode, reg, reg9);
                return;
            case 0xE:
                DecodeShift(in, mode, reg, reg9);
                return;
            default:
                Bad(op, "line A/F");
            }
        }

        void DecodeGroup0(Instr& in, int mode, int reg, int reg9)
        {
            const uint16_t op = in.opcode;
            if (op & 0x0100)
            {
                if (mode == 1)
                {
                    Bad(op, "movep");
                }
                // Dynamic bit operation: bit number in Dn
                static const Op kinds[] = {Op::BTST, Op::BCHG, Op::BCLR, Op::BSET};
                in.op = kinds[(op >> 6) & 3];
                in.src = DReg(reg9);
                in.dst = DecodeEa(op, mode, reg, 1);
                in.size = in.dst.mode == Mode::DREG ? 4 : 1;
                if (in.op == Op::BTST ? !IsData(in.dst) : !IsDataAlterable(in.dst))
                {
                    Bad(op, "bit operation operand");
                }
                return;
            }
            const int kind = (op >> 9) & 7;
            if (kind == 4)
            {
                // Static bit operation: bit number in the extension word
                static const Op kinds[] = {Op::BTST, Op::BCHG, Op::BCLR, Op::BSET};
                in.op = kinds[(op >> 6) & 3];
                const uint16_t ext = Next();
                if (ext & 0xFF00)
                {
                    Bad(op, "static bit number with high bits set");
                }
                in.src = Imm(ext & 0xFF);
                in.dst = DecodeEa(op, mode, reg, 1);
                in.size = in.dst.mode == Mode::DREG ? 4 : 1;
                if (in.dst.mode == Mode::IMM || (in.op == Op::BTST ? !IsData(in.dst) : !IsDataAlterable(in.dst)))
                {
                    Bad(op, "bit operation operand");
                }
                return;
            }
            const int size_bits = (op >> 6) & 3;
            if (kind == 7 || size_bits == 3)
            {
                Bad(op, "group 0 encoding");
            }
            static const Op ops[] = {Op::ORI, Op::ANDI, Op::SUBI, Op::ADDI, Op::NOP, Op::EORI, Op::CMPI, Op::NOP};
            if (mode == 7 && reg == 4)
            {
                // To CCR (byte) or SR (word, privileged)
                if ((size_bits != 0 && size_bits != 1) || (kind != 0 && kind != 1 && kind != 5))
                {
                    Bad(op, "immediate to CCR/SR");
                }
                if (size_bits == 1)
                {
                    in.op = kind == 0 ? Op::ORI_SR : kind == 1 ? Op::ANDI_SR : Op::EORI_SR;
                    in.size = 2;
                    in.src = Imm(Next());
                    return;
                }
                in.op = kind == 0 ? Op::ORI_CCR : kind == 1 ? Op::ANDI_CCR : Op::EORI_CCR;
                in.size = 1;
                in.src = Imm(Next() & 0xFF);
                return;
            }
            in.op = ops[kind];
            in.size = static_cast<uint8_t>(SizeBits76(size_bits));
            in.src = DecodeEa(op, 7, 4, in.size);
            in.dst = DecodeEa(op, mode, reg, in.size);
            if (in.op == Op::CMPI ? (in.dst.mode == Mode::AREG || in.dst.mode == Mode::IMM) : !IsDataAlterable(in.dst))
            {
                Bad(op, "immediate operation operand");
            }
        }

        void DecodeGroup4(Instr& in, int mode, int reg, int reg9)
        {
            const uint16_t op = in.opcode;
            switch (op)
            {
            case 0x4E71:
                in.op = Op::NOP;
                return;
            case 0x4E73:
                in.op = Op::RTE;
                return;
            case 0x4E75:
                in.op = Op::RTS;
                return;
            default:
                break;
            }
            if ((op & 0xFFF0) == 0x4E40)
            {
                in.op = Op::TRAP;
                in.data = op & 15;
                return;
            }
            if ((op & 0xFFF0) == 0x4E50)
            {
                // LINK An,#d16 ($4E50-$4E57) and UNLK An ($4E58-$4E5F); flags unaffected
                in.dst = AReg(op & 7);
                if (op & 8)
                {
                    in.op = Op::UNLK;
                    return;
                }
                in.op = Op::LINK;
                in.size = 2;
                in.src = Imm(SignExtend(Next(), 2));
                return;
            }
            if ((op & 0xFFC0) == 0x4E80 || (op & 0xFFC0) == 0x4EC0)
            {
                in.op = (op & 0x0040) ? Op::JMP : Op::JSR;
                in.dst = DecodeEa(op, mode, reg, 0);
                if (!IsControl(in.dst))
                {
                    Bad(op, "jsr/jmp operand");
                }
                return;
            }
            if ((op & 0xF1C0) == 0x41C0)
            {
                in.op = Op::LEA;
                in.size = 4;
                in.src = DecodeEa(op, mode, reg, 0);
                in.dst = AReg(reg9);
                if (!IsControl(in.src))
                {
                    Bad(op, "lea operand");
                }
                return;
            }
            if ((op & 0xF1C0) == 0x4180)
            {
                Bad(op, "chk");
            }
            const int size_bits = (op >> 6) & 3;
            if ((op & 0xFFC0) == 0x40C0)
            {
                // MOVE from SR (a word)
                in.op = Op::MOVE_FROM_SR;
                in.size = 2;
                in.dst = DecodeEa(op, mode, reg, 2);
                if (!IsDataAlterable(in.dst))
                {
                    Bad(op, "move from sr operand");
                }
                return;
            }
            if ((op & 0xFFC0) == 0x44C0 || (op & 0xFFC0) == 0x46C0)
            {
                // MOVE to CCR (the source word's low byte) or to SR (the word)
                in.op = (op & 0x0200) ? Op::MOVE_TO_SR : Op::MOVE_TO_CCR;
                in.size = 2;
                in.src = DecodeEa(op, mode, reg, 2);
                if (!IsData(in.src))
                {
                    Bad(op, "move to ccr/sr operand");
                }
                return;
            }
            switch (op & 0x0F00)
            {
            case 0x0200: // CLR
            case 0x0400: // NEG (MOVE to CCR when size bits are 3)
            case 0x0600: // NOT (MOVE to SR)
                if (size_bits == 3)
                {
                    Bad(op, "move to CCR/SR");
                }
                in.op = (op & 0x0F00) == 0x0200 ? Op::CLR : (op & 0x0F00) == 0x0400 ? Op::NEG : Op::NOT;
                in.size = static_cast<uint8_t>(SizeBits76(size_bits));
                in.dst = DecodeEa(op, mode, reg, in.size);
                if (!IsDataAlterable(in.dst))
                {
                    Bad(op, "clr/neg/not operand");
                }
                return;
            case 0x0A00: // TST (TAS / ILLEGAL when size bits are 3)
                if (size_bits == 3)
                {
                    Bad(op, "tas/illegal");
                }
                in.op = Op::TST;
                in.size = static_cast<uint8_t>(SizeBits76(size_bits));
                in.dst = DecodeEa(op, mode, reg, in.size);
                if (!IsDataAlterable(in.dst))
                {
                    Bad(op, "tst operand (68020 forms)");
                }
                return;
            case 0x0800:
                if (size_bits == 1)
                {
                    if (mode == 0)
                    {
                        in.op = Op::SWAP;
                        in.size = 4;
                        in.dst = DReg(reg);
                        return;
                    }
                    in.op = Op::PEA;
                    in.size = 4;
                    in.src = DecodeEa(op, mode, reg, 0);
                    if (!IsControl(in.src))
                    {
                        Bad(op, "pea operand");
                    }
                    return;
                }
                if (size_bits >= 2)
                {
                    if (mode == 0)
                    {
                        in.op = Op::EXT;
                        in.size = size_bits == 2 ? 2 : 4;
                        in.dst = DReg(reg);
                        return;
                    }
                    in.op = Op::MOVEM_RM;
                    in.size = size_bits == 2 ? 2 : 4;
                    in.reglist = Next();
                    in.dst = DecodeEa(op, mode, reg, 0);
                    if (!(in.dst.mode == Mode::PREDEC || (IsControl(in.dst) && IsAlterable(in.dst))))
                    {
                        Bad(op, "movem register-to-memory operand");
                    }
                    return;
                }
                Bad(op, "nbcd");
            case 0x0C00:
                if (size_bits >= 2)
                {
                    in.op = Op::MOVEM_MR;
                    in.size = size_bits == 2 ? 2 : 4;
                    in.reglist = Next();
                    in.src = DecodeEa(op, mode, reg, 0);
                    if (!(in.src.mode == Mode::POSTINC || IsControl(in.src)))
                    {
                        Bad(op, "movem memory-to-register operand");
                    }
                    return;
                }
                Bad(op, "68020 mul/div long");
            default:
                Bad(op, "group 4 encoding");
            }
        }

        void DecodeArith(Instr& in, int mode, int reg, int reg9)
        {
            const uint16_t op = in.opcode;
            const int line = op >> 12;
            const int size_bits = (op >> 6) & 3;
            const bool to_ea = (op & 0x0100) != 0;
            if (size_bits == 3)
            {
                switch (line)
                {
                case 0x8:
                    in.op = to_ea ? Op::DIVS : Op::DIVU;
                    in.size = 2;
                    in.src = DecodeEa(op, mode, reg, 2);
                    in.dst = DReg(reg9);
                    if (!IsData(in.src))
                    {
                        Bad(op, "div operand");
                    }
                    return;
                case 0xC:
                    in.op = to_ea ? Op::MULS : Op::MULU;
                    in.size = 2;
                    in.src = DecodeEa(op, mode, reg, 2);
                    in.dst = DReg(reg9);
                    if (!IsData(in.src))
                    {
                        Bad(op, "mul operand");
                    }
                    return;
                default:
                    // SUBA / CMPA / ADDA
                    in.op = line == 0x9 ? Op::SUBA : line == 0xB ? Op::CMPA : Op::ADDA;
                    in.size = to_ea ? 4 : 2;
                    in.src = DecodeEa(op, mode, reg, in.size);
                    in.dst = AReg(reg9);
                    return;
                }
            }
            const int size = SizeBits76(size_bits);
            in.size = static_cast<uint8_t>(size);
            if (to_ea && (mode == 0 || mode == 1))
            {
                // SBCD/ABCD/SUBX/ADDX/CMPM/EXG; EOR Dn,Dn is mode 0
                if (line == 0xB && mode == 0)
                {
                    in.op = Op::EOR;
                    in.src = DReg(reg9);
                    in.dst = DReg(reg);
                    return;
                }
                if (line == 0xB)
                {
                    // CMPM (Ay)+,(Ax)+: a CMP of two postincrements, the source's read first
                    in.op = Op::CMP;
                    in.src = DecodeEa(op, 3, reg, size);
                    in.dst = DecodeEa(op, 3, reg9, size);
                    return;
                }
                if (line == 0xC)
                {
                    const int exg = (op >> 3) & 0x1F;
                    if (exg == 0x08 || exg == 0x09 || exg == 0x11)
                    {
                        in.op = Op::EXG;
                        in.size = 4;
                        in.src = exg == 0x09 ? AReg(reg9) : DReg(reg9);
                        in.dst = exg == 0x08 ? DReg(reg) : AReg(reg);
                        return;
                    }
                }
                Bad(op, "abcd/sbcd/addx/subx");
            }
            switch (line)
            {
            case 0x8:
                in.op = Op::OR;
                break;
            case 0x9:
                in.op = Op::SUB;
                break;
            case 0xB:
                in.op = to_ea ? Op::EOR : Op::CMP;
                break;
            case 0xC:
                in.op = Op::AND;
                break;
            default:
                in.op = Op::ADD;
                break;
            }
            const Ea ea = DecodeEa(op, mode, reg, size);
            if (to_ea)
            {
                in.src = DReg(reg9);
                in.dst = ea;
                if (!IsMemoryAlterable(ea) && !(in.op == Op::EOR && ea.mode == Mode::DREG))
                {
                    Bad(op, "Dn,<ea> operand");
                }
            }
            else
            {
                in.src = ea;
                in.dst = DReg(reg9);
                if ((in.op == Op::OR || in.op == Op::AND) && !IsData(ea))
                {
                    Bad(op, "and/or from An");
                }
                if (ea.mode == Mode::AREG && size == 1)
                {
                    Bad(op, "byte operation on An");
                }
            }
        }

        void DecodeShift(Instr& in, int mode, int reg, int reg9)
        {
            const uint16_t op = in.opcode;
            const int size_bits = (op >> 6) & 3;
            const bool left = (op & 0x0100) != 0;
            int type;
            if (size_bits == 3)
            {
                // Memory shift by one, word
                if (op & 0x0800)
                {
                    Bad(op, "68020 bit field");
                }
                type = (op >> 9) & 3;
                in.size = 2;
                in.src = Imm(1);
                in.dst = DecodeEa(op, mode, reg, 2);
                if (!IsMemoryAlterable(in.dst))
                {
                    Bad(op, "memory shift operand");
                }
            }
            else
            {
                type = (op >> 3) & 3;
                in.size = static_cast<uint8_t>(SizeBits76(size_bits));
                in.src = (op & 0x0020) ? DReg(reg9) : Imm(reg9 == 0 ? 8 : static_cast<uint32_t>(reg9));
                in.dst = DReg(reg);
            }
            switch (type)
            {
            case 0:
                in.op = left ? Op::ASL : Op::ASR;
                return;
            case 1:
                in.op = left ? Op::LSL : Op::LSR;
                return;
            case 3:
                in.op = left ? Op::ROL : Op::ROR;
                return;
            default:
                Bad(op, "roxl/roxr");
            }
        }
    };

    // ---------------------------------------------------------------------------------------
    // Text, for messages and reports (Motorola syntax, close to the disassembly's)
    // ---------------------------------------------------------------------------------------

    inline std::string FormatEa(const Ea& ea, int size)
    {
        auto reg_name = [](int r) { return (r < 8 ? "d" : "a") + std::to_string(r & 7); };
        switch (ea.mode)
        {
        case Mode::DREG:
            return "d" + std::to_string(ea.reg);
        case Mode::AREG:
            return ea.reg == 7 ? "sp" : "a" + std::to_string(ea.reg);
        case Mode::IND:
            return "(a" + std::to_string(ea.reg) + ")";
        case Mode::POSTINC:
            return ea.reg == 7 ? "(sp)+" : "(a" + std::to_string(ea.reg) + ")+";
        case Mode::PREDEC:
            return ea.reg == 7 ? "-(sp)" : "-(a" + std::to_string(ea.reg) + ")";
        case Mode::DISP:
            return Hex(static_cast<uint32_t>(ea.disp) & 0xFFFF) + "(a" + std::to_string(ea.reg) + ")";
        case Mode::INDEX:
            return Hex(static_cast<uint32_t>(ea.disp) & 0xFF) + "(a" + std::to_string(ea.reg) + "," +
                   reg_name(ea.index_reg) + (ea.index_long ? ".l)" : ".w)");
        case Mode::ABS_W:
            return "(" + Hex(ea.value & 0xFFFF) + ").w";
        case Mode::ABS_L:
            return "(" + Hex(ea.value) + ").l";
        case Mode::PC_DISP:
            return Hex(ea.value & 0xFFFFFF) + "(pc)";
        case Mode::PC_INDEX:
            return Hex(ea.value & 0xFFFFFF) + "(pc," + reg_name(ea.index_reg) + (ea.index_long ? ".l)" : ".w)");
        case Mode::IMM:
            return "#" + Hex(ea.value & SizeMask(size == 0 ? 4 : size));
        }
        return "?";
    }

    inline std::string Disassemble(const Instr& in)
    {
        const char suffix = in.size == 1 ? 'b' : in.size == 2 ? 'w' : 'l';
        std::string text = Mnemonic(in.op);
        switch (in.op)
        {
        case Op::RTS:
        case Op::RTE:
        case Op::NOP:
            return text;
        case Op::LINK:
            return text + "\t" + FormatEa(in.dst, 4) + ",#" + (static_cast<int32_t>(in.src.value) < 0 ? "-" : "") +
                   Hex(static_cast<uint32_t>(std::abs(static_cast<int32_t>(in.src.value))));
        case Op::UNLK:
            return text + "\t" + FormatEa(in.dst, 4);
        case Op::TRAP:
            return text + "\t#" + Hex(static_cast<uint32_t>(in.data));
        case Op::BCC:
            return "b" + std::string(ConditionName(in.cond)) + "\t" + Hex(in.target);
        case Op::BRA:
        case Op::BSR:
            return text + "\t" + Hex(in.target);
        case Op::DBCC:
            return "db" + std::string(in.cond == 1 ? "f" : ConditionName(in.cond)) + "\td" + std::to_string(in.reg) +
                   "," + Hex(in.target);
        case Op::SCC:
            return "s" + std::string(ConditionName(in.cond)) + "\t" + FormatEa(in.dst, 1);
        case Op::JSR:
        case Op::JMP:
            return text + "\t" + FormatEa(in.dst, 4);
        case Op::LEA:
        case Op::PEA:
            return text + "\t" + FormatEa(in.src, 4) + (in.op == Op::LEA ? "," + FormatEa(in.dst, 4) : "");
        case Op::ORI_CCR:
        case Op::ANDI_CCR:
        case Op::EORI_CCR:
            return text + "\t#" + Hex(in.src.value) + ",ccr";
        case Op::ORI_SR:
        case Op::ANDI_SR:
        case Op::EORI_SR:
            return text + "\t#" + Hex(in.src.value) + ",sr";
        case Op::MOVE_FROM_SR:
            return text + "\tsr," + FormatEa(in.dst, 2);
        case Op::MOVE_TO_CCR:
        case Op::MOVE_TO_SR:
            return text + "\t" + FormatEa(in.src, 2) + (in.op == Op::MOVE_TO_SR ? ",sr" : ",ccr");
        case Op::MOVEM_RM:
        case Op::MOVEM_MR:
        {
            std::string list;
            for (int i = 0; i < 16; ++i)
            {
                const int bit = (in.op == Op::MOVEM_RM && in.dst.mode == Mode::PREDEC) ? 15 - i : i;
                if (in.reglist & (1 << bit))
                {
                    list += (list.empty() ? "" : "/") + std::string(i < 8 ? "d" : "a") + std::to_string(i & 7);
                }
            }
            return text + "." + suffix + "\t" +
                   (in.op == Op::MOVEM_RM ? list + "," + FormatEa(in.dst, in.size) : FormatEa(in.src, in.size) + "," + list);
        }
        case Op::CLR:
        case Op::NEG:
        case Op::NOT:
        case Op::TST:
        case Op::EXT:
        case Op::SWAP:
            return text + "." + suffix + "\t" + FormatEa(in.dst, in.size);
        default:
            break;
        }
        if (in.op == Op::BTST || in.op == Op::BCHG || in.op == Op::BCLR || in.op == Op::BSET)
        {
            return text + "\t" + (in.src.mode == Mode::IMM ? "#" + Hex(in.src.value) : FormatEa(in.src, 4)) + "," +
                   FormatEa(in.dst, in.size);
        }
        return text + "." + suffix + "\t" + FormatEa(in.src, in.size) + "," + FormatEa(in.dst, in.size);
    }

    // ---------------------------------------------------------------------------------------
    // Running
    // ---------------------------------------------------------------------------------------

    // Where the CPU gets its decoded instructions
    class Code
    {
    public:
        virtual ~Code() = default;
        virtual const Instr& At(uint32_t address) = 0;
    };

    // The decoded instructions of one ROM, decoded once and kept
    class Program : public Code
    {
    public:
        explicit Program(const std::vector<uint8_t>& rom_)
            : rom(rom_), decoder([this](uint32_t address) { return Fetch(address); })
        {
        }
        uint16_t Fetch(uint32_t address) const
        {
            address &= 0xFFFFFF;
            if (address + 1 >= rom.size())
            {
                throw Error(address, "instruction fetch outside the ROM");
            }
            return static_cast<uint16_t>((rom[address] << 8) | rom[address + 1]);
        }
        const Instr& At(uint32_t address) override
        {
            address &= 0xFFFFFF;
            const auto found = cache.find(address);
            if (found != cache.end())
            {
                return found->second;
            }
            return cache.emplace(address, decoder.Decode(address)).first->second;
        }
        const std::vector<uint8_t>& Rom() const
        {
            return rom;
        }

    private:
        const std::vector<uint8_t>& rom;
        Decoder decoder;
        std::unordered_map<uint32_t, Instr> cache;
    };

    enum CcrBit : uint16_t
    {
        CCR_C = 1,
        CCR_V = 2,
        CCR_Z = 4,
        CCR_N = 8,
        CCR_X = 16
    };
    constexpr uint16_t SR_BITS = 0xA71F;

    class Cpu
    {
    public:
        Cpu(Code& code_, Bus& bus_) : code(code_), bus(bus_) {}

        std::array<uint32_t, 8> d{};
        std::array<uint32_t, 8> a{};
        uint32_t pc = 0;
        uint16_t sr = 0x2700; // supervisor, interrupts masked, as the game's main loop runs

        // Called for every Bcc and DBcc run: its address and whether it branched
        std::function<void(const Instr&, bool taken)> on_branch;
        // Called as TRAP #n is taken and as RTE returns
        std::function<void(const Instr&)> on_trap;
        std::function<void(const Instr&)> on_rte;
        // Called before each instruction runs
        std::function<void(const Instr&)> on_step;

        bool Flag(uint16_t bit) const
        {
            return (sr & bit) != 0;
        }
        bool Condition(int cond) const
        {
            const bool c = Flag(CCR_C), v = Flag(CCR_V), z = Flag(CCR_Z), n = Flag(CCR_N);
            switch (cond & 15)
            {
            case 0:
                return true;
            case 1:
                return false;
            case 2:
                return !c && !z;
            case 3:
                return c || z;
            case 4:
                return !c;
            case 5:
                return c;
            case 6:
                return !z;
            case 7:
                return z;
            case 8:
                return !v;
            case 9:
                return v;
            case 10:
                return !n;
            case 11:
                return n;
            case 12:
                return n == v;
            case 13:
                return n != v;
            case 14:
                return !z && n == v;
            default:
                return z || n != v;
            }
        }

        void Push(uint32_t value, int size)
        {
            a[7] -= static_cast<uint32_t>(size);
            bus.Write(a[7], size, value);
        }
        uint32_t Pop(int size)
        {
            const uint32_t value = bus.Read(a[7], size);
            a[7] += static_cast<uint32_t>(size);
            return value;
        }

        // Runs one instruction
        void Step()
        {
            const Instr& in = code.At(pc);
            if (on_step)
            {
                on_step(in);
            }
            pc = in.pc + in.length;
            Execute(in);
        }

    private:
        Code& code;
        Bus& bus;

        // Where an operand lives once its address is computed (with (An)+ / -(An) done)
        struct Loc
        {
            Mode mode;
            uint8_t reg;
            uint32_t address;
            uint32_t imm;
        };

        uint32_t IndexValue(const Ea& ea) const
        {
            const uint32_t r = ea.index_reg < 8 ? d[ea.index_reg] : a[ea.index_reg - 8];
            return ea.index_long ? r : SignExtend(r, 2);
        }
        uint32_t Address(const Ea& ea, int size)
        {
            switch (ea.mode)
            {
            case Mode::IND:
                return a[ea.reg];
            case Mode::POSTINC:
            {
                const uint32_t address = a[ea.reg];
                a[ea.reg] += static_cast<uint32_t>((ea.reg == 7 && size == 1) ? 2 : size);
                return address;
            }
            case Mode::PREDEC:
                a[ea.reg] -= static_cast<uint32_t>((ea.reg == 7 && size == 1) ? 2 : size);
                return a[ea.reg];
            case Mode::DISP:
                return a[ea.reg] + static_cast<uint32_t>(ea.disp);
            case Mode::INDEX:
                return a[ea.reg] + static_cast<uint32_t>(ea.disp) + IndexValue(ea);
            case Mode::ABS_W:
            case Mode::ABS_L:
            case Mode::PC_DISP:
                return ea.value;
            case Mode::PC_INDEX:
                return ea.value + IndexValue(ea);
            default:
                throw Error(pc, "no address for a register or immediate operand");
            }
        }
        Loc Locate(const Ea& ea, int size)
        {
            Loc loc{ea.mode, ea.reg, 0, 0};
            if (ea.mode == Mode::IMM)
            {
                loc.imm = ea.value;
            }
            else if (ea.IsMemory())
            {
                loc.address = Address(ea, size);
            }
            return loc;
        }
        uint32_t Read(const Loc& loc, int size)
        {
            switch (loc.mode)
            {
            case Mode::DREG:
                return d[loc.reg] & SizeMask(size);
            case Mode::AREG:
                return a[loc.reg] & SizeMask(size);
            case Mode::IMM:
                return loc.imm & SizeMask(size);
            default:
                return bus.Read(loc.address, size);
            }
        }
        void Write(const Loc& loc, int size, uint32_t value)
        {
            const uint32_t mask = SizeMask(size);
            switch (loc.mode)
            {
            case Mode::DREG:
                d[loc.reg] = (d[loc.reg] & ~mask) | (value & mask);
                return;
            case Mode::AREG:
                a[loc.reg] = value; // whole register (callers sign-extend)
                return;
            case Mode::IMM:
                throw Error(pc, "write to an immediate");
            default:
                bus.Write(loc.address, size, value & mask);
                return;
            }
        }

        void SetCcr(bool x, bool n, bool z, bool v, bool c)
        {
            sr = static_cast<uint16_t>((sr & 0xFF00) | (x ? CCR_X : 0) | (n ? CCR_N : 0) | (z ? CCR_Z : 0) | (v ? CCR_V : 0) |
                                       (c ? CCR_C : 0));
        }
        void SetLogic(uint32_t result, int size)
        {
            result &= SizeMask(size);
            SetCcr(Flag(CCR_X), (result & SignBit(size)) != 0, result == 0, false, false);
        }
        uint32_t Add(uint32_t s, uint32_t dv, int size, bool set_x)
        {
            const uint32_t mask = SizeMask(size), sign = SignBit(size);
            s &= mask;
            dv &= mask;
            const uint32_t r = (s + dv) & mask;
            const bool c = (((s & dv) | (~r & (s | dv))) & sign) != 0;
            const bool v = (((s ^ r) & (dv ^ r)) & sign) != 0;
            SetCcr(set_x ? c : Flag(CCR_X), (r & sign) != 0, r == 0, v, c);
            return r;
        }
        // dv - s
        uint32_t Sub(uint32_t s, uint32_t dv, int size, bool set_x)
        {
            const uint32_t mask = SizeMask(size), sign = SignBit(size);
            s &= mask;
            dv &= mask;
            const uint32_t r = (dv - s) & mask;
            const bool c = (((s & ~dv) | (r & ~dv) | (s & r)) & sign) != 0;
            const bool v = (((s ^ dv) & (r ^ dv)) & sign) != 0;
            SetCcr(set_x ? c : Flag(CCR_X), (r & sign) != 0, r == 0, v, c);
            return r;
        }

        uint32_t Shift(Op op, uint32_t value, unsigned count, int size)
        {
            const uint32_t mask = SizeMask(size), sign = SignBit(size);
            const unsigned bits = static_cast<unsigned>(size) * 8;
            value &= mask;
            bool x = Flag(CCR_X), c = false, v = false;
            uint32_t r = value;
            if (count == 0)
            {
                // C cleared, X unaffected, V cleared
            }
            else
            {
                switch (op)
                {
                case Op::LSL:
                case Op::ASL:
                    c = count <= bits ? ((value >> (bits - count)) & 1) != 0 : false;
                    r = count >= bits ? 0 : (value << count) & mask;
                    if (op == Op::ASL)
                    {
                        if (count >= bits)
                        {
                            v = value != 0;
                        }
                        else
                        {
                            const uint32_t top = (mask >> (bits - count - 1)) << (bits - count - 1) & mask;
                            v = (value & top) != 0 && (value & top) != top;
                        }
                    }
                    x = c;
                    break;
                case Op::LSR:
                    c = count <= bits ? ((value >> (count - 1)) & 1) != 0 : false;
                    r = count >= bits ? 0 : value >> count;
                    x = c;
                    break;
                case Op::ASR:
                {
                    const bool negative = (value & sign) != 0;
                    if (count >= bits)
                    {
                        c = negative;
                        r = negative ? mask : 0;
                    }
                    else
                    {
                        c = ((value >> (count - 1)) & 1) != 0;
                        r = (SignExtend(value, size) >> count) & mask;
                        if (negative)
                        {
                            r |= (mask << (bits - count)) & mask;
                        }
                    }
                    x = c;
                    break;
                }
                case Op::ROL:
                {
                    const unsigned n = count % bits;
                    r = n == 0 ? value : ((value << n) | (value >> (bits - n))) & mask;
                    c = (r & 1) != 0;
                    break;
                }
                case Op::ROR:
                {
                    const unsigned n = count % bits;
                    r = n == 0 ? value : ((value >> n) | (value << (bits - n))) & mask;
                    c = (r & sign) != 0;
                    break;
                }
                default:
                    break;
                }
            }
            SetCcr(x, (r & sign) != 0, r == 0, v, c);
            return r;
        }

        void Execute(const Instr& in)
        {
            const int size = in.size;
            switch (in.op)
            {
            case Op::ORI:
            case Op::ANDI:
            case Op::EORI:
            case Op::OR:
            case Op::AND:
            case Op::EOR:
            {
                const uint32_t s = Read(Locate(in.src, size), size);
                const Loc dl = Locate(in.dst, size);
                const uint32_t dv = Read(dl, size);
                const uint32_t r = (in.op == Op::ORI || in.op == Op::OR)    ? (dv | s)
                                   : (in.op == Op::ANDI || in.op == Op::AND) ? (dv & s)
                                                                             : (dv ^ s);
                SetLogic(r, size);
                Write(dl, size, r);
                return;
            }
            case Op::ADDI:
            case Op::ADD:
            case Op::ADDQ:
            case Op::SUBI:
            case Op::SUB:
            case Op::SUBQ:
            {
                const bool add = in.op == Op::ADDI || in.op == Op::ADD || in.op == Op::ADDQ;
                const uint32_t s = Read(Locate(in.src, size), size);
                const Loc dl = Locate(in.dst, size);
                if (dl.mode == Mode::AREG)
                {
                    // ADDQ/SUBQ to An: the whole register, no flags
                    a[dl.reg] = add ? a[dl.reg] + s : a[dl.reg] - s;
                    return;
                }
                const uint32_t dv = Read(dl, size);
                Write(dl, size, add ? Add(s, dv, size, true) : Sub(s, dv, size, true));
                return;
            }
            case Op::ADDA:
            case Op::SUBA:
            {
                const uint32_t s = SignExtend(Read(Locate(in.src, size), size), size);
                a[in.dst.reg] = in.op == Op::ADDA ? a[in.dst.reg] + s : a[in.dst.reg] - s;
                return;
            }
            case Op::CMPI:
            case Op::CMP:
            {
                const uint32_t s = Read(Locate(in.src, size), size);
                const uint32_t dv = Read(Locate(in.dst, size), size);
                Sub(s, dv, size, false);
                return;
            }
            case Op::CMPA:
            {
                const uint32_t s = SignExtend(Read(Locate(in.src, size), size), size);
                Sub(s, a[in.dst.reg], 4, false);
                return;
            }
            case Op::ORI_CCR:
                sr = static_cast<uint16_t>(sr | (in.src.value & 0x1F));
                return;
            case Op::ANDI_CCR:
                sr = static_cast<uint16_t>(sr & (0xFF00 | (in.src.value & 0x1F)));
                return;
            case Op::EORI_CCR:
                sr = static_cast<uint16_t>(sr ^ (in.src.value & 0x1F));
                return;
            // The SR's bits the 68000 has: T, S, the interrupt mask and the CCR (PRM 1.3.2)
            case Op::ORI_SR:
                sr = static_cast<uint16_t>((sr | in.src.value) & SR_BITS);
                return;
            case Op::ANDI_SR:
                sr = static_cast<uint16_t>(sr & in.src.value & SR_BITS);
                return;
            case Op::EORI_SR:
                sr = static_cast<uint16_t>((sr ^ in.src.value) & SR_BITS);
                return;
            case Op::MOVE_FROM_SR:
                Write(Locate(in.dst, 2), 2, sr);
                return;
            case Op::MOVE_TO_CCR:
                sr = static_cast<uint16_t>((sr & 0xFF00) | (Read(Locate(in.src, 2), 2) & 0x1F));
                return;
            case Op::MOVE_TO_SR:
                sr = static_cast<uint16_t>(Read(Locate(in.src, 2), 2) & SR_BITS);
                return;
            case Op::BTST:
            case Op::BCHG:
            case Op::BCLR:
            case Op::BSET:
            {
                const uint32_t number = Read(Locate(in.src, 4), 4) & (size == 4 ? 31 : 7);
                const Loc dl = Locate(in.dst, size);
                const uint32_t dv = Read(dl, size);
                const uint32_t bit = 1u << number;
                sr = static_cast<uint16_t>((sr & ~CCR_Z) | ((dv & bit) ? 0 : CCR_Z));
                if (in.op == Op::BTST)
                {
                    return;
                }
                const uint32_t r = in.op == Op::BCHG ? (dv ^ bit) : in.op == Op::BCLR ? (dv & ~bit) : (dv | bit);
                Write(dl, size, r);
                return;
            }
            case Op::MOVE:
            {
                const uint32_t s = Read(Locate(in.src, size), size);
                const Loc dl = Locate(in.dst, size);
                SetLogic(s, size);
                Write(dl, size, s);
                return;
            }
            case Op::MOVEA:
                a[in.dst.reg] = SignExtend(Read(Locate(in.src, size), size), size);
                return;
            case Op::MOVEQ:
                d[in.dst.reg] = in.src.value;
                SetLogic(in.src.value, 4);
                return;
            case Op::CLR:
            {
                const Loc dl = Locate(in.dst, size);
                Write(dl, size, 0);
                SetCcr(Flag(CCR_X), false, true, false, false);
                return;
            }
            case Op::NEG:
            {
                const Loc dl = Locate(in.dst, size);
                Write(dl, size, Sub(Read(dl, size), 0, size, true));
                return;
            }
            case Op::NOT:
            {
                const Loc dl = Locate(in.dst, size);
                const uint32_t r = ~Read(dl, size) & SizeMask(size);
                SetLogic(r, size);
                Write(dl, size, r);
                return;
            }
            case Op::TST:
                SetLogic(Read(Locate(in.dst, size), size), size);
                return;
            case Op::LEA:
                a[in.dst.reg] = Address(in.src, 4);
                return;
            case Op::PEA:
                Push(Address(in.src, 4), 4);
                return;
            case Op::EXT:
            {
                const uint32_t r = size == 2 ? SignExtend(d[in.dst.reg], 1) & 0xFFFF : SignExtend(d[in.dst.reg], 2);
                Write(Loc{Mode::DREG, in.dst.reg, 0, 0}, size, r);
                SetLogic(r, size);
                return;
            }
            case Op::SWAP:
                d[in.dst.reg] = (d[in.dst.reg] >> 16) | (d[in.dst.reg] << 16);
                SetLogic(d[in.dst.reg], 4);
                return;
            case Op::MOVEM_RM:
            {
                if (in.dst.mode == Mode::PREDEC)
                {
                    // Mask bit 0 = a7 ... bit 15 = d0; stored from a7 down. The register stored for
                    // the address register itself is its value before the instruction.
                    uint32_t address = a[in.dst.reg];
                    const std::array<uint32_t, 8> d0 = d, a0 = a;
                    for (int bit = 0; bit < 16; ++bit)
                    {
                        if (in.reglist & (1 << bit))
                        {
                            const int r = 15 - bit;
                            address -= static_cast<uint32_t>(size);
                            bus.Write(address, size, (r < 8 ? d0[r] : a0[r - 8]) & SizeMask(size));
                        }
                    }
                    a[in.dst.reg] = address;
                    return;
                }
                uint32_t address = Address(in.dst, size);
                for (int r = 0; r < 16; ++r)
                {
                    if (in.reglist & (1 << r))
                    {
                        bus.Write(address, size, (r < 8 ? d[r] : a[r - 8]) & SizeMask(size));
                        address += static_cast<uint32_t>(size);
                    }
                }
                return;
            }
            case Op::MOVEM_MR:
            {
                uint32_t address = in.src.mode == Mode::POSTINC ? a[in.src.reg] : Address(in.src, size);
                for (int r = 0; r < 16; ++r)
                {
                    if (in.reglist & (1 << r))
                    {
                        const uint32_t value = SignExtend(bus.Read(address, size), size);
                        (r < 8 ? d[r] : a[r - 8]) = value;
                        address += static_cast<uint32_t>(size);
                    }
                }
                if (in.src.mode == Mode::POSTINC)
                {
                    a[in.src.reg] = address;
                }
                return;
            }
            case Op::JSR:
            {
                const uint32_t target = Address(in.dst, 4);
                Push(pc, 4);
                pc = target & 0xFFFFFF;
                return;
            }
            case Op::JMP:
                pc = Address(in.dst, 4) & 0xFFFFFF;
                return;
            case Op::RTS:
                pc = Pop(4) & 0xFFFFFF;
                return;
            case Op::RTE:
            {
                sr = static_cast<uint16_t>(Pop(2));
                pc = Pop(4) & 0xFFFFFF;
                if (on_rte)
                {
                    on_rte(in);
                }
                return;
            }
            case Op::NOP:
                return;
            case Op::LINK:
            {
                // SP - 4 -> SP; An -> (SP); SP -> An; SP + d16 -> SP (PRM 4-111). For a7 the long
                // stored is the decremented SP
                a[7] -= 4;
                bus.Write(a[7], 4, a[in.dst.reg]);
                a[in.dst.reg] = a[7];
                a[7] += in.src.value;
                return;
            }
            case Op::UNLK:
            {
                // An -> SP; (SP) -> An; SP + 4 -> SP (PRM 4-194). For a7: the long at a7, plus 4
                a[7] = a[in.dst.reg];
                const uint32_t saved = bus.Read(a[7], 4);
                a[in.dst.reg] = saved;
                a[7] += 4;
                return;
            }
            case Op::TRAP:
            {
                Push(pc, 4);
                Push(sr, 2);
                sr = static_cast<uint16_t>(sr | 0x2000);
                pc = bus.Read(static_cast<uint32_t>(32 + in.data) * 4, 4) & 0xFFFFFF;
                if (on_trap)
                {
                    on_trap(in);
                }
                return;
            }
            case Op::SCC:
            {
                const Loc dl = Locate(in.dst, 1);
                Write(dl, 1, Condition(in.cond) ? 0xFF : 0x00);
                return;
            }
            case Op::DBCC:
            {
                if (Condition(in.cond))
                {
                    if (on_branch)
                    {
                        on_branch(in, false);
                    }
                    return;
                }
                const uint16_t counter = static_cast<uint16_t>((d[in.reg] & 0xFFFF) - 1);
                d[in.reg] = (d[in.reg] & 0xFFFF0000u) | counter;
                const bool taken = counter != 0xFFFF;
                if (taken)
                {
                    pc = in.target;
                }
                if (on_branch)
                {
                    on_branch(in, taken);
                }
                return;
            }
            case Op::BCC:
            {
                const bool taken = Condition(in.cond);
                if (taken)
                {
                    pc = in.target;
                }
                if (on_branch)
                {
                    on_branch(in, taken);
                }
                return;
            }
            case Op::BRA:
                pc = in.target;
                return;
            case Op::BSR:
                Push(pc, 4);
                pc = in.target;
                return;
            case Op::EXG:
            {
                uint32_t& x = in.src.mode == Mode::DREG ? d[in.src.reg] : a[in.src.reg];
                uint32_t& y = in.dst.mode == Mode::DREG ? d[in.dst.reg] : a[in.dst.reg];
                std::swap(x, y);
                return;
            }
            case Op::MULU:
            case Op::MULS:
            {
                const uint32_t s = Read(Locate(in.src, 2), 2);
                const uint32_t dv = d[in.dst.reg] & 0xFFFF;
                const uint32_t r = in.op == Op::MULU
                                       ? s * dv
                                       : static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(s)) *
                                                               static_cast<int32_t>(static_cast<int16_t>(dv)));
                d[in.dst.reg] = r;
                SetLogic(r, 4);
                return;
            }
            case Op::DIVU:
            case Op::DIVS:
            {
                // The long in Dn by the source word: the quotient in the low word, the remainder (with
                // the dividend's sign, for DIVS) in the high one. A quotient that doesn't fit a word
                // (signed, for DIVS) is an overflow: Dn is left as it was, V set, C clear; N and Z,
                // which the PRM leaves undefined, are set and clear, as a 68000 leaves them for DIVU
                const uint32_t s = Read(Locate(in.src, 2), 2);
                if (s == 0)
                {
                    throw Error(in.pc, "divide by zero (the zero divide trap is not modelled)");
                }
                const uint32_t dv = d[in.dst.reg];
                uint32_t quotient = 0, remainder = 0;
                bool overflow = false;
                if (in.op == Op::DIVU)
                {
                    quotient = dv / s;
                    remainder = dv % s;
                    overflow = quotient > 0xFFFF;
                }
                else
                {
                    const int64_t dividend = static_cast<int32_t>(dv);
                    const int64_t divisor = static_cast<int16_t>(s);
                    const int64_t q = dividend / divisor; // C++ truncates towards zero, as DIVS does
                    const int64_t r = dividend % divisor; // with the dividend's sign, as DIVS's
                    overflow = q < -0x8000 || q > 0x7FFF;
                    quotient = static_cast<uint32_t>(q);
                    remainder = static_cast<uint32_t>(r);
                }
                if (overflow)
                {
                    SetCcr(Flag(CCR_X), true, false, true, false);
                    return;
                }
                d[in.dst.reg] = (remainder & 0xFFFF) << 16 | (quotient & 0xFFFF);
                SetCcr(Flag(CCR_X), (quotient & 0x8000) != 0, (quotient & 0xFFFF) == 0, false, false);
                return;
            }
            case Op::ASL:
            case Op::ASR:
            case Op::LSL:
            case Op::LSR:
            case Op::ROL:
            case Op::ROR:
            {
                const unsigned count =
                    in.src.mode == Mode::IMM ? in.src.value : (d[in.src.reg] & 63);
                const Loc dl = Locate(in.dst, size);
                Write(dl, size, Shift(in.op, Read(dl, size), count, size));
                return;
            }
            }
            throw Error(in.pc, "instruction not executed: " + Disassemble(in));
        }
    };
} // namespace m68k
