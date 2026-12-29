//! imgb command line (spec/m1.md section 2): first error wins.

const std = @import("std");
const Io = std.Io;
const view = @import("view.zig");
const pam = @import("pam.zig");
const Failure = pam.Failure;

pub const help_text =
    \\usage: imgb <command> <input>... --out PATH [options]
    \\commands:
    \\  gray IN           luma to R, G and B; keep alpha
    \\  composite BG OV   overlay OV on the opaque background BG
    \\  blur IN           5x5 binomial blur of every channel
    \\  histogram IN      256-bin luma histogram as text
    \\  resize IN         bilinear resize to --size WxH
    \\  transpose IN      swap rows and columns
    \\  pipeline IN       resize to --size WxH, blur, gray
    \\  copy IN           copy the pixels (control)
    \\options:
    \\  --out PATH        output file (required)
    \\  --size WxH        output size for resize and pipeline
    \\  --impl KIND       portable (default) or vector
    \\  --timings         print the processing time to stderr
    \\
;

pub const Command = enum { gray, composite, blur, histogram, resize, transpose, pipeline, copy };

pub fn inputCount(c: Command) usize {
    return if (c == .composite) 2 else 1;
}

pub const Options = struct {
    cmd: Command = .gray,
    inputs: [2][]const u8 = .{ "", "" },
    ninputs: usize = 0,
    out: ?[]const u8 = null,
    dw: u32 = 0,
    dh: u32 = 0,
    has_size: bool = false,
    vector: bool = false,
    timings: bool = false,
    /// --test-layout given
    layout: bool = false,
    loff: u32 = 0,
    lpad: u32 = 0,
};

/// [1-9][0-9]{0,4}
fn dimField(s: []const u8) ?u32 {
    if (s.len < 1 or s.len > 5 or s[0] < '1' or s[0] > '9') return null;
    var r: u32 = 0;
    for (s) |ch| {
        if (ch < '0' or ch > '9') return null;
        r = r * 10 + (ch - '0');
    }
    return r;
}

fn smallField(s: []const u8, max: u32) ?u32 {
    if (s.len < 1 or s.len > 2) return null;
    var r: u32 = 0;
    for (s) |ch| {
        if (ch < '0' or ch > '9') return null;
        r = r * 10 + (ch - '0');
    }
    if (r > max) return null;
    return r;
}

const option_names = [_][]const u8{ "--out", "--size", "--impl", "--timings", "--test-layout" };

/// `args` excludes the program name. Returns null after printing the help
/// text (error.Io if stdout cannot be written).
pub fn parse(io: Io, args: []const []const u8) Failure!?Options {
    var o: Options = .{};
    if (args.len < 1) return pam.failUsage(io, "missing command", "");
    const c = args[0];
    if (std.mem.eql(u8, c, "help") or std.mem.eql(u8, c, "--help")) {
        Io.File.stdout().writeStreamingAll(io, help_text) catch return error.Io;
        return null;
    }
    o.cmd = std.meta.stringToEnum(Command, c) orelse return pam.failUsage(io, "unknown command ", c);
    const sized = o.cmd == .resize or o.cmd == .pipeline;
    var seen: [option_names.len]bool = @splat(false);
    var i: usize = 1;
    while (i < args.len) : (i += 1) {
        const a = args[i];
        if (std.mem.startsWith(u8, a, "--")) {
            var k: usize = option_names.len;
            for (option_names, 0..) |name, j| {
                if (std.mem.eql(u8, a, name)) k = j;
            }
            if (k == option_names.len or (k == 1 and !sized)) return pam.failUsage(io, "unknown option ", a);
            if (seen[k]) return pam.failUsage(io, "duplicate option ", a);
            seen[k] = true;
            if (k == 3) {
                o.timings = true;
                continue;
            }
            if (i + 1 >= args.len) return pam.failUsage(io, "missing value for ", a);
            i += 1;
            const v = args[i];
            switch (k) {
                0 => {
                    if (v.len == 0) return pam.failUsage(io, "bad value for --out", "");
                    o.out = v;
                },
                2 => {
                    if (std.mem.eql(u8, v, "portable")) {
                        o.vector = false;
                    } else if (std.mem.eql(u8, v, "vector")) {
                        o.vector = true;
                    } else return pam.failUsage(io, "bad value for --impl", "");
                },
                1 => {
                    const x = std.mem.indexOfScalar(u8, v, 'x') orelse return pam.failUsage(io, "bad value for --size", "");
                    o.dw = dimField(v[0..x]) orelse return pam.failUsage(io, "bad value for --size", "");
                    o.dh = dimField(v[x + 1 ..]) orelse return pam.failUsage(io, "bad value for --size", "");
                    if (o.dw > view.max_dim or o.dh > view.max_dim or @as(u64, o.dw) * o.dh > view.max_area)
                        return pam.failUsage(io, "value out of range for --size", "");
                    o.has_size = true;
                },
                else => {
                    const colon = std.mem.indexOfScalar(u8, v, ':') orelse return pam.failUsage(io, "bad value for --test-layout", "");
                    o.loff = smallField(v[0..colon], 31) orelse return pam.failUsage(io, "bad value for --test-layout", "");
                    o.lpad = smallField(v[colon + 1 ..], 63) orelse return pam.failUsage(io, "bad value for --test-layout", "");
                    o.layout = true;
                },
            }
            continue;
        }
        if (o.ninputs == inputCount(o.cmd)) return pam.failUsage(io, "unexpected argument ", a);
        o.inputs[o.ninputs] = a;
        o.ninputs += 1;
    }
    if (o.ninputs < inputCount(o.cmd)) return pam.failUsage(io, "missing input", "");
    if (o.out == null) return pam.failUsage(io, "--out is required", "");
    if (sized and !o.has_size) return pam.failUsage(io, "--size is required", "");
    return o;
}
