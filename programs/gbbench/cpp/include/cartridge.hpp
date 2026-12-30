// The cartridge header and the state of its memory bank controller.
#pragma once

#include <array>

#include "types.hpp"

namespace gb {

enum class Mapper : u8 { None, Mbc1, Mbc2, Mbc3, Mbc5, Mbc7, Mmm01, Huc1, Huc3, Camera };

struct CartridgeType {
    Mapper mapper = Mapper::None;
    bool ram = false, battery = false, clock = false, rumble = false;
};

/// By the byte at 0x147.
extern const std::array<CartridgeType, 256> cartridgeTypes;

/// What was written to the controller, and the banks that follow from it.
struct Banks {
    u16 rom = 1;
    u16 rom0 = 0;  // For multicart mappings.
    u8 ram = 0;
    bool ramEnabled = false;

    u16 selectedRom = 0;  // MBC5: nine bits, MBC1: the low five.
    u8 selectedRam = 0;   // MBC1: the high two bits.
    bool advanced = false;  // MBC1
};

}  // namespace gb
