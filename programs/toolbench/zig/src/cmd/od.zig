//! od [-A RADIX] [-t TYPE] [FILE] (spec/standard.md)
const std = @import("std");
const diag = @import("../lib/diag.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

const Type = enum { o1, x1, u1, d1, c, o2, x2, u2 };

/// v in base, zero- or space-padded to width.
fn num(v: u64, base: u8, width: u64, pad: u8) void {
    var buf: [64]u8 = undefined;
    const digits = numconv.formatBase(v, base, false, &buf);
    stream.fill(pad, width -| digits.len);
    stream.write(digits);
}

fn field(t: Type, v: u16) void {
    if (t != .c) stream.byte(' ');
    switch (t) {
        .o1 => num(v, 8, 3, '0'),
        .x1 => num(v, 16, 2, '0'),
        .u1 => num(v, 10, 3, ' '),
        .d1 => {
            const s: i64 = if (v >= 128) @as(i64, v) - 256 else v;
            var buf: [21]u8 = undefined;
            const text = numconv.formatI64(s, &buf);
            stream.fill(' ', 4 -| text.len);
            stream.write(text);
        },
        .o2 => num(v, 8, 6, '0'),
        .x2 => num(v, 16, 4, '0'),
        .u2 => num(v, 10, 5, ' '),
        .c => {
            const esc: ?u8 = switch (v) {
                0 => '0',
                7 => 'a',
                8 => 'b',
                9 => 't',
                10 => 'n',
                11 => 'v',
                12 => 'f',
                13 => 'r',
                else => null,
            };
            if (esc) |e| {
                stream.write("  \\");
                stream.byte(e);
            } else if (v >= 0x20 and v <= 0x7e) {
                stream.write("   ");
                stream.byte(@intCast(v));
            } else {
                stream.byte(' ');
                num(v, 8, 3, '0');
            }
        },
    }
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var radix: []const u8 = "o";
    var type_text: []const u8 = "o2";
    while (o.next("A:t:") catch return 2) |c| switch (c) {
        'A' => radix = o.arg,
        't' => type_text = o.arg,
        else => unreachable,
    };
    const base: ?u8 = if (std.mem.eql(u8, radix, "o")) 8 else if (std.mem.eql(u8, radix, "d")) 10 else if (std.mem.eql(u8, radix, "x")) 16 else if (std.mem.eql(u8, radix, "n")) null else return diag.usage("invalid argument: ", radix);
    const t = std.meta.stringToEnum(Type, type_text) orelse return diag.usage("invalid argument: ", type_text);
    const wide = t == .o2 or t == .x2 or t == .u2;
    const ops = o.operands();
    if (ops.len > 1) return diag.usage("extra operand: ", ops[1]);
    const op = if (ops.len > 0) ops[0] else "-";
    var data: std.ArrayList(u8) = .empty;
    stream.readOperand(op, &data) catch |e| {
        diag.fileError(op, e);
        return 2;
    };
    const d = data.items;
    const addr_width: u64 = if (base == 16) 6 else 7;
    var prev: ?[]const u8 = null;
    var starred = false;
    var off: usize = 0;
    while (off < d.len) : (off += 16) {
        const chunk = d[off..@min(off + 16, d.len)];
        if (chunk.len == 16 and prev != null and std.mem.eql(u8, chunk, prev.?)) {
            if (!starred) stream.write("*\n");
            starred = true;
            continue;
        }
        starred = false;
        prev = chunk;
        if (base) |b| num(off, b, addr_width, '0');
        if (wide) {
            var i: usize = 0;
            while (i < chunk.len) : (i += 2) {
                const hi: u16 = if (i + 1 < chunk.len) chunk[i + 1] else 0;
                field(t, chunk[i] | hi << 8);
            }
        } else for (chunk) |b| field(t, b);
        stream.byte('\n');
    }
    if (base) |b| {
        num(d.len, b, addr_width, '0');
        stream.byte('\n');
    }
    return 0;
}
