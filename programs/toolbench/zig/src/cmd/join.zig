//! join [-t SEP] [-1 FIELD] [-2 FIELD] [-a N] [-v N] FILE1 FILE2 (spec/standard.md)
const std = @import("std");
const diag = @import("../lib/diag.zig");
const lines = @import("../lib/lines.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

/// A line split into its join key and the other fields, in order.
const Rec = struct { key: []const u8, rest: []const []const u8 };

var sep: ?u8 = null;

fn isBlank(b: u8) bool {
    return b == ' ' or b == '\t';
}

fn fieldsOf(line: []const u8, out: *std.ArrayList([]const u8)) void {
    const gpa = diag.gpa;
    if (sep) |s| {
        var it = std.mem.splitScalar(u8, line, s);
        while (it.next()) |f| out.append(gpa, f) catch diag.oom();
        return;
    }
    var i: usize = 0;
    while (true) {
        while (i < line.len and isBlank(line[i])) i += 1;
        if (i >= line.len) return;
        const j = i;
        while (i < line.len and !isBlank(line[i])) i += 1;
        out.append(gpa, line[j..i]) catch diag.oom();
    }
}

fn records(data: []const u8, field: u64) []Rec {
    const gpa = diag.gpa;
    var out: std.ArrayList(Rec) = .empty;
    var fs: std.ArrayList([]const u8) = .empty;
    defer fs.deinit(gpa);
    var it = lines.Splitter.init(data);
    while (it.next()) |l| {
        fs.clearRetainingCapacity();
        fieldsOf(lines.content(l), &fs);
        var rec = Rec{ .key = "", .rest = undefined };
        var rest: std.ArrayList([]const u8) = .empty;
        for (fs.items, 1..) |f, i| {
            if (i == field) rec.key = f else rest.append(gpa, f) catch diag.oom();
        }
        rec.rest = rest.items;
        out.append(gpa, rec) catch diag.oom();
    }
    return out.items;
}

fn put(key: []const u8, a: []const []const u8, b: []const []const u8) void {
    const s: u8 = sep orelse ' ';
    stream.write(key);
    for (a) |f| {
        stream.byte(s);
        stream.write(f);
    }
    for (b) |f| {
        stream.byte(s);
        stream.write(f);
    }
    stream.byte('\n');
}

fn groupEnd(r: []const Rec, i: usize) usize {
    var j = i;
    while (j < r.len and std.mem.eql(u8, r[j].key, r[i].key)) j += 1;
    return j;
}

fn putAll(r: []const Rec) void {
    for (r) |x| put(x.key, x.rest, &.{});
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var fields = [2]u64{ 1, 1 };
    var unpaired = [2]bool{ false, false };
    var only = false;
    while (o.next("t:1:2:a:v:") catch return 2) |c| switch (c) {
        't' => {
            if (o.arg.len != 1) return diag.usage("invalid argument: ", o.arg);
            sep = o.arg[0];
        },
        '1', '2' => fields[c - '1'] = numconv.parsePositive(o.arg) orelse return diag.usage("invalid number: ", o.arg),
        'a', 'v' => {
            if (o.arg.len != 1 or (o.arg[0] != '1' and o.arg[0] != '2')) return diag.usage("invalid argument: ", o.arg);
            unpaired[o.arg[0] - '1'] = true;
            if (c == 'v') only = true;
        },
        else => unreachable,
    };
    const ops = o.operands();
    if (ops.len < 2) return diag.usageMsg("missing operand");
    if (ops.len > 2) return diag.usage("extra operand: ", ops[2]);
    var data: [2]std.ArrayList(u8) = .{ .empty, .empty };
    for (ops, &data) |op, *d| stream.readOperand(op, d) catch |e| {
        diag.fileError(op, e);
        return 2;
    };
    const a = records(data[0].items, fields[0]);
    const b = records(data[1].items, fields[1]);
    var i: usize = 0;
    var j: usize = 0;
    while (i < a.len and j < b.len) {
        switch (std.mem.order(u8, a[i].key, b[j].key)) {
            .lt => {
                const e = groupEnd(a, i);
                if (unpaired[0]) putAll(a[i..e]);
                i = e;
            },
            .gt => {
                const e = groupEnd(b, j);
                if (unpaired[1]) putAll(b[j..e]);
                j = e;
            },
            .eq => {
                const ea = groupEnd(a, i);
                const eb = groupEnd(b, j);
                if (!only) {
                    for (a[i..ea]) |x| for (b[j..eb]) |y| put(x.key, x.rest, y.rest);
                }
                i = ea;
                j = eb;
            },
        }
    }
    if (unpaired[0]) putAll(a[i..]);
    if (unpaired[1]) putAll(b[j..]);
    return 0;
}
