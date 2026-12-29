//! gbrun: headless driver (port of gbbench/src/c/gbrun.c). Runs one ROM for
//! a fixed number of frames with a fixed input script and prints the run
//! digest described in spec/RUN.md.
const std = @import("std");
const Io = std.Io;
const gbm = @import("gb.zig");
const GB = gbm.GB;
const apu = @import("apu.zig");
const display = @import("display.zig");
const joypad = @import("joypad.zig");

const FNV_OFFSET: u64 = 0xcbf29ce484222325;
const FNV_PRIME: u64 = 0x100000001b3;

var pixels: [256 * 224]u32 = @splat(0);
var frames_done: u32 = 0;
var frames_target: u32 = 0;
var checkpoint_every: u32 = 60;
var frame_chain: u64 = FNV_OFFSET;
var audio_hash: u64 = FNV_OFFSET;
var audio_count: u64 = 0;
var vblank_types: [5]u64 = @splat(0);
var trace_writer: ?*Io.Writer = null;
var trace_left: u64 = 0;
var out: *Io.Writer = undefined;

var gb_state: GB = .{};

const InputEvent = struct {
    frame: u32,
    mask: u32,
};

fn fnvBytes(h_in: u64, bytes: []const u8) u64 {
    var h = h_in;
    for (bytes) |b| {
        h ^= b;
        h *%= FNV_PRIME;
    }
    return h;
}

fn fnvU64(h: u64, v: u64) u64 {
    var b: [8]u8 = undefined;
    for (0..8) |i| b[i] = @truncate(v >> @intCast(8 * i));
    return fnvBytes(h, &b);
}

fn framebufferHash() u64 {
    var h: u64 = FNV_OFFSET;
    for (pixels[0 .. 160 * 144]) |px| {
        const b = [3]u8{ @truncate(px >> 16), @truncate(px >> 8), @truncate(px) };
        h = fnvBytes(h, &b);
    }
    return h;
}

fn rgbEncode(gb: *GB, r: u8, g: u8, b: u8) u32 {
    _ = gb;
    return (@as(u32, r) << 16) | (@as(u32, g) << 8) | b;
}

fn vblank(gb: *GB, vblank_type: u8) void {
    _ = gb;
    if (frames_done >= frames_target) return;
    if (vblank_type < 5) vblank_types[vblank_type] += 1;
    frames_done += 1;
    if (frames_done % checkpoint_every == 0 or frames_done == frames_target) {
        const fb = framebufferHash();
        frame_chain = fnvU64(fnvU64(fnvU64(frame_chain, frames_done), vblank_type), fb);
        out.print("frame {d} {d} {x:0>16}\n", .{ frames_done, vblank_type, fb }) catch {};
    }
}

fn sample(gb: *GB, s: *const apu.Sample) void {
    _ = gb;
    if (frames_done >= frames_target) return;
    const l: u16 = @bitCast(s.left);
    const r: u16 = @bitCast(s.right);
    const b = [4]u8{ @truncate(l), @truncate(l >> 8), @truncate(r), @truncate(r >> 8) };
    audio_hash = fnvBytes(audio_hash, &b);
    audio_count += 1;
}

fn traceCb(gb: *GB, address: u16, opcode: u8) void {
    if (trace_left == 0) return;
    trace_left -= 1;
    const r = &gb.registers;
    trace_writer.?.print("{d} {x:0>4} {x:0>2} af={x:0>4} bc={x:0>4} de={x:0>4} hl={x:0>4} sp={x:0>4} ly={x:0>2} div={x:0>4} ime={d}\n", .{
        frames_done,                 address,        opcode,
        r[gbm.AF],                   r[gbm.BC],      r[gbm.DE],
        r[gbm.HL],                   r[gbm.SP],      gb.io_registers[gbm.IO_LY],
        gb.div_counter,              @intFromBool(gb.ime),
    }) catch {};
}

fn fail(io: Io, msg: []const u8, arg: []const u8) noreturn {
    var buf: [512]u8 = undefined;
    const line = std.fmt.bufPrint(&buf, "gbrun: {s}{s}\n", .{ msg, arg }) catch "gbrun: error\n";
    Io.File.stderr().writeStreamingAll(io, line) catch {};
    std.process.exit(2);
}

fn usage(io: Io) noreturn {
    Io.File.stderr().writeStreamingAll(io, "usage: gbrun --model dmg|cgb --boot BOOT.bin --frames N [--every K] [--input FILE] [--audio RATE] [--dump OUT.ppm] [--trace FILE [--trace-limit N]] [--timings] ROM\n") catch {};
    std.process.exit(2);
}

/// strtoul/strtoull(…, 10) for the subset gbrun.c needs: leading
/// whitespace, optional '+', decimal digits; anything else stops parsing.
fn strtoul(s: []const u8) u64 {
    var i: usize = 0;
    while (i < s.len and (s[i] == ' ' or s[i] == '\t' or s[i] == '\n')) i += 1;
    if (i < s.len and s[i] == '+') i += 1;
    var v: u64 = 0;
    while (i < s.len and s[i] >= '0' and s[i] <= '9') : (i += 1) {
        v = v *% 10 +% (s[i] - '0');
    }
    return v;
}

