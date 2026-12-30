// The instructions of the CPU. They are decoded by templates: each opcode gets its own function.
#pragma once

#include <array>

#include "gameboy.hpp"

namespace gb {

using Instruction = void (*)(GameBoy& gb, u8 opcode);

/// By opcode.
extern const std::array<Instruction, 256> instructions;

}  // namespace gb
