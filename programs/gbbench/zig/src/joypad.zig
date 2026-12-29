//! joypad.c: key mask, JOYP register and joypad interrupt (player 0, no
//! faux analog; bouncing is disabled by the driver but kept as in SameBoy).
const gbm = @import("gb.zig");
const GB = gbm.GB;

fn shouldBounce(gb: *GB) bool {
    return !gb.no_bouncing_emulation;
}

fn bounceForKey(gb: *GB, key: usize) u16 {
    if (gb.model > gbm.MODEL_CGB_E) return 0xBFF;
    if (key == 7 or key == 6) return 0x1FFF; // START, SELECT
    return 0xFFF;
}

fn getInput(gb: *GB, key: usize) bool {
    var ret = gb.keys[key];
    if (gb.key_bounce_timing[key] == 0) return ret;
    if ((gb.key_bounce_timing[key] & 0x3FF) > 0x300) return ret;
    const x: u32 = ((@as(u32, @intCast(key)) << 5) +% gb.div_counter) *% 17;
    const y: u32 = @as(u32, @bitCast(gb.display_cycles)) *% 13;
    var semi_random: u16 = @truncate(x ^ y);
    semi_random >>= 3;
    if (semi_random < gb.key_bounce_timing[key]) {
        ret = !ret;
    }
    return ret;
}

pub fn updateJoyp(gb: *GB) void {
    const previous_state: u8 = gb.io_registers[gbm.IO_JOYP] & 0xF;
    const key_selection: u8 = (gb.io_registers[gbm.IO_JOYP] >> 4) & 3;
    gb.io_registers[gbm.IO_JOYP] &= 0xF0;
    switch (key_selection) {
        3 => {
            // Nothing is wired, all up
            gb.io_registers[gbm.IO_JOYP] |= 0x0F;
        },
        2 => {
            // Direction keys
            var i: u3 = 0;
            while (i < 4) : (i += 1) {
                gb.io_registers[gbm.IO_JOYP] |= @as(u8, @intFromBool(!getInput(gb, i))) << i;
            }
            // Forbid pressing two opposing keys
            if (!gb.illegal_inputs_allowed) {
                if (gb.io_registers[gbm.IO_JOYP] & 1 == 0) gb.io_registers[gbm.IO_JOYP] |= 2;
                if (gb.io_registers[gbm.IO_JOYP] & 4 == 0) gb.io_registers[gbm.IO_JOYP] |= 8;
            }
        },
        1 => {
            // Other keys
            var i: u3 = 0;
            while (i < 4) : (i += 1) {
                gb.io_registers[gbm.IO_JOYP] |= @as(u8, @intFromBool(!getInput(gb, @as(usize, i) + 4))) << i;
            }
        },
        0 => {
            var i: u3 = 0;
            while (i < 4) : (i += 1) {
                gb.io_registers[gbm.IO_JOYP] |= @as(u8, @intFromBool(!(getInput(gb, i) or getInput(gb, @as(usize, i) + 4)))) << i;
            }
        },
        else => unreachable,
    }

    if (previous_state & ~(gb.io_registers[gbm.IO_JOYP] & 0xF) != 0) {
        if (gb.io_registers[gbm.IO_IF] & 0x10 == 0) {
            gb.joyp_accessed = true;
            gb.io_registers[gbm.IO_IF] |= 0x10;
        }
    }

    gb.io_registers[gbm.IO_JOYP] |= 0xC0;
}

pub fn setKeyMask(gb: *GB, mask: u8) void {
    var i: u4 = 0;
    while (i < gbm.KEY_MAX) : (i += 1) {
        const pressed = (mask & (@as(u8, 1) << @as(u3, @intCast(i)))) != 0;
        if (shouldBounce(gb) and pressed != gb.keys[i]) {
            gb.joypad_is_stable = false;
            gb.key_bounce_timing[i] = bounceForKey(gb, i);
        }
        gb.keys[i] = pressed;
    }
    gb.inputs_changed = true;
}

pub fn joypadRun(gb: *GB, cycles: u32) void {
    if (gb.joypad_is_stable) {
        if (gb.inputs_changed) {
            updateJoyp(gb);
            gb.inputs_changed = false;
        }
        return;
    }
    var should_update_joyp = false; // use_faux_analog[0]
    gb.joypad_is_stable = true;
    if (gb.joyp_switching_delay != 0) {
        gb.joypad_is_stable = false;
        if (gb.joyp_switching_delay > cycles) {
            gb.joyp_switching_delay -= @intCast(cycles);
        } else {
            gb.joyp_switching_delay = 0;
            gb.io_registers[gbm.IO_JOYP] = (gb.joyp_switch_value & 0xF0) | (gb.io_registers[gbm.IO_JOYP] & 0x0F);
            should_update_joyp = true;
        }
    }

    for (&gb.key_bounce_timing) |*t| {
        if (t.* != 0) {
            gb.joypad_is_stable = false;
            should_update_joyp = true;
            if (t.* > cycles) {
                t.* -= @intCast(cycles);
            } else {
                t.* = 0;
            }
        }
    }

    if (gb.inputs_changed or should_update_joyp) {
        updateJoyp(gb);
        gb.inputs_changed = false;
    }
}
