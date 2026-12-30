// What the machine tells the program that runs it.
#pragma once

#include "types.hpp"

namespace gb {

/// Why a frame was handed out.
enum class Vblank : unsigned {
    Normal,      // An actual Vblank-triggered frame
    LcdOff,      // An artificial frame pushed while the LCD was off
    Artificial,  // An artificial frame pushed for some other reason
    Repeat,      // A frame that would not render on actual hardware, but the screen should retain the previous frame
    Skipped,
};
inline constexpr unsigned VblankKinds = 5;

struct Sample {
    i16 left = 0, right = 0;
    bool operator==(const Sample&) const = default;
};

class Host {
public:
    virtual ~Host() = default;
    virtual void frame(Vblank kind) = 0;
    virtual void sample(Sample sample) = 0;
    /// Before an instruction runs, when tracing is on.
    virtual void instruction(u16 address, u8 opcode) = 0;
};

}  // namespace gb