fn readFile(io: Io, gpa: std.mem.Allocator, path: []const u8) []u8 {
    return Io.Dir.cwd().readFileAlloc(io, path, gpa, .unlimited) catch fail(io, "cannot open ", path);
}

fn isSpace(c: u8) bool {
    return c == ' ' or c == '\t' or c == '\n' or c == '\r' or c == 0x0B or c == 0x0C;
}

fn hexDigit(c: u8) ?u32 {
    return switch (c) {
        '0'...'9' => c - '0',
        'a'...'f' => c - 'a' + 10,
        'A'...'F' => c - 'A' + 10,
        else => null,
    };
}

/// sscanf(line, "%u %x", &frame, &mask) == 2
fn parseInputLine(line: []const u8) ?InputEvent {
    var i: usize = 0;
    while (i < line.len and isSpace(line[i])) i += 1;
    if (i < line.len and line[i] == '+') i += 1;
    const frame_start = i;
    var frame: u32 = 0;
    while (i < line.len and line[i] >= '0' and line[i] <= '9') : (i += 1) {
        frame = frame *% 10 +% (line[i] - '0');
    }
    if (i == frame_start) return null;
    while (i < line.len and isSpace(line[i])) i += 1;
    if (i < line.len and line[i] == '+') i += 1;
    if (i + 1 < line.len and line[i] == '0' and (line[i + 1] == 'x' or line[i + 1] == 'X') and
        i + 2 < line.len and hexDigit(line[i + 2]) != null)
    {
        i += 2;
    }
    const mask_start = i;
    var mask: u32 = 0;
    while (i < line.len) : (i += 1) {
        const d = hexDigit(line[i]) orelse break;
        mask = (mask << 4) | d;
    }
    if (i == mask_start) return null;
    return .{ .frame = frame, .mask = mask };
}

fn loadInput(io: Io, gpa: std.mem.Allocator, path: []const u8) []InputEvent {
    const data = readFile(io, gpa, path);
    var list: std.ArrayList(InputEvent) = .empty;
    var it = std.mem.splitScalar(u8, data, '\n');
    while (it.next()) |line| {
        if (line.len == 0) {
            // A trailing empty piece after the final newline is not a line.
            continue;
        }
        if (line[0] == '#') continue;
        const ev = parseInputLine(line) orelse fail(io, "bad input line: ", line);
        if (list.items.len != 0 and ev.frame < list.items[list.items.len - 1].frame) {
            fail(io, "input not sorted", "");
        }
        list.append(gpa, .{ .frame = ev.frame, .mask = ev.mask & 0xFF }) catch fail(io, "out of memory", "");
    }
    return list.items;
}

fn nowMs(io: Io) f64 {
    const ts = Io.Timestamp.now(io, .awake);
    return @as(f64, @floatFromInt(ts.toNanoseconds())) / 1e6;
}

