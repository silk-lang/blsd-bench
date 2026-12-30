#include "instructions.hpp"

#include <utility>

namespace gb {

// Everything here works on the machine through the bus cycles of the CPU: an access takes 4 T-cycles, and what has to
// happen before it is run first.
struct Instructions {
    using Register = u16 Registers::*;

    // Operands of one byte.

    template <Register R>
    struct High {
        static u8 read(GameBoy& gb) { return gb.reg.*R >> 8; }
        static void write(GameBoy& gb, u8 value) { gb.reg.*R = (gb.reg.*R & 0xFF) | (value << 8); }
    };
    template <Register R>
    struct Low {
        static u8 read(GameBoy& gb) { return gb.reg.*R & 0xFF; }
        static void write(GameBoy& gb, u8 value) { gb.reg.*R = (gb.reg.*R & 0xFF00) | value; }
    };
    struct AtHl {
        static u8 read(GameBoy& gb) { return gb.cycleRead(gb.reg.hl); }
        static void write(GameBoy& gb, u8 value) { gb.cycleWrite(gb.reg.hl, value); }
    };
    struct Immediate {
        static u8 read(GameBoy& gb) { return gb.cycleRead(gb.reg.pc++); }
    };

    using A = High<&Registers::af>;
    using B = High<&Registers::bc>;
    using C = Low<&Registers::bc>;
    using D = High<&Registers::de>;
    using E = Low<&Registers::de>;
    using H = High<&Registers::hl>;
    using L = Low<&Registers::hl>;

    template <unsigned Code>
    static constexpr auto operand() {
        if constexpr (Code == 0) return B{};
        else if constexpr (Code == 1) return C{};
        else if constexpr (Code == 2) return D{};
        else if constexpr (Code == 3) return E{};
        else if constexpr (Code == 4) return H{};
        else if constexpr (Code == 5) return L{};
        else if constexpr (Code == 6) return AtHl{};
        else return A{};
    }
    template <unsigned Code>
    using Operand = decltype(operand<Code & 7>());

    // Helpers.

    static u16 readWord(GameBoy& gb) {
        u16 value = gb.cycleRead(gb.reg.pc++);
        value |= gb.cycleRead(gb.reg.pc++) << 8;
        return value;
    }

    static void pushWord(GameBoy& gb, u16 value) {
        gb.cycleWrite(--gb.reg.sp, value >> 8);
        gb.cycleWrite(--gb.reg.sp, value & 0xFF);
    }

    static u16 popWord(GameBoy& gb) {
        u16 value = gb.cycleRead(gb.reg.sp++);
        value |= gb.cycleRead(gb.reg.sp++) << 8;
        return value;
    }

    static bool condition(const GameBoy& gb, u8 opcode) {
        const bool set = gb.reg.af & (opcode & 0x10 ? flag::Carry : flag::Zero);
        return set == bool(opcode & 8);
    }

    static void setFlags(GameBoy& gb, bool zero, bool halfCarry, bool carry, u8 others = 0) {
        gb.reg.af = (gb.reg.af & 0xFF00) | others | (zero ? flag::Zero : 0) | (halfCarry ? flag::HalfCarry : 0) |
                    (carry ? flag::Carry : 0);
    }

    // Loads.

    static void nop(GameBoy&, u8) {}

    template <class To, class From>
    static void load(GameBoy& gb, u8) {
        To::write(gb, From::read(gb));
    }

    template <Register R>
    static void loadWord(GameBoy& gb, u8) {
        gb.reg.*R = readWord(gb);
    }

    /// Step is what HL changes by afterwards.
    template <Register R, int Step = 0>
    static void loadAFrom(GameBoy& gb, u8) {
        const u16 address = gb.reg.*R;
        gb.reg.*R = address + Step;
        A::write(gb, gb.cycleRead(address));
    }
    template <Register R, int Step = 0>
    static void loadIntoFromA(GameBoy& gb, u8) {
        const u16 address = gb.reg.*R;
        gb.reg.*R = address + Step;
        gb.cycleWrite(address, A::read(gb));
    }

