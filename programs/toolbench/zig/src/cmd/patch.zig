//! patch [-p N] [-R] [-i PATCHFILE] [FILE] (spec/full.md section 7):
//! applies a unified diff.
const std = @import("std");
const diag = @import("../lib/diag.zig");
const fsx = @import("../lib/fsx.zig");
const lines = @import("../lib/lines.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

const gpa = diag.gpa;

const Lines = std.ArrayList([]const u8);

const Hunk = struct { s1: u64, c1: u64, old: []const []const u8, s2: u64, c2: u64, new: []const []const u8 };

const Section = struct { old: []const u8, new: []const u8, hunks: []Hunk };

const Bad = error{Bad};

fn splitLines(data: []const u8) Lines {
    var l: Lines = .empty;
    var it = lines.Splitter.init(data);
    while (it.next()) |raw| l.append(gpa, raw) catch diag.oom();
    return l;
}

fn digits(s: []const u8, i: *usize) Bad!u64 {
    const start = i.*;
    while (i.* < s.len and s[i.*] >= '0' and s[i.*] <= '9') i.* += 1;
    return numconv.parseCount(s[start..i.*]) orelse error.Bad;
}

/// `@@ -S1[,C1] +S2[,C2] @@` optionally followed by a space and text.
fn parseHeader(line: []const u8) Bad![4]u64 {
    const s = lines.content(line);
    if (!std.mem.startsWith(u8, s, "@@ -")) return error.Bad;
    var i: usize = 4;
    var r: [4]u64 = undefined;
    r[0] = try digits(s, &i);
    r[1] = 1;
    if (i < s.len and s[i] == ',') {
        i += 1;
        r[1] = try digits(s, &i);
    }
    if (!std.mem.startsWith(u8, s[i..], " +")) return error.Bad;
    i += 2;
    r[2] = try digits(s, &i);
    r[3] = 1;
    if (i < s.len and s[i] == ',') {
        i += 1;
        r[3] = try digits(s, &i);
    }
    if (!std.mem.startsWith(u8, s[i..], " @@")) return error.Bad;
    i += 3;
    if (i < s.len and s[i] != ' ') return error.Bad;
    return r;
}

/// The marker-less text of a hunk line, always ending with LF.
fn hunkText(line: []const u8) []const u8 {
    if (line[line.len - 1] == '\n') return line[1..];
    const t = gpa.alloc(u8, line.len) catch diag.oom();
    @memcpy(t[0 .. line.len - 1], line[1..]);
    t[line.len - 1] = '\n';
    return t;
}

const Last = enum { none, both, old, new };

fn noNewline(last: Last, old: *Lines, new: *Lines) Bad!void {
    switch (last) {
        .none => return error.Bad,
        .both => {
            chop(old);
            chop(new);
        },
        .old => chop(old),
        .new => chop(new),
    }
}

fn chop(l: *Lines) void {
    const t = &l.items[l.items.len - 1];
    t.* = t.*[0 .. t.len - 1];
}

fn parseHunk(ls: []const []const u8, i: *usize) Bad!Hunk {
    const h = try parseHeader(ls[i.*]);
    var old: Lines = .empty;
    var new: Lines = .empty;
    var need_o = h[1];
    var need_n = h[3];
    var last: Last = .none;
    i.* += 1;
    while (need_o > 0 or need_n > 0) {
        if (i.* >= ls.len) return error.Bad;
        const ln = ls[i.*];
        const mark = ln[0];
        if (mark == ' ' and need_o > 0 and need_n > 0) {
            const t = hunkText(ln);
            old.append(gpa, t) catch diag.oom();
            new.append(gpa, t) catch diag.oom();
            need_o -= 1;
            need_n -= 1;
            last = .both;
        } else if (mark == '-' and need_o > 0) {
            old.append(gpa, hunkText(ln)) catch diag.oom();
            need_o -= 1;
            last = .old;
        } else if (mark == '+' and need_n > 0) {
            new.append(gpa, hunkText(ln)) catch diag.oom();
            need_n -= 1;
            last = .new;
        } else if (mark == '\\') {
            try noNewline(last, &old, &new);
            last = .none;
        } else return error.Bad;
        i.* += 1;
    }
    if (i.* < ls.len and ls[i.*][0] == '\\') {
        try noNewline(last, &old, &new);
        i.* += 1;
    }
    return .{ .s1 = h[0], .c1 = h[1], .old = old.items, .s2 = h[2], .c2 = h[3], .new = new.items };
}

fn patchName(rest: []const u8) []const u8 {
    const c = lines.content(rest);
    return c[0 .. std.mem.indexOfScalar(u8, c, '\t') orelse c.len];
}

fn parsePatch(data: []const u8) Bad![]Section {
    const ls = splitLines(data).items;
    var sections: std.ArrayList(Section) = .empty;
    var i: usize = 0;
    while (i < ls.len) {
        if (std.mem.startsWith(u8, ls[i], "--- ") and i + 1 < ls.len and std.mem.startsWith(u8, ls[i + 1], "+++ ")) {
            const old = patchName(ls[i][4..]);
            const new = patchName(ls[i + 1][4..]);
            i += 2;
            var hunks: std.ArrayList(Hunk) = .empty;
            while (i < ls.len and std.mem.startsWith(u8, ls[i], "@@")) {
                hunks.append(gpa, try parseHunk(ls, &i)) catch diag.oom();
            }
            if (hunks.items.len == 0) return error.Bad;
            sections.append(gpa, .{ .old = old, .new = new, .hunks = hunks.items }) catch diag.oom();
        } else i += 1;
    }
    if (sections.items.len == 0) return error.Bad;
    return sections.items;
}

fn stripComponents(name0: []const u8, n: u64) []const u8 {
    var name = name0;
    var k: u64 = 0;
    while (k < n) : (k += 1) {
        const j = std.mem.indexOfScalar(u8, name, '/') orelse return "";
        name = std.mem.trimStart(u8, name[j..], "/");
    }
    return name;
}

fn sameLines(a: []const []const u8, b: []const []const u8) bool {
    for (a, b) |x, y| if (!std.mem.eql(u8, x, y)) return false;
    return true;
}

fn writeI64(v: i64) void {
    var b: [21]u8 = undefined;
    stream.write(numconv.formatI64(v, &b));
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var reverse = false;
    var strip_arg: ?[]const u8 = null;
    var input: []const u8 = "-";
    while (o.next("Rp:i:") catch return 2) |c| switch (c) {
        'R' => reverse = true,
        'p' => strip_arg = o.arg,
        'i' => input = o.arg,
        else => unreachable,
    };
    const strip: u64 = if (strip_arg) |a| numconv.parseCount(a) orelse return diag.usage("invalid number: ", a) else 0;
    const ops = o.operands();
    if (ops.len > 1) return diag.usage("extra operand: ", ops[1]);
    var data: std.ArrayList(u8) = .empty;
    stream.readOperand(input, &data) catch |e| {
        diag.fileError(input, e);
        return 2;
    };
    const sections = parsePatch(data.items) catch {
        diag.fileMsg(input, "invalid input");
        return 2;
    };
    var failed = false;
    var missing = false;
    for (sections) |sec| {
        const target = if (ops.len > 0) ops[0] else stripComponents(if (std.mem.eql(u8, sec.new, "/dev/null")) sec.old else sec.new, strip);
        var file: std.ArrayList(u8) = .empty;
        var text: Lines = .empty;
        if (stream.readOperand(target, &file)) {
            text = splitLines(file.items);
        } else |e| {
            if (!(e == error.NoEnt and std.mem.eql(u8, sec.old, "/dev/null"))) {
                diag.fileError(target, e);
                missing = true;
                continue;
            }
        }
        stream.write("patching file ");
        stream.write(target);
        stream.byte('\n');
        var delta: i64 = 0;
        var last_off: i64 = 0;
        for (sec.hunks, 1..) |h0, k| {
            var h = h0;
            if (reverse) h = .{ .s1 = h0.s2, .c1 = h0.c2, .old = h0.new, .s2 = h0.s1, .c2 = h0.c1, .new = h0.old };
            const stated: i64 = @intCast(if (h.c1 > 0) h.s1 else h.s1 + 1);
            const base = stated + delta;
            const guess = base + last_off;
            const hi: i64 = @as(i64, @intCast(text.items.len)) - @as(i64, @intCast(h.old.len)) + 1;
            var found: ?i64 = null;
            var d: i64 = 0;
            search: while (guess + d <= hi or guess - d >= 1) : (d += 1) {
                const cands = [2]i64{ guess + d, guess - d };
                for (cands[0..if (d == 0) 1 else 2]) |L| {
                    if (L >= 1 and L <= hi) {
                        const at: usize = @intCast(L - 1);
                        if (sameLines(text.items[at .. at + h.old.len], h.old)) {
                            found = L;
                            break :search;
                        }
                    }
                }
            }
            var kb: [20]u8 = undefined;
            const kd = numconv.formatU64(k, &kb);
            const at = found orelse {
                stream.write("Hunk #");
                stream.write(kd);
                stream.write(" FAILED at ");
                stream.writeU64(h.s1);
                stream.write(".\n");
                failed = true;
                continue;
            };
            const off = at - base;
            if (off != 0) {
                stream.write("Hunk #");
                stream.write(kd);
                stream.write(" succeeded at ");
                writeI64(at);
                stream.write(" (offset ");
                writeI64(off);
                stream.write(if (off == 1 or off == -1) " line).\n" else " lines).\n");
            }
            const start: usize = @intCast(at - 1);
            text.replaceRange(gpa, start, h.old.len, h.new) catch diag.oom();
            delta += @as(i64, @intCast(h.new.len)) - @as(i64, @intCast(h.old.len));
            last_off = off;
        }
        var result: std.ArrayList(u8) = .empty;
        defer result.deinit(gpa);
        for (text.items) |t| result.appendSlice(gpa, t) catch diag.oom();
        if (std.mem.eql(u8, sec.new, "/dev/null") and result.items.len == 0) {
            fsx.unlink(target) catch |e| {
                diag.fileError(target, e);
                missing = true;
            };
        } else if (!fsx.putFile(target, result.items)) missing = true;
    }
    return if (missing) 2 else if (failed) 1 else 0;
}
