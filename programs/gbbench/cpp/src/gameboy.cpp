#include "gameboy.hpp"

#include <algorithm>
#include <bit>

namespace gb {

GameBoy::GameBoy(Model model, Host& host, std::span<u32> screen)
    : cgb(model == Model::Cgb), host(host), screen(screen), cgbMode(cgb), ram(cgb ? 0x8000 : 0x2000),
      vram(cgb ? 0x4000 : 0x2000), priorityByIndex(cgb) {
    ioRegisters[io::JOYP] = 0xCF;
    ioRegisters[io::SC] = 0x7E;
    ioRegisters[io::DMA] = ioRegisters[io::OBP0] = ioRegisters[io::OBP1] = cgb ? 0x00 : 0xFF;
    setDivCounter(8);

    if (cgb) {
        for (unsigned i = 0; i < PaletteSize; i += 2) {
            updatePalette(true, i);
            updatePalette(false, i);
        }
    } else {
        setGreyPalette();
    }
}

void GameBoy::loadBootRom(std::span<const u8> image) {
    const std::size_t size = std::min(image.size(), bootRom.size());
    bootRom.fill(0xFF);
    std::copy_n(image.begin(), size, bootRom.begin());
}

void GameBoy::loadRom(std::span<const u8> image) {
    // Whole banks, and a power of two of them.
    constexpr std::size_t bank = 0x4000;
    const std::size_t rounded = (image.size() + bank - 1) & ~(bank - 1);
    rom.assign(std::max<std::size_t>(std::bit_ceil(rounded), 2 * bank), 0xFF);
    std::copy(image.begin(), image.end(), rom.begin());
    configureCartridge();
}

void GameBoy::setSampleRate(unsigned rate) { output.setSampleRate(rate); }

unsigned GameBoy::run() {
    cyclesSinceRun = 0;
    runCpu();
    return cyclesSinceRun;
}

}  // namespace gb
