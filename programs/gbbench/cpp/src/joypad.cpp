#include "gameboy.hpp"

#include <algorithm>

namespace gb {

void GameBoy::setKeys(u8 mask) {
    keys = mask;
    keysChanged = true;
}

void GameBoy::updateJoyp() {
    u8& joyp = ioRegisters[io::JOYP];
    const u8 previous = joyp & 0xF;

    // A line is low for a pressed key of a selected group.
    u8 pressed = 0;
    if (!(joyp & 0x10)) {
        u8 directions = keys & 0xF;
        if (!(joyp & 0x20)) {
            directions |= keys >> 4;
        } else {
            // Forbid pressing two opposing keys, this breaks a lot of games; even if it's somewhat possible.
            if (directions & 1) directions &= ~2;
            if (directions & 4) directions &= ~8;
        }
        pressed = directions;
    } else if (!(joyp & 0x20)) {
        pressed = keys >> 4;
    }
    joyp = (joyp & 0xF0) | (~pressed & 0xF);

    // TODO: Implement the lame anti-debouncing mechanism as seen on the DMG schematics
    if (previous & ~joyp) ioRegisters[io::IF] |= 0x10;

    joyp |= 0xC0;
}

/// A write to the register.
void GameBoy::selectKeys(u8 value) {
    u8& joyp = ioRegisters[io::JOYP];
    if ((joyp & 0x30) == (value & 0x30)) return;
    if (!isCgb()) {
        if (joypSwitchingDelay) joyp = (joypSwitchValue & 0xF0) | (joyp & 0x0F);
        joypSwitchValue = value;
        u8 delay = 0;
        switch (((joyp & 0x30) >> 4) | ((value & 0x30) >> 2)) {
            case 0x4:
            case 0x6:
            case 0xC:
            case 0xE: delay = 48; break;
            case 0x8:
            case 0x9:
            case 0xD: delay = 24; break;
        }
        joypSwitchingDelay = std::max(joypSwitchingDelay, delay);
        if (joypSwitchingDelay) value &= joyp;
    }
    joyp = (value & 0xF0) | (joyp & 0x0F);
    updateJoyp();
}

void GameBoy::runJoypad(unsigned cycles) {
    bool update = keysChanged;
    if (joypSwitchingDelay) [[unlikely]] {
        if (joypSwitchingDelay > cycles) {
            joypSwitchingDelay -= cycles;
        } else {
            joypSwitchingDelay = 0;
            ioRegisters[io::JOYP] = (joypSwitchValue & 0xF0) | (ioRegisters[io::JOYP] & 0x0F);
            update = true;
        }
    }
    if (update) [[unlikely]] {
        updateJoyp();
        keysChanged = false;
    }
}

}  // namespace gb
