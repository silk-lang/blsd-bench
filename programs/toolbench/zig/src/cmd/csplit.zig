//! csplit [-f PREFIX] [-n DIGITS] FILE PATTERN... (spec/standard.md)
const std = @import("std");
const diag = @import("../lib/diag.zig");
const lines = @import("../lib/lines.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

const Pattern = union(enum) { line: u64, text: []const u8 };

var created: std.ArrayList([]u8) = .empty;
var prefix: []const u8 = "xx";
var digits: u64 = 2;

/// Writes one piece (lines[p..q] of the input) and prints its size; false after a diagnostic.
fn emit(starts: []const usize, data: []const u8, p: usize, q: usize) bool {
    const gpa = diag.gpa;
    const piece = data[starts[p]..starts[q]];
    var name: std.ArrayList(u8) = .empty;
    name.appendSlice(gpa, prefix) catch diag.oom();
    var nbuf: [20]u8 = undefined;
    const num = numconv.formatU64(created.items.len, &nbuf);
    var pad = digits -| num.len;
    while (pad > 0) : (pad -= 1) name.append(gpa, '0') catch diag.oom();
    name.appendSlice(gpa, num) catch diag.oom();
    const fd = stream.openOutput(name.items, false) catch |e| {
        diag.fileError(name.items, e);
        return false;
    };
    defer stream.closeInput(fd);
    stream.writeFd(fd, piece) catch |e| {
        diag.fileError(name.items, e);
        return false;
    };
    created.append(gpa, name.items) catch diag.oom();
    stream.writeU64(piece.len);
    stream.byte('\n');
    return true;
}

fn fail(text: []const u8, msg: []const u8) u8 {
    for (created.items) |name| stream.removeOutput(name);
    diag.sayParts(&.{ text, msg });
    return 2;
}

pub fn main(args: []const []const u8) u8 {
    const gpa = diag.gpa;
    var o = opts.Parser.init(args);
    var n_arg: ?[]const u8 = null;
    while (o.next("f:n:") catch return 2) |c| switch (c) {
        'f' => prefix = o.arg,
        'n' => n_arg = o.arg,
        else => unreachable,
    };
    if (n_arg) |a| digits = numconv.parsePositive(a) orelse return diag.usage("invalid number: ", a);
    const ops = o.operands();
    if (ops.len < 2) return diag.usageMsg("missing operand");
    const pats = gpa.alloc(Pattern, ops.len - 1) catch diag.oom();
    for (ops[1..], pats) |p, *pat| {
        if (numconv.parsePositive(p)) |v| {
            pat.* = .{ .line = v };
        } else if (p.len >= 2 and p[0] == '/' and p[p.len - 1] == '/') {
            pat.* = .{ .text = p[1 .. p.len - 1] };
        } else return diag.usage("invalid argument: ", p);
    }
    var data: std.ArrayList(u8) = .empty;
    stream.readOperand(ops[0], &data) catch |e| {
        diag.fileError(ops[0], e);
        return 2;
    };
    // starts[k] is the offset of line k; starts[nlines] is the end of input.
    var starts: std.ArrayList(usize) = .empty;
    starts.append(gpa, 0) catch diag.oom();
    var it = lines.Splitter.init(data.items);
    while (it.next()) |_| starts.append(gpa, it.pos) catch diag.oom();
    const nlines = starts.items.len - 1;
    const d = data.items;
    var p: usize = 0;
    for (pats, ops[1..], 0..) |pat, text, idx| switch (pat) {
        .line => |v| {
            const t = v - 1;
            if (!(p <= t and t <= nlines) or (t == p and idx > 0)) return fail(text, ": line number out of range");
            const ti: usize = @intCast(t);
            if (!emit(starts.items, d, p, ti)) return 2;
            p = ti;
        },
        .text => |needle| {
            var i = if (idx == 0) p else p + 1;
            while (i < nlines and std.mem.indexOf(u8, lines.content(d[starts.items[i]..starts.items[i + 1]]), needle) == null) i += 1;
            if (i >= nlines) return fail(text, ": match not found");
            if (!emit(starts.items, d, p, i)) return 2;
            p = i;
        },
    };
    if (!emit(starts.items, d, p, nlines)) return 2;
    return 0;
}
