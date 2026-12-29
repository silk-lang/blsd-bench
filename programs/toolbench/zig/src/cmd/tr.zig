//! tr [-ds] SET1 [SET2] (spec/small.md): translate, delete or squeeze stdin.
const std = @import("std");
const diag = @import("../lib/diag.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

const Atom = struct { v: u8, dash: bool };

fn isOctal(c: u8) bool {
    return c >= '0' and c <= '7';
}

fn octal(digits: []const u8) u16 {
    var v: u16 = 0;
    for (digits) |d| v = v * 8 + (d - '0');
    return v;
}

/// Expands a SET into byte values; null if a range runs backwards.
fn parseSet(s: []const u8) ?[]u8 {
    const gpa = diag.gpa;
    var atoms: std.ArrayList(Atom) = .empty;
    defer atoms.deinit(gpa);
    var i: usize = 0;
    while (i < s.len) {
        const c = s[i];
        if (c != '\\' or i + 1 == s.len) {
            atoms.append(gpa, .{ .v = c, .dash = c == '-' }) catch diag.oom();
            i += 1;
            continue;
        }
        var v: u8 = undefined;
        switch (s[i + 1]) {
            '\\' => v = '\\',
            'n' => v = '\n',
            't' => v = '\t',
            '0'...'7' => {
                var j = i + 1;
                while (j < s.len and j < i + 4 and isOctal(s[j])) j += 1;
                // A three-digit value above 0377 keeps only its first two digits.
                if (octal(s[i + 1 .. j]) > 255) j -= 1;
                atoms.append(gpa, .{ .v = @intCast(octal(s[i + 1 .. j])), .dash = false }) catch diag.oom();
                i = j;
                continue;
            },
            else => {
                // The backslash stands for itself; the next byte is read normally.
                atoms.append(gpa, .{ .v = '\\', .dash = false }) catch diag.oom();
                i += 1;
                continue;
            },
        }
        atoms.append(gpa, .{ .v = v, .dash = false }) catch diag.oom();
        i += 2;
    }
    var out: std.ArrayList(u8) = .empty;
    const a = atoms.items;
    var k: usize = 0;
    while (k < a.len) {
        if (k + 2 < a.len and a[k + 1].dash) {
            const lo = a[k].v;
            const hi = a[k + 2].v;
            if (hi < lo) return null;
            var b: u16 = lo;
            while (b <= hi) : (b += 1) out.append(gpa, @intCast(b)) catch diag.oom();
            k += 3;
        } else {
            out.append(gpa, a[k].v) catch diag.oom();
            k += 1;
        }
    }
    return out.items;
}

var in_buf: [65536]u8 = undefined;

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var delete = false;
    var squeeze = false;
    while (o.next("ds") catch return 2) |c| switch (c) {
        'd' => delete = true,
        's' => squeeze = true,
        else => unreachable,
    };
    const ops = o.operands();
    if (ops.len < 1) return diag.usageMsg("missing operand");
    const needs2 = delete == squeeze;
    const max: usize = if (delete and !squeeze) 1 else 2;
    if (needs2 and ops.len < 2) return diag.usageMsg("missing operand");
    if (ops.len > max) return diag.usage("extra operand: ", ops[max]);
    const set1 = parseSet(ops[0]) orelse return diag.usage("invalid argument: ", ops[0]);
    const set2: ?[]u8 = if (ops.len > 1) parseSet(ops[1]) orelse return diag.usage("invalid argument: ", ops[1]) else null;
    if (set2) |s2| {
        if (s2.len == 0 and !delete) return diag.usage("invalid argument: ", "");
    }

    var map: [256]u8 = undefined;
    for (&map, 0..) |*m, b| m.* = @intCast(b);
    var del: [256]bool = @splat(false);
    var sq: [256]bool = @splat(false);
    if (delete) {
        for (set1) |b| del[b] = true;
        if (set2) |s2| {
            for (s2) |b| sq[b] = true;
        }
    } else if (set2) |s2| {
        for (set1, 0..) |b, i| map[b] = s2[@min(i, s2.len - 1)];
        for (s2) |b| sq[b] = true;
    } else {
        for (set1) |b| sq[b] = true;
    }
    if (!squeeze) sq = @splat(false);

    var last: ?u8 = null;
    while (true) {
        const got = stream.read(0, &in_buf) catch |e| {
            diag.fileError("-", e);
            return 2;
        };
        if (got == 0) break;
        var n: usize = 0;
        for (in_buf[0..got]) |b| {
            if (del[b]) continue;
            const c = map[b];
            if (sq[c] and last == c) continue;
            last = c;
            in_buf[n] = c;
            n += 1;
        }
        stream.write(in_buf[0..n]);
    }
    return 0;
}
