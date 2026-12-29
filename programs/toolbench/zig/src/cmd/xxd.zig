//! xxd [-p] [-r] [-c COLS] [FILE] (spec/full.md section 5).
const std = @import("std");
const codec = @import("../lib/codec.zig");
const diag = @import("../lib/diag.zig");
const lines = @import("../lib/lines.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

fn dataError(op: []const u8) u8 {
    diag.fileMsg(op, "invalid input");
    return 2;
}

fn reverse(op: []const u8, data: []u8, plain: bool) u8 {
    const gpa = diag.gpa;
    var out: std.ArrayList(u8) = .empty;
    defer out.deinit(gpa);
    if (plain) {
        var n: usize = 0;
        for (data) |c| {
            if (std.mem.indexOfScalar(u8, " \t\n\x0b\x0c\r", c) != null) continue;
            data[n] = c;
            n += 1;
        }
        const bytes = codec.hexDecode(data[0..n], data[0..n]) orelse return dataError(op);
        stream.write(bytes);
        return 0;
    }
    var area: std.ArrayList(u8) = .empty;
    defer area.deinit(gpa);
    var it = lines.Splitter.init(data);
    while (it.next()) |raw| {
        const line = lines.content(raw);
        const k = std.mem.indexOf(u8, line, ": ") orelse continue;
        const rest = line[k + 2 ..];
        const e = std.mem.indexOf(u8, rest, "  ") orelse rest.len;
        area.clearRetainingCapacity();
        for (rest[0..e]) |c| if (c != ' ') area.append(gpa, c) catch diag.oom();
        const bytes = codec.hexDecode(area.items, area.items) orelse return dataError(op);
        out.appendSlice(gpa, bytes) catch diag.oom();
    }
    stream.write(out.items);
    return 0;
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var plain = false;
    var rev = false;
    var cols: ?u64 = null;
    while (o.next("prc:") catch return 2) |c| switch (c) {
        'p' => plain = true,
        'r' => rev = true,
        'c' => cols = numconv.parsePositive(o.arg) orelse return diag.usage("invalid number: ", o.arg),
        else => unreachable,
    };
    const ops = o.operands();
    if (ops.len > 1) return diag.usage("extra operand: ", ops[1]);
    const op = if (ops.len > 0) ops[0] else "-";
    var data: std.ArrayList(u8) = .empty;
    defer data.deinit(diag.gpa);
    stream.readOperand(op, &data) catch |e| {
        diag.fileError(op, e);
        return 2;
    };
    if (rev) return reverse(op, data.items, plain);
    const n: usize = @intCast(cols orelse @as(u64, if (plain) 30 else 16));
    var hex: [2]u8 = undefined;
    var i: usize = 0;
    while (i < data.items.len) : (i += n) {
        const chunk = data.items[i..@min(i + n, data.items.len)];
        if (plain) {
            for (chunk) |b| stream.write(codec.hexEncode(&hex, &.{b}));
            stream.byte('\n');
            continue;
        }
        var off: [64]u8 = undefined;
        const digits = numconv.formatBase(i, 16, false, &off);
        if (digits.len < 8) stream.fill('0', 8 - digits.len);
        stream.write(digits);
        stream.write(": ");
        var used: usize = 0;
        for (chunk, 0..) |b, k| {
            stream.write(codec.hexEncode(&hex, &.{b}));
            used += 2;
            if (k % 2 == 1) {
                stream.byte(' ');
                used += 1;
            }
        }
        const width = 2 * n + (n + 1) / 2;
        if (used < width) stream.spaces(width - used);
        stream.byte(' ');
        for (chunk) |b| stream.byte(if (b >= 0x20 and b <= 0x7e) b else '.');
        stream.byte('\n');
    }
    return 0;
}
