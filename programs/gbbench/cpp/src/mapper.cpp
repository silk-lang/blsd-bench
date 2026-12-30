// The memory bank controllers of the cartridges.
#include "gameboy.hpp"

#include <algorithm>
#include <string>

#include "error.hpp"

namespace gb {

// From http://gbdev.gg8.se/wiki/articles/The_Cartridge_Header#0147_-cartridgeType
constinit const std::array<CartridgeType, 256> cartridgeTypes = [] {
    //                      RAM    Battery Clock Rumble
    std::array<CartridgeType, 256> all{};
    all[0x01] = {Mapper::Mbc1, false, false, false, false};
    all[0x02] = {Mapper::Mbc1, true, false, false, false};
    all[0x03] = {Mapper::Mbc1, true, true, false, false};
    all[0x05] = {Mapper::Mbc2, true, false, false, false};
    all[0x06] = {Mapper::Mbc2, true, true, false, false};
    all[0x08] = {Mapper::None, true, false, false, false};
    all[0x09] = {Mapper::None, true, true, false, false};
    all[0x0B] = {Mapper::Mmm01, false, false, false, false};
    all[0x0C] = {Mapper::Mmm01, true, false, false, false};
    all[0x0D] = {Mapper::Mmm01, true, true, false, false};
    all[0x0F] = {Mapper::Mbc3, false, true, true, false};
    all[0x10] = {Mapper::Mbc3, true, true, true, false};
    all[0x11] = {Mapper::Mbc3, false, false, false, false};
    all[0x12] = {Mapper::Mbc3, true, false, false, false};
    all[0x13] = {Mapper::Mbc3, true, true, false, false};
    all[0x19] = {Mapper::Mbc5, false, false, false, false};
    all[0x1A] = {Mapper::Mbc5, true, false, false, false};
    all[0x1B] = {Mapper::Mbc5, true, true, false, false};
    all[0x1C] = {Mapper::Mbc5, false, false, false, true};
    all[0x1D] = {Mapper::Mbc5, true, false, false, true};
    all[0x1E] = {Mapper::Mbc5, true, true, false, true};
    all[0x22] = {Mapper::Mbc7, true, true, false, false};
    all[0xFC] = {Mapper::Camera, true, true, false, false};
    all[0xFE] = {Mapper::Huc3, true, true, true, false};
    all[0xFF] = {Mapper::Huc1, true, true, false, false};
    return all;
}();

namespace {

constexpr unsigned HalfMegabit = 0x8000;

[[noreturn]] void unsupported(const char* name) {
    throw Error(std::string("unsupported cartridge type (") + name + ")");
}

void requireSupported(const CartridgeType& type) {
    switch (type.mapper) {
        case Mapper::None:
        case Mapper::Mbc1:
        case Mapper::Mbc2:
        case Mapper::Mbc5: return;
        case Mapper::Mbc3:
            if (type.clock) unsupported("RTC");
            return;
        case Mapper::Mbc7: unsupported("MBC7");
        case Mapper::Mmm01: unsupported("MMM01");
        case Mapper::Huc1: unsupported("HuC1");
        case Mapper::Huc3: unsupported("HuC3");
        case Mapper::Camera: unsupported("camera");
    }
}

std::size_t cartridgeRamSize(const CartridgeType& type, u8 code) {
    static constexpr std::array<std::size_t, 6> sizes{0, 0x800, 0x2000, 0x8000, 0x20000, 0x10000};
    if (!type.ram) return 0;
    if (type.mapper == Mapper::Mbc2) return 0x200;
    return code < sizes.size() ? sizes[code] : 0;
}

}  // namespace

void GameBoy::configureCartridge() {
    // Every program has the same logo; the same one again means another program on the cartridge.
    const auto logoAt = [this](std::size_t base) {
        return std::equal(rom.begin() + 0x104, rom.begin() + 0x134, rom.begin() + base + 0x104);
    };

    unsigned code = rom[0x147];
    requireSupported(cartridgeTypes[code]);
    if (rom.size() > HalfMegabit) {
        const std::size_t last = rom.size() - HalfMegabit;
        const u8 lastCode = rom[last + 0x147];
        if (logoAt(last) && (cartridgeTypes[lastCode].mapper == Mapper::Mmm01 || lastCode == 0x11)) {
            unsupported("MMM01");
        }
        if (code == 0) code = 0x11;
    }
    if (rom[0x147] == 0xBC && rom[0x149] == 0xC1 && rom[0x14A] == 0x65) unsupported("TPP1");

    // Some have RAM without saying so.
    if (!cartridgeTypes[code].ram && cartridgeTypes[code].mapper != Mapper::None && rom[0x149]) code++;
    cartridge = cartridgeTypes[code];

    // Todo: Some games assume unintialized MBC RAM is 0xFF. It this true for all cartridge types?
    cartridgeRam.assign(cartridgeRamSize(cartridge, rom[0x149]), 0xFF);

    /* MBC1 has at least 3 types of wiring (We currently support two (Standard and 4bit-MBC1M) of these).
       See http://forums.nesdev.com/viewtopic.php?f=20&t=14099 */
    multicart = cartridge.mapper == Mapper::Mbc1 && rom.size() >= 0x44000 && logoAt(0x40000);
    mbc30 = cartridge.mapper == Mapper::Mbc3 && (rom.size() > 0x200000 || cartridgeRam.size() > 0x8000);

    banks = Banks{};
    if (cartridge.mapper == Mapper::Mbc5) banks.selectedRom = 1;
}

std::size_t GameBoy::cartridgeRamIndex(u16 address) const {
    const unsigned bank = cartridge.mapper == Mapper::Mbc3 && !mbc30 ? banks.ram & 0x3 : banks.ram;
    return ((address & 0x1FFF) + bank * 0x2000) & (cartridgeRam.size() - 1);
}

void GameBoy::writeMapper(u16 address, u8 value) {
    const unsigned area = address >> 13;  // Of 8 KB
    switch (cartridge.mapper) {
        case Mapper::Mbc1:
            if (area == 0) banks.ramEnabled = (value & 0xF) == 0xA;
            else if (area == 1) banks.selectedRom = value & 0x1F;
            else if (area == 2) banks.selectedRam = value & 3;
            else banks.advanced = value & 1;
            break;
        case Mapper::Mbc2:
            if ((address & 0x4100) == 0x0000) banks.ramEnabled = (value & 0xF) == 0xA;
            else if ((address & 0x4100) == 0x0100) banks.selectedRom = value & 0xF;
            break;
        case Mapper::Mbc3:
            if (area == 0) banks.ramEnabled = (value & 0xF) == 0xA;
            else if (area == 1) banks.selectedRom = value;
            else if (area == 2) banks.selectedRam = value & 7;
            break;
        case Mapper::Mbc5:
            if (area == 0) banks.ramEnabled = value == 0x0A;
            else if (address < 0x3000) banks.selectedRom = (banks.selectedRom & 0x100) | value;
            else if (area == 1) banks.selectedRom = (banks.selectedRom & 0xFF) | ((value & 1) << 8);
            else if (area == 2) banks.selectedRam = value & (cartridge.rumble ? 7 : 0xF);
            break;
        default: return;
    }
    updateBanks();
}

void GameBoy::updateBanks() {
    switch (cartridge.mapper) {
        case Mapper::Mbc1: {
            const unsigned low = multicart ? banks.selectedRom & 0xF : banks.selectedRom;
            const unsigned high = banks.selectedRam << (multicart ? 4 : 5);
            banks.rom = low | high;
            if (banks.selectedRom == 0) banks.rom++;
            banks.rom0 = banks.advanced ? high : 0;
            banks.ram = banks.advanced && !multicart ? banks.selectedRam : 0;
            break;
        }
        case Mapper::Mbc2: banks.rom = banks.selectedRom ? banks.selectedRom : 1; break;
        case Mapper::Mbc3:
            banks.rom = mbc30 ? banks.selectedRom : banks.selectedRom & 0x7F;
            if (banks.rom == 0) banks.rom = 1;
            banks.ram = banks.selectedRam;
            break;
        case Mapper::Mbc5:
            banks.rom = banks.selectedRom;
            banks.ram = banks.selectedRam;
            break;
        default: break;
    }
}

}  // namespace gb