    static void storeSp(GameBoy& gb, u8) {
        // Todo: Verify order is correct
        const u16 address = readWord(gb);
        gb.cycleWrite(address, gb.reg.sp & 0xFF);
        gb.cycleWrite(address + 1, gb.reg.sp >> 8);
    }

    static void storeAHigh(GameBoy& gb, u8) {
        const u8 offset = gb.cycleRead(gb.reg.pc++);
        gb.cycleWrite(0xFF00 + offset, A::read(gb));
    }
    static void loadAHigh(GameBoy& gb, u8) {
        const u8 offset = gb.cycleRead(gb.reg.pc++);
        A::write(gb, gb.cycleRead(0xFF00 + offset));
    }
    static void storeAAtC(GameBoy& gb, u8) { gb.cycleWrite(0xFF00 + C::read(gb), A::read(gb)); }
    static void loadAAtC(GameBoy& gb, u8) { A::write(gb, gb.cycleRead(0xFF00 + C::read(gb))); }
    static void storeA(GameBoy& gb, u8) { gb.cycleWrite(readWord(gb), A::read(gb)); }
    static void loadA(GameBoy& gb, u8) { A::write(gb, gb.cycleRead(readWord(gb))); }

    static void loadSpFromHl(GameBoy& gb, u8) {
        gb.reg.sp = gb.reg.hl;
        gb.cycleOamBug(gb.reg.hl);
    }

    template <Register R>
    static void push(GameBoy& gb, u8) {
        gb.cycleOamBug(gb.reg.sp);
        pushWord(gb, gb.reg.*R);
    }
    template <Register R>
    static void pop(GameBoy& gb, u8) {
        gb.reg.*R = popWord(gb);
        gb.reg.af &= 0xFFF0;  // Make sure we don't set impossible flags on F! See Blargg's PUSH AF test.
    }

    // Arithmetic on words.

    template <Register R, int Step>
    static void stepWord(GameBoy& gb, u8) {
        gb.cycleOamBug(gb.reg.*R);
        gb.reg.*R += Step;
    }

    template <Register R>
    static void addToHl(GameBoy& gb, u8) {
        const unsigned hl = gb.reg.hl;
        gb.cycleNoAccess();
        const unsigned value = gb.reg.*R;
        gb.reg.hl = hl + value;
        // The meaning of the Half Carry flag is really hard to track -_-
        setFlags(gb, gb.reg.af & flag::Zero, ((hl & 0xFFF) + (value & 0xFFF)) & 0x1000, (hl + value) & 0x10000);
    }

    /// SP and a signed byte, with the flags of an unsigned one.
    static u16 offsetSp(GameBoy& gb) {
        const unsigned sp = gb.reg.sp;
        const i8 offset = gb.cycleRead(gb.reg.pc++);
        gb.cycleNoAccess();
        // A new instruction, a new meaning for Half Carry!
        setFlags(gb, false, (sp & 0xF) + (offset & 0xF) > 0xF, (sp & 0xFF) + (offset & 0xFF) > 0xFF);
        return sp + offset;
    }
    static void addToSp(GameBoy& gb, u8) {
        gb.reg.sp = offsetSp(gb);
        gb.cycleNoAccess();
    }
    static void loadHlFromSp(GameBoy& gb, u8) { gb.reg.hl = offsetSp(gb); }

    // Arithmetic on bytes.

    template <class T>
    static void increment(GameBoy& gb, u8) {
        const u8 value = T::read(gb) + 1;
        T::write(gb, value);
        setFlags(gb, value == 0, (value & 0xF) == 0, gb.reg.af & flag::Carry);
    }
    template <class T>
    static void decrement(GameBoy& gb, u8) {
        const u8 value = T::read(gb) - 1;
        T::write(gb, value);
        setFlags(gb, value == 0, (value & 0xF) == 0xF, gb.reg.af & flag::Carry, flag::Subtract);
    }

