//! timing.c: DIV/TIMA, cycle advance, serial (no partner), IR port.
const gbm = @import("gb.zig");
const GB = gbm.GB;
const apu = @import("apu.zig");
const display = @import("display.zig");
const memory = @import("memory.zig");
const joypad = @import("joypad.zig");

const TAC_TRIGGER_BITS = [4]u16{ 512, 8, 32, 128 };

/// GB_timing_sync with GB_DISABLE_TIMEKEEPING.
pub fn timingSync(gb: *GB) void {
    if (gb.cycles_since_last_sync < gbm.LCDC_PERIOD / 3) return;
    gb.cycles_since_last_sync = 0;
    gb.cycles_since_last_sync = 0;
}

/// GB_timing_sync_turbo with GB_DISABLE_TIMEKEEPING.
pub fn timingSyncTurbo(gb: *GB) bool {
    _ = gb;
    return false;
}

const IR_DECAY = 23000;
const IR_NOISE = 2048;
const IR_WARMUP = 32000;
const IR_DECAY_MAX = IR_DECAY + IR_NOISE + IR_DECAY;
const IR_WARMUP_MAX = IR_WARMUP + IR_NOISE;

fn irNoise(gb: *GB) u16 {
    const x: u32 = (9 +% @as(u32, gb.div_counter)) *% 127;
    const y: u32 = @as(u32, @bitCast(gb.display_cycles)) *% 137;
    var noise: u16 = @truncate(x ^ y);
    noise >>= 3;
    noise %= IR_NOISE;
    return noise;
}

fn irRun(gb: *GB, cycles: u32) void {
    // Only CGB-E in CGB mode reaches this (no HuC1/HuC3 support).
    if (gb.model > gbm.MODEL_CGB_E or !gb.cgb_mode) return;
    const is_sensing = (gb.io_registers[gbm.IO_RP] & 0xC0) == 0xC0;
    var input = gb.infrared_input or gb.cart_ir or (gb.io_registers[gbm.IO_RP] & 1) != 0;
    const ic: i32 = @intCast(cycles);
    if (is_sensing) {
        gb.ir_warmup += ic;
        if (gb.ir_warmup > IR_WARMUP_MAX) gb.ir_warmup = IR_WARMUP_MAX;
    } else {
        gb.ir_warmup -= ic;
        if (gb.ir_warmup < 0) gb.ir_warmup = 0;
        input = false;
    }

    if (gb.ir_warmup < IR_WARMUP) {
        input = false;
    } else if (gb.ir_warmup != IR_WARMUP_MAX) {
        input = input and (@as(i32, irNoise(gb)) < gb.ir_warmup - IR_WARMUP);
    }

    if (input) {
        gb.ir_decay += ic;
        if (gb.ir_decay > IR_DECAY_MAX) gb.ir_decay = IR_DECAY_MAX;
    } else {
        gb.ir_decay -= ic;
        if (gb.ir_decay < 0) gb.ir_decay = 0;
    }

    if (gb.ir_decay >= IR_DECAY and gb.ir_decay < IR_DECAY + IR_NOISE) {
        input = input and (@as(i32, irNoise(gb)) > gb.ir_decay - IR_DECAY);
    } else if (gb.ir_decay >= IR_DECAY + IR_NOISE) {
        input = false;
    }

    gb.effective_ir_input = input;
}

fn advanceTimaStateMachine(gb: *GB) void {
    if (gb.tima_reload_state == gbm.TIMA_RELOADED) {
        gb.tima_reload_state = gbm.TIMA_RUNNING;
    } else if (gb.tima_reload_state == gbm.TIMA_RELOADING) {
        gb.io_registers[gbm.IO_IF] |= 4;
        gb.tima_reload_state = gbm.TIMA_RELOADED;
    }
}

fn increaseTima(gb: *GB) void {
    gb.io_registers[gbm.IO_TIMA] +%= 1;
    if (gb.io_registers[gbm.IO_TIMA] == 0) {
        gb.io_registers[gbm.IO_TIMA] = gb.io_registers[gbm.IO_TMA];
        gb.tima_reload_state = gbm.TIMA_RELOADING;
    }
}

pub fn serialMasterEdge(gb: *GB) void {
    gb.serial_master_clock = !gb.serial_master_clock;

    if (!gb.serial_master_clock and (gb.io_registers[gbm.IO_SC] & 0x81) == 0x81) {
        gb.serial_count += 1;
        if (gb.serial_count == 8) {
            gb.serial_count = 0;
            gb.io_registers[gbm.IO_SC] &= ~@as(u8, 0x80);
            gb.io_registers[gbm.IO_IF] |= 8;
        }

        gb.io_registers[gbm.IO_SB] <<= 1;
        // No serial_transfer_bit_end_callback
        gb.io_registers[gbm.IO_SB] |= 1;
    }
}