pub fn main(init: std.process.Init) !u8 {
    const io = init.io;
    const gpa = init.gpa;
    const arena = init.arena.allocator();
    const argv = try init.minimal.args.toSlice(arena);

    var model_name: ?[]const u8 = null;
    var boot_path: ?[]const u8 = null;
    var input_path: ?[]const u8 = null;
    var rom_path: ?[]const u8 = null;
    var dump_path: ?[]const u8 = null;
    var trace_path: ?[]const u8 = null;
    var trace_limit: u64 = 2000000;
    var audio_rate: u32 = 0;
    var timings = false;

    var i: usize = 1;
    while (i < argv.len) : (i += 1) {
        const arg: []const u8 = argv[i];
        const has_next = i + 1 < argv.len;
        if (std.mem.eql(u8, arg, "--model") and has_next) {
            i += 1;
            model_name = argv[i];
        } else if (std.mem.eql(u8, arg, "--boot") and has_next) {
            i += 1;
            boot_path = argv[i];
        } else if (std.mem.eql(u8, arg, "--frames") and has_next) {
            i += 1;
            frames_target = @truncate(strtoul(argv[i]));
        } else if (std.mem.eql(u8, arg, "--every") and has_next) {
            i += 1;
            checkpoint_every = @truncate(strtoul(argv[i]));
        } else if (std.mem.eql(u8, arg, "--input") and has_next) {
            i += 1;
            input_path = argv[i];
        } else if (std.mem.eql(u8, arg, "--audio") and has_next) {
            i += 1;
            audio_rate = @truncate(strtoul(argv[i]));
        } else if (std.mem.eql(u8, arg, "--dump") and has_next) {
            i += 1;
            dump_path = argv[i];
        } else if (std.mem.eql(u8, arg, "--trace") and has_next) {
            i += 1;
            trace_path = argv[i];
        } else if (std.mem.eql(u8, arg, "--trace-limit") and has_next) {
            i += 1;
            trace_limit = strtoul(argv[i]);
        } else if (std.mem.eql(u8, arg, "--timings")) {
            timings = true;
        } else if (arg.len > 0 and arg[0] == '-') {
            usage(io);
        } else {
            rom_path = arg;
        }
    }
    if (model_name == null or boot_path == null or rom_path == null or frames_target == 0 or checkpoint_every == 0) usage(io);
    var model: u32 = undefined;
    if (std.mem.eql(u8, model_name.?, "dmg")) {
        model = gbm.MODEL_DMG_B;
    } else if (std.mem.eql(u8, model_name.?, "cgb")) {
        model = gbm.MODEL_CGB_E;
    } else usage(io);
    const events: []InputEvent = if (input_path) |p| loadInput(io, gpa, p) else &.{};
    var event_next: usize = 0;

    var stdout_buf: [4096]u8 = undefined;
    var stdout_writer = Io.File.stdout().writer(io, &stdout_buf);
    out = &stdout_writer.interface;

    const t0 = nowMs(io);
    const gb = &gb_state;
    gbm.init(gb, model);
    const boot = readFile(io, gpa, boot_path.?);
    const rom = readFile(io, gpa, rom_path.?);
    gbm.loadBootRomFromBuffer(gb, boot);
    gbm.loadRomFromBuffer(gb, gpa, rom) catch fail(io, "unsupported cartridge: ", rom_path.?);
    gb.screen = &pixels;
    display.setRgbEncodeCallback(gb, rgbEncode);
    gb.vblank_callback = vblank;
    display.setColorCorrectionCorrectCurves(gb);
    gb.no_bouncing_emulation = true;
    if (audio_rate != 0) {
        apu.setSampleRate(gb, audio_rate);
        apu.setHighpassFilterMode(gb, apu.HIGHPASS_ACCURATE);
        apu.setSampleCallback(gb, sample);
    }
    gb.turbo = true;
    gb.turbo_dont_skip = true;

    var trace_file: ?Io.File = null;
    var trace_file_writer: Io.File.Writer = undefined;
    var trace_buf: [1 << 16]u8 = undefined;
    if (trace_path) |p| {
        const f = Io.Dir.cwd().createFile(io, p, .{}) catch fail(io, "cannot write ", p);
        trace_file = f;
        trace_file_writer = f.writer(io, &trace_buf);
        trace_writer = &trace_file_writer.interface;
        trace_left = trace_limit;
        gb.execution_callback = traceCb;
    }

    try out.writeAll("gbrun 1\n");
    const t1 = nowMs(io);
    var cycles: u64 = 0;
    while (frames_done < frames_target) {
        while (event_next < events.len and events[event_next].frame <= frames_done) {
            joypad.setKeyMask(gb, @truncate(events[event_next].mask));
            event_next += 1;
        }
        cycles += gbm.run(gb);
    }
    const t2 = nowMs(io);

    const fb = framebufferHash();
    const r = &gb.registers;
    try out.print("vblanks normal={d} lcd_off={d} artificial={d} repeat={d} skipped={d}\n", .{
        vblank_types[0], vblank_types[1], vblank_types[2], vblank_types[3], vblank_types[4],
    });
    try out.print("cycles {d}\n", .{cycles});
    try out.print("final_fb {x:0>16}\n", .{fb});
    try out.print("frame_chain {x:0>16}\n", .{frame_chain});
    try out.print("audio {d} {x:0>16}\n", .{ audio_count, audio_hash });
    try out.print("cpu af={x:0>4} bc={x:0>4} de={x:0>4} hl={x:0>4} sp={x:0>4} pc={x:0>4}\n", .{
        r[gbm.AF], r[gbm.BC], r[gbm.DE], r[gbm.HL], r[gbm.SP], r[gbm.PC],
    });
    try out.flush();
    if (trace_file) |f| {
        trace_writer.?.flush() catch {};
        f.close(io);
    }
    if (dump_path) |p| {
        const bytes = try gpa.alloc(u8, 15 + 160 * 144 * 3);
        defer gpa.free(bytes);
        @memcpy(bytes[0..15], "P6\n160 144\n255\n");
        for (pixels[0 .. 160 * 144], 0..) |px, k| {
            bytes[15 + k * 3] = @truncate(px >> 16);
            bytes[15 + k * 3 + 1] = @truncate(px >> 8);
            bytes[15 + k * 3 + 2] = @truncate(px);
        }
        Io.Dir.cwd().writeFile(io, .{ .sub_path = p, .data = bytes }) catch fail(io, "cannot write ", p);
    }
    if (timings) {
        var buf: [128]u8 = undefined;
        const line = try std.fmt.bufPrint(&buf, "timing setup_ms={d:.3} run_ms={d:.3}\n", .{ t1 - t0, t2 - t1 });
        Io.File.stderr().writeStreamingAll(io, line) catch {};
    }
    return 0;
}