    static void setA(GameBoy& gb, u8 value, bool halfCarry, bool carry, u8 others = 0) {
        A::write(gb, value);
        setFlags(gb, value == 0, halfCarry, carry, others);
    }

    enum class Operation { Add, AddCarry, Subtract, SubtractCarry, And, Xor, Or, Compare };

    template <Operation Op, class T>
    static void alu(GameBoy& gb, u8) {
        const unsigned value = T::read(gb);
        const unsigned a = A::read(gb);
        const unsigned carry =
            (Op == Operation::AddCarry || Op == Operation::SubtractCarry) && (gb.reg.af & flag::Carry) ? 1 : 0;
        if constexpr (Op == Operation::Add || Op == Operation::AddCarry) {
            setA(gb, a + value + carry, (a & 0xF) + (value & 0xF) + carry > 0xF, a + value + carry > 0xFF);
        } else if constexpr (Op == Operation::Subtract || Op == Operation::SubtractCarry) {
            setA(gb, a - value - carry, (a & 0xF) < (value & 0xF) + carry, a < value + carry, flag::Subtract);
        } else if constexpr (Op == Operation::And) {
            setA(gb, a & value, true, false);
        } else if constexpr (Op == Operation::Xor) {
            setA(gb, a ^ value, false, false);
        } else if constexpr (Op == Operation::Or) {
            setA(gb, a | value, false, false);
        } else {
            setFlags(gb, a == value, (a & 0xF) < (value & 0xF), a < value, flag::Subtract);
        }
    }

    static void daa(GameBoy& gb, u8) {
        const u16 af = gb.reg.af;
        int result = A::read(gb);
        if (af & flag::Subtract) {
            if (af & flag::HalfCarry) result = (result - 0x06) & 0xFF;
            if (af & flag::Carry) result -= 0x60;
        } else {
            if ((af & flag::HalfCarry) || (result & 0x0F) > 0x09) result += 0x06;
            if ((af & flag::Carry) || result > 0x9F) result += 0x60;
        }
        const bool carry = (af & flag::Carry) || (result & 0x100);
        setA(gb, result, false, carry, af & flag::Subtract);
    }

    static void complement(GameBoy& gb, u8) {
        gb.reg.af ^= 0xFF00;
        gb.reg.af |= flag::HalfCarry | flag::Subtract;
    }
    static void setCarry(GameBoy& gb, u8) { setFlags(gb, gb.reg.af & flag::Zero, false, true); }
    static void flipCarry(GameBoy& gb, u8) {
        setFlags(gb, gb.reg.af & flag::Zero, false, !(gb.reg.af & flag::Carry));
    }

    // Shifts and bits.

    enum class Shift { RotateLeft, RotateRight, LeftThroughCarry, RightThroughCarry, Left, Right, Swap, LogicalRight };

    /// Sets the carry.
    template <Shift S>
    static u8 shifted(u8 value, bool& carry) {
        const bool carried = carry;
        constexpr bool left = S == Shift::RotateLeft || S == Shift::LeftThroughCarry || S == Shift::Left;
        carry = S != Shift::Swap && (value & (left ? 0x80 : 0x01));
        if constexpr (S == Shift::RotateLeft) return (value << 1) | (value >> 7);
        else if constexpr (S == Shift::RotateRight) return (value >> 1) | (value << 7);
        else if constexpr (S == Shift::LeftThroughCarry) return (value << 1) | (carried ? 1 : 0);
        else if constexpr (S == Shift::RightThroughCarry) return (value >> 1) | (carried ? 0x80 : 0);
        else if constexpr (S == Shift::Left) return value << 1;
        else if constexpr (S == Shift::Right) return (value >> 1) | (value & 0x80);
        else if constexpr (S == Shift::Swap) return (value >> 4) | (value << 4);
        else return value >> 1;
    }

    template <Shift S, class T>
    static void shift(GameBoy& gb) {
        bool carry = gb.reg.af & flag::Carry;
        const u8 value = shifted<S>(T::read(gb), carry);
        T::write(gb, value);
        setFlags(gb, value == 0, false, carry);
    }

