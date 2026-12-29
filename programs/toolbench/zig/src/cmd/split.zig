//! split [-l LINES | -b BYTES] [-a LEN] [FILE [PREFIX]] (spec/standard.md)
const std = @import("std");
const diag = @import("../lib/diag.zig");
const lines = @import("../lib/lines.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

/// Writes data to a new file `name` (mode 0666 before the umask); false after a diagnostic.
fn writeFile(name: []const u8, data: []const u8) bool {
    const fd = stream.openOutput(name, false) catch |e| {
        diag.fileError(name, e);
        return false;
    };
    defer stream.closeInput(fd);
    stream.writeFd(fd, data) catch |e| {
        diag.fileError(name, e);
        return false;
    };
    return true;
}

/// Suffix number k in `width` letters, or false if there are not enough.
fn suffix(k: u64, width: u64, out: *std.ArrayList(u8)) bool {
    var cap: u64 = 1;
    var w: u64 = 0;
    while (w < width and cap <= k) : (w += 1) cap *= 26;
    if (cap <= k) return false;
    const start = out.items.len;
    var x = k;
    var i: u64 = 0;
    while (i < width) : (i += 1) {
        out.append(diag.gpa, @intCast('a' + x % 26)) catch diag.oom();
        x /= 26;
    }
    std.mem.reverse(u8, out.items[start..]);
    return true;
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var l_arg: ?[]const u8 = null;
    var b_arg: ?[]const u8 = null;
    var a_arg: ?[]const u8 = null;
    while (o.next("l:b:a:") catch return 2) |c| switch (c) {
        'l' => l_arg = o.arg,
        'b' => b_arg = o.arg,
        'a' => a_arg = o.arg,
        else => unreachable,
    };
    if (l_arg != null and b_arg != null) return diag.usageMsg("conflicting options");
    var width: u64 = 2;
    if (a_arg) |a| width = numconv.parsePositive(a) orelse return diag.usage("invalid number: ", a);
    const size_text = b_arg orelse l_arg orelse "1000";
    const size = numconv.parsePositive(size_text) orelse return diag.usage("invalid number: ", size_text);
    const ops = o.operands();
    if (ops.len > 2) return diag.usage("extra operand: ", ops[2]);
    const op = if (ops.len > 0) ops[0] else "-";
    const prefix = if (ops.len > 1) ops[1] else "x";
    var data: std.ArrayList(u8) = .empty;
    stream.readOperand(op, &data) catch |e| {
        diag.fileError(op, e);
        return 2;
    };
    const d = data.items;
    var name: std.ArrayList(u8) = .empty;
    var it = lines.Splitter.init(d);
    var pos: usize = 0;
    var k: u64 = 0;
    while (pos < d.len) : (k += 1) {
        var end: usize = undefined;
        if (b_arg != null) {
            end = @intCast(@min(@as(u64, d.len), pos + size));
        } else {
            var n: u64 = 0;
            while (n < size and it.next() != null) n += 1;
            end = it.pos;
        }
        name.clearRetainingCapacity();
        name.appendSlice(diag.gpa, prefix) catch diag.oom();
        if (!suffix(k, width, &name)) {
            diag.say("output file suffixes exhausted");
            return 2;
        }
        if (!writeFile(name.items, d[pos..end])) return 2;
        pos = end;
    }
    return 0;
}
