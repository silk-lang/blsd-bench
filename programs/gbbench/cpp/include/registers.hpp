// The registers of the CPU, and those that are mapped to 0xFF00 and up.
#pragma once

#include "types.hpp"

namespace gb {

struct Registers {
    u16 af = 0, bc = 0, de = 0, hl = 0, sp = 0, pc = 0;
};

/// The low half of AF.
namespace flag {
enum : u8 { Carry = 0x10, HalfCarry = 0x20, Subtract = 0x40, Zero = 0x80 };
}

/// Offsets from 0xFF00.
namespace io {
enum : u8 {
    JOYP = 0x00,  // Joypad
    SB = 0x01,    // Serial transfer data
    SC = 0x02,    // Serial transfer control

    DIV = 0x04,   // Divider
    TIMA = 0x05,  // Timer counter
    TMA = 0x06,   // Timer modulo
    TAC = 0x07,   // Timer control
    IF = 0x0F,    // Interrupt flags

    NR10 = 0x10,  // Channel 1: sweep, length and duty, envelope, frequency
    NR11 = 0x11,
    NR12 = 0x12,
    NR13 = 0x13,
    NR14 = 0x14,
    NR21 = 0x16,  // Channel 2
    NR22 = 0x17,
    NR23 = 0x18,
    NR24 = 0x19,
    NR30 = 0x1A,  // Channel 3: on, length, level, frequency
    NR31 = 0x1B,
    NR32 = 0x1C,
    NR33 = 0x1D,
    NR34 = 0x1E,
    NR41 = 0x20,  // Channel 4: length, envelope, counter, start
    NR42 = 0x21,
    NR43 = 0x22,
    NR44 = 0x23,
    NR50 = 0x24,  // Volume of the outputs
    NR51 = 0x25,  // Channels of the outputs
    NR52 = 0x26,  // Sound on
    WAV_START = 0x30,
    WAV_END = 0x3F,

    LCDC = 0x40,  // LCD control
    STAT = 0x41,  // LCD status
    SCY = 0x42,   // Scroll
    SCX = 0x43,
    LY = 0x44,   // Current line
    LYC = 0x45,  // Line to compare with
    DMA = 0x46,
    BGP = 0x47,  // Palettes outside of CGB mode
    OBP0 = 0x48,
    OBP1 = 0x49,
    WY = 0x4A,    // Window position
    WX = 0x4B,    // Plus 7
    KEY0 = 0x4C,  // DMG mode
    KEY1 = 0x4D,  // Speed switch
    VBK = 0x4F,   // VRAM bank
    BANK = 0x50,  // Hides the boot ROM

    HDMA1 = 0x51,  // Source, high and low
    HDMA2 = 0x52,
    HDMA3 = 0x53,  // Destination, high and low
    HDMA4 = 0x54,
    HDMA5 = 0x55,  // Length, mode and start
    RP = 0x56,     // Infrared port

    BGPI = 0x68,  // Palettes in CGB mode: index and data
    BGPD = 0x69,
    OBPI = 0x6A,
    OBPD = 0x6B,
    OPRI = 0x6C,  // Object priority

    SVBK = 0x70,  // WRAM bank
    PSWX = 0x72,  // Palette switching window
    PSWY = 0x73,
    PSW = 0x74,
    PGB = 0x75,
    PCM12 = 0x76,  // Amplitudes of the channels
    PCM34 = 0x77,
};
}  // namespace io

/// The bits of LCDC.
namespace lcdc {
enum : u8 {
    Background = 1,
    Objects = 2,
    TallObjects = 4,
    BackgroundMap = 8,
    TileSelect = 0x10,
    Window = 0x20,
    WindowMap = 0x40,
    Enable = 0x80,
};
}  // namespace lcdc

}  // namespace gb