    /// The short forms never set the zero flag.
    template <Shift S>
    static void shiftA(GameBoy& gb, u8) {
        bool carry = gb.reg.af & flag::Carry;
        A::write(gb, shifted<S>(A::read(gb), carry));
        setFlags(gb, false, false, carry);
    }

    /// What follows 0xCB.
    template <u8 Code>
    static void prefixed(GameBoy& gb) {
        using T = Operand<Code>;
        constexpr u8 bit = 1 << ((Code >> 3) & 7);
        if constexpr (Code < 0x40) {
            shift<Shift(Code >> 3), T>(gb);
        } else if constexpr (Code < 0x80) {
            setFlags(gb, !(T::read(gb) & bit), true, gb.reg.af & flag::Carry);
        } else if constexpr (Code < 0xC0) {
            T::write(gb, T::read(gb) & ~bit);
        } else {
            T::write(gb, T::read(gb) | bit);
        }
    }

    template <std::size_t... Codes>
    static constexpr std::array<void (*)(GameBoy&), 256> prefixedTable(std::index_sequence<Codes...>) {
        return {&prefixed<u8(Codes)>...};
    }

    static void prefix(GameBoy& gb, u8) {
        static constexpr auto table = prefixedTable(std::make_index_sequence<256>{});
        table[gb.cycleRead(gb.reg.pc++)](gb);
    }

    // Jumps.

    static void jumpRelative(GameBoy& gb, u8) {
        const i8 offset = gb.cycleRead(gb.reg.pc++);
        gb.cycleOamBug(gb.reg.pc);
        gb.reg.pc += offset;
    }
    static void jumpRelativeIf(GameBoy& gb, u8 opcode) {
        const i8 offset = gb.cycleRead(gb.reg.pc++);
        if (condition(gb, opcode)) {
            gb.reg.pc += offset;
            gb.cycleOamBug(gb.reg.pc);
        }
    }

    static void jump(GameBoy& gb, u8) {
        const u16 address = readWord(gb);
        gb.cycleNoAccess();
        gb.reg.pc = address;
    }
    static void jumpIf(GameBoy& gb, u8 opcode) {
        const u16 address = readWord(gb);
        if (condition(gb, opcode)) {
            gb.cycleNoAccess();
            gb.reg.pc = address;
        }
    }
    static void jumpToHl(GameBoy& gb, u8) { gb.reg.pc = gb.reg.hl; }

    static void callAddress(GameBoy& gb, u16 address) {
        gb.cycleOamBug(gb.reg.sp);
        pushWord(gb, gb.reg.pc);
        gb.reg.pc = address;
    }
    static void call(GameBoy& gb, u8) { callAddress(gb, readWord(gb)); }
    static void callIf(GameBoy& gb, u8 opcode) {
        const u16 address = readWord(gb);
        if (condition(gb, opcode)) callAddress(gb, address);
    }
    static void restart(GameBoy& gb, u8 opcode) { callAddress(gb, opcode ^ 0xC7); }

    static void ret(GameBoy& gb, u8) {
        gb.reg.pc = popWord(gb);
        gb.cycleNoAccess();
    }
    static void retIf(GameBoy& gb, u8 opcode) {
        gb.cycleNoAccess();
        if (condition(gb, opcode)) ret(gb, opcode);
    }
    static void retInterrupt(GameBoy& gb, u8 opcode) {
        ret(gb, opcode);
        gb.ime = true;
    }

    // Control.

    static void illegal(GameBoy& gb, u8) {
        gb.interruptEnable = 0;
        gb.halted = true;
    }

    static void disableInterrupts(GameBoy& gb, u8) {
        // DI is NOT delayed, not even on a CGB. Mooneye's di_timing-GS test fails on a CGB for different reasons.
        gb.ime = false;
    }
    static void enableInterrupts(GameBoy& gb, u8) {
        // ei is actually "disable interrupts for one instruction, then enable them".
        if (!gb.ime) gb.imeToggle = true;
    }

