//! find [PATH]... [EXPRESSION] (spec/standard.md): pre-order, sorted, links not followed.
const std = @import("std");
const diag = @import("../lib/diag.zig");
const fsx = @import("../lib/fsx.zig");
const numconv = @import("../lib/numconv.zig");
const stream = @import("../lib/stream.zig");

const Test = union(enum) { name: []const u8, kind: u8, empty };

var tests: std.ArrayList(Test) = .empty;
var mindepth: u64 = 0;
var maxdepth: ?u64 = null;
var status: u8 = 0;

/// Glob match of the whole name (spec/standard.md section 1).
fn glob(pat: []const u8, name: []const u8) bool {
    var pi: usize = 0;
    var ni: usize = 0;
    while (pi < pat.len) {
        var c = pat[pi];
        if (c == '*') {
            while (pi < pat.len and pat[pi] == '*') pi += 1;
            if (pi == pat.len) return true;
            var k = ni;
            while (k <= name.len) : (k += 1) {
                if (glob(pat[pi..], name[k..])) return true;
            }
            return false;
        }
        if (ni >= name.len) return false;
        if (c == '?') {
            pi += 1;
            ni += 1;
            continue;
        }
        if (c == '[') {
            var end = pi + 1;
            if (end < pat.len and (pat[end] == '!' or pat[end] == '^')) end += 1;
            if (end < pat.len and pat[end] == ']') end += 1;
            while (end < pat.len and pat[end] != ']') end += 1;
            if (end < pat.len) {
                var body = pat[pi + 1 .. end];
                const neg = body.len > 0 and (body[0] == '!' or body[0] == '^');
                if (neg) body = body[1..];
                var hit = false;
                var k: usize = 0;
                while (k < body.len) {
                    if (k + 2 < body.len and body[k + 1] == '-') {
                        if (body[k] <= name[ni] and name[ni] <= body[k + 2]) hit = true;
                        k += 3;
                    } else {
                        if (body[k] == name[ni]) hit = true;
                        k += 1;
                    }
                }
                if (hit == neg) return false;
                pi = end + 1;
                ni += 1;
                continue;
            }
        }
        if (c == '\\' and pi + 1 < pat.len) {
            pi += 1;
            c = pat[pi];
        }
        if (c != name[ni]) return false;
        pi += 1;
        ni += 1;
    }
    return ni == name.len;
}

fn matches(path: []const u8, name: []const u8, s: fsx.Stat) bool {
    for (tests.items) |t| switch (t) {
        .name => |p| if (!glob(p, name)) return false,
        .kind => |k| {
            const ok = switch (k) {
                'f' => s.isReg(),
                'd' => s.isDir(),
                else => s.isLink(),
            };
            if (!ok) return false;
        },
        .empty => {
            if (s.isReg()) {
                if (s.size != 0) return false;
            } else if (s.isDir()) {
                var l = fsx.listDir(path) catch return false;
                defer l.deinit();
                if (l.names.items.len != 0) return false;
            } else return false;
        },
    };
    return true;
}

/// Prints path if it qualifies, then descends; path is restored on return.
fn visit(path: *std.ArrayList(u8), name: []const u8, s: fsx.Stat, depth: u64) void {
    if (depth >= mindepth and matches(path.items, name, s)) {
        stream.write(path.items);
        stream.byte('\n');
    }
    if (!s.isDir() or (maxdepth != null and depth >= maxdepth.?)) return;
    var l = fsx.listDir(path.items) catch |e| {
        diag.fileError(path.items, e);
        status = 2;
        return;
    };
    defer l.deinit();
    for (l.names.items) |n| {
        const old = fsx.pushChild(path, n);
        defer path.shrinkRetainingCapacity(old);
        const cs = fsx.lstat(path.items) catch |e| {
            diag.fileError(path.items, e);
            status = 2;
            continue;
        };
        visit(path, n, cs, depth + 1);
    }
}

pub fn main(args: []const []const u8) u8 {
    const gpa = diag.gpa;
    var k: usize = 1;
    while (k < args.len and !(args[k].len > 0 and args[k][0] == '-')) k += 1;
    const paths: []const []const u8 = if (k > 1) args[1..k] else &.{"."};
    while (k < args.len) {
        const a = args[k];
        if (std.mem.eql(u8, a, "-print") or std.mem.eql(u8, a, "-empty")) {
            if (a[1] == 'e') tests.append(gpa, .empty) catch diag.oom();
            k += 1;
            continue;
        }
        const known = [_][]const u8{ "-name", "-type", "-maxdepth", "-mindepth" };
        const which = for (known, 0..) |kn, i| {
            if (std.mem.eql(u8, a, kn)) break i;
        } else return diag.usage("invalid argument: ", a);
        if (k + 1 >= args.len) return diag.usage("missing argument: ", a);
        const v = args[k + 1];
        switch (which) {
            0 => tests.append(gpa, .{ .name = v }) catch diag.oom(),
            1 => {
                if (v.len != 1 or std.mem.indexOfScalar(u8, "fdl", v[0]) == null) return diag.usage("invalid argument: ", v);
                tests.append(gpa, .{ .kind = v[0] }) catch diag.oom();
            },
            2 => maxdepth = numconv.parseCount(v) orelse return diag.usage("invalid number: ", v),
            else => mindepth = numconv.parseCount(v) orelse return diag.usage("invalid number: ", v),
        }
        k += 2;
    }
    var path: std.ArrayList(u8) = .empty;
    for (paths) |p| {
        const s = fsx.lstat(p) catch |e| {
            diag.fileError(p, e);
            status = 2;
            continue;
        };
        // -name sees the operand's last component (trailing slashes removed).
        const trimmed = std.mem.trimEnd(u8, p, "/");
        const last = if (trimmed.len == 0) (if (p.len > 0) "/" else "") else trimmed[if (std.mem.lastIndexOfScalar(u8, trimmed, '/')) |i| i + 1 else 0..];
        path.clearRetainingCapacity();
        path.appendSlice(gpa, p) catch diag.oom();
        visit(&path, last, s, 0);
    }
    return status;
}