pub fn setInternalDivCounter(gb: *GB, value: u16) void {
    // TIMA increases when a specific high-bit becomes a low-bit.
    const triggers: u16 = gb.div_counter & ~value;
    if ((gb.io_registers[gbm.IO_TAC] & 4) != 0 and (triggers & TAC_TRIGGER_BITS[gb.io_registers[gbm.IO_TAC] & 3]) != 0) {
        increaseTima(gb);
    }

    if ((triggers & gb.serial_mask) != 0) {
        serialMasterEdge(gb);
    }

    const apu_bit: u16 = if (gb.cgb_double_speed) 0x2000 else 0x1000;
    if ((triggers & apu_bit) != 0) {
        apu.divEvent(gb);
    } else {
        const secondary_triggers: u16 = ~gb.div_counter & value;
        if ((secondary_triggers & apu_bit) != 0) {
            apu.divSecondaryEvent(gb);
        }
    }
    gb.div_counter = value;
}

inline fn notDoubleSpeed(gb: *GB) u1 {
    return if (gb.cgb_double_speed) 0 else 1;
}

fn timersRun(gb: *GB, cycles: u8) void {
    if (gb.stopped) {
        if (gb.isCgb()) {
            gb.apu.apu_cycles +%= @as(u16, 1) << notDoubleSpeed(gb);
        }
        gb.apu_output.sample_cycles +%= (gb.apu_output.sample_rate << notDoubleSpeed(gb)) << 1;
        return;
    }

    // GB_STATE_MACHINE(gb, div, cycles, 1)
    gb.div_cycles +%= cycles;
    if (gb.div_cycles <= 0) return;
    sw: switch (gb.div_state) {
        1 => continue :sw 100, // loop head
        2 => {
            if (gb.apu.pending_envelope_tick) {
                apu.delayedEnvelopeTick(gb);
            }
            continue :sw 100;
        },
        100 => {
            advanceTimaStateMachine(gb);
            setInternalDivCounter(gb, gb.div_counter +% 4);
            gb.apu.apu_cycles +%= @as(u16, 1) << notDoubleSpeed(gb);
            gb.apu_output.sample_cycles +%= (gb.apu_output.sample_rate << notDoubleSpeed(gb)) << 1;
            // GB_SLEEP(gb, div, 2, 4)
            gb.div_cycles -%= 4;
            if (gb.div_cycles <= 0) {
                gb.div_state = 2;
                return;
            }
            continue :sw 2;
        },
        else => {
            // GB_SLEEP(gb, div, 1, 3)
            gb.div_cycles -%= 3;
            if (gb.div_cycles <= 0) {
                gb.div_state = 1;
                return;
            }
            continue :sw 1;
        },
    }
}

pub fn advanceCycles(gb: *GB, cycles_in: u8) void {
    var cycles = cycles_in;
    if (gb.speed_switch_countdown != 0) {
        if (gb.speed_switch_countdown == cycles) {
            gb.cgb_double_speed = !gb.cgb_double_speed;
            gb.speed_switch_countdown = 0;
        } else if (gb.speed_switch_countdown > cycles) {
            gb.speed_switch_countdown -= cycles;
        } else {
            const old_cycles = gb.speed_switch_countdown;
            cycles -= old_cycles;
            gb.speed_switch_countdown = 0;
            advanceCycles(gb, old_cycles);
            gb.cgb_double_speed = !gb.cgb_double_speed;
        }
    }
    gb.apu.pcm_mask[0] = 0xFF;
    gb.apu.pcm_mask[1] = 0xFF;
    // Affected by speed boost
    gb.dma_cycles = cycles;

    timersRun(gb, cycles);

    if (gb.speed_switch_halt_countdown != 0) {
        gb.speed_switch_halt_countdown -= cycles;
        if (gb.speed_switch_halt_countdown <= 0) {
            gb.speed_switch_halt_countdown = 0;
            gb.halted = false;
        }
    }

    if (gb.speed_switch_freeze != 0) {
        if (gb.speed_switch_freeze >= cycles) {
            gb.speed_switch_freeze -= cycles;
            return;
        }
        cycles -= gb.speed_switch_freeze;
        gb.speed_switch_freeze = 0;
    }

    if (!gb.cgb_double_speed) {
        cycles <<= 1;
    }

    // Not affected by speed boost
    if ((gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_ENABLE) != 0) {
        gb.double_speed_alignment +%= cycles;
    }
    gb.cycles_since_last_sync += cycles;
    gb.cycles_since_run += cycles;

    if (gb.data_bus_decay_countdown != 0) {
        if (gb.data_bus_decay_countdown <= cycles) {
            gb.data_bus_decay_countdown = 0;
            gb.data_bus = 0xFF;
        } else {
            gb.data_bus_decay_countdown -= cycles;
        }
    }

    joypad.joypadRun(gb, cycles);
    apu.apuRun(gb, false);
    display.displayRun(gb, cycles, false);
    if (!gb.stopped) {
        memory.dmaRun(gb);
    }
    irRun(gb, cycles);
}

pub fn emulateTimerGlitch(gb: *GB, old_tac: u8, new_tac: u8) void {
    if (old_tac & 4 == 0) return;
    const old_clocks = TAC_TRIGGER_BITS[old_tac & 3];
    const new_clocks = TAC_TRIGGER_BITS[new_tac & 3];
    if (gb.div_counter & old_clocks != 0) {
        if (new_tac & 4 == 0 or gb.div_counter & new_clocks == 0) {
            increaseTima(gb);
        }
    }
}