    static void halt(GameBoy& gb, u8) {
        gb.cycleRead(gb.reg.pc);
        gb.pendingCycles = 0;

        // Despite what some online documentations say, the HALT bug also happens on a CGB, in both CGB and DMG modes.
        if (gb.interruptEnable & gb.ioRegisters[io::IF] & 0x1F) {
            gb.halted = false;
            if (gb.ime) gb.reg.pc--;
            else gb.haltBug = true;
        } else {
            gb.halted = true;
            gb.allowHdmaOnWake = gb.ioRegisters[io::STAT] & 3;
        }
        gb.justHalted = true;
    }

    static void stop(GameBoy& gb, u8);

    // The table.

    static constexpr std::array<Instruction, 256> table();
    template <std::size_t... Codes>
    static constexpr void fillLoads(std::array<Instruction, 256>& all, std::index_sequence<Codes...>) {
        ((all[0x40 + Codes] = &load<Operand<(Codes >> 3)>, Operand<Codes>>), ...);
    }
    template <std::size_t... Codes>
    static constexpr void fillAlu(std::array<Instruction, 256>& all, std::index_sequence<Codes...>) {
        ((all[0x80 + Codes] = &alu<Operation(Codes >> 3), Operand<Codes>>), ...);
    }
    template <std::size_t... Codes>
    static constexpr void fillBytes(std::array<Instruction, 256>& all, std::index_sequence<Codes...>) {
        ((all[0x04 + Codes * 8] = &increment<Operand<Codes>>), ...);
        ((all[0x05 + Codes * 8] = &decrement<Operand<Codes>>), ...);
        ((all[0x06 + Codes * 8] = &load<Operand<Codes>, Immediate>), ...);
        ((all[0xC6 + Codes * 8] = &alu<Operation(Codes), Immediate>), ...);
        ((all[0xC7 + Codes * 8] = &restart), ...);
    }
    template <u8 Row, Register R>
    static constexpr void fillWords(std::array<Instruction, 256>& all) {
        all[Row | 0x1] = &loadWord<R>;
        all[Row | 0x3] = &stepWord<R, 1>;
        all[Row | 0x9] = &addToHl<R>;
        all[Row | 0xB] = &stepWord<R, -1>;
    }
};

/* TODO: Speed switch timing needs far more tests. Double to single is wrong to avoid odd mode. */
void Instructions::stop(GameBoy& gb, u8) {
    auto& ioRegisters = gb.ioRegisters;
    gb.flushPendingCycles();
    gb.readMemory(gb.reg.pc);  // Timing is completely unverified, and only affects STOP triggering the OAM bug
    const bool exitByJoyp = (ioRegisters[io::JOYP] & 0xF) != 0xF;
    const bool speedSwitch = (ioRegisters[io::KEY1] & 0x1) && !exitByJoyp;
    const bool immediateExit = speedSwitch || exitByJoyp;
    const bool interruptPending = gb.interruptEnable & ioRegisters[io::IF] & 0x1F;
    // When entering with IF&IE, the 2nd byte of STOP is actually executed
    if (!exitByJoyp) {
        if (!immediateExit) gb.runDma();
        gb.enterStopMode();
    }

    if (!interruptPending) gb.cycleRead(gb.reg.pc++);

    // Todo: speed switching takes 2 extra T-cycles (so 2 PPU ticks in single->double and 1 PPU tick in double->single)
    if (speedSwitch) {
        gb.flushPendingCycles();

        if ((ioRegisters[io::LCDC] & lcdc::Enable) && gb.doubleSpeed && (gb.doubleSpeedAlignment & 7)) {
            gb.speedSwitchFreeze = 2;
        }

        if (gb.doubleSpeed) {
            gb.doubleSpeed = false;
        } else {
            gb.speedSwitchCountdown = 6;
            gb.speedSwitchFreeze = 1;
        }

        if (!interruptPending) {
            gb.speedSwitchHaltCountdown = 0x20008;
            gb.speedSwitchFreeze = 5;
        }

        ioRegisters[io::KEY1] = 0;
    }

    if (immediateExit) {
        gb.leaveStopMode();
        if (!interruptPending) {
            gb.runDma();
            gb.halted = true;
            gb.justHalted = true;
            gb.allowHdmaOnWake = ioRegisters[io::STAT] & 3;
        } else {
            gb.speedSwitchHaltCountdown = 0;
        }
    }
}

constexpr std::array<Instruction, 256> Instructions::table() {
    std::array<Instruction, 256> all{};
    for (Instruction& each : all) each = &illegal;

    fillLoads(all, std::make_index_sequence<0x40>{});
    fillAlu(all, std::make_index_sequence<0x40>{});
    fillBytes(all, std::make_index_sequence<8>{});
    fillWords<0x00, &Registers::bc>(all);
    fillWords<0x10, &Registers::de>(all);
    fillWords<0x20, &Registers::hl>(all);
    fillWords<0x30, &Registers::sp>(all);

    all[0x00] = &nop;
    all[0x02] = &loadIntoFromA<&Registers::bc>;
    all[0x07] = &shiftA<Shift::RotateLeft>;
    all[0x08] = &storeSp;
    all[0x0A] = &loadAFrom<&Registers::bc>;
    all[0x0F] = &shiftA<Shift::RotateRight>;
    all[0x10] = &stop;
    all[0x12] = &loadIntoFromA<&Registers::de>;
    all[0x17] = &shiftA<Shift::LeftThroughCarry>;
    all[0x18] = &jumpRelative;
    all[0x1A] = &loadAFrom<&Registers::de>;
    all[0x1F] = &shiftA<Shift::RightThroughCarry>;
    all[0x20] = all[0x28] = all[0x30] = all[0x38] = &jumpRelativeIf;
    all[0x22] = &loadIntoFromA<&Registers::hl, 1>;
    all[0x27] = &daa;
    all[0x2A] = &loadAFrom<&Registers::hl, 1>;
    all[0x2F] = &complement;
    all[0x32] = &loadIntoFromA<&Registers::hl, -1>;
    all[0x37] = &setCarry;
    all[0x3A] = &loadAFrom<&Registers::hl, -1>;
    all[0x3F] = &flipCarry;
    all[0x76] = &halt;

    all[0xC0] = all[0xC8] = all[0xD0] = all[0xD8] = &retIf;
    all[0xC2] = all[0xCA] = all[0xD2] = all[0xDA] = &jumpIf;
    all[0xC4] = all[0xCC] = all[0xD4] = all[0xDC] = &callIf;
    all[0xC1] = &pop<&Registers::bc>;
    all[0xD1] = &pop<&Registers::de>;
    all[0xE1] = &pop<&Registers::hl>;
    all[0xF1] = &pop<&Registers::af>;
    all[0xC5] = &push<&Registers::bc>;
    all[0xD5] = &push<&Registers::de>;
    all[0xE5] = &push<&Registers::hl>;
    all[0xF5] = &push<&Registers::af>;
    all[0xC3] = &jump;
    all[0xC9] = &ret;
    all[0xCB] = &prefix;
    all[0xCD] = &call;
    all[0xD9] = &retInterrupt;
    all[0xE0] = &storeAHigh;
    all[0xE2] = &storeAAtC;
    all[0xE8] = &addToSp;
    all[0xE9] = &jumpToHl;
    all[0xEA] = &storeA;
    all[0xF0] = &loadAHigh;
    all[0xF2] = &loadAAtC;
    all[0xF3] = &disableInterrupts;
    all[0xF8] = &loadHlFromSp;
    all[0xF9] = &loadSpFromHl;
    all[0xFA] = &loadA;
    all[0xFB] = &enableInterrupts;
    return all;
}

constinit const std::array<Instruction, 256> instructions = Instructions::table();

}  // namespace gb
