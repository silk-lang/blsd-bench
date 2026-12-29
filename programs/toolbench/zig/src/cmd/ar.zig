//! ar KEY ARCHIVE [FILE]... (spec/full.md section 8): the common `!<arch>` format.
const std = @import("std");
const archive = @import("../lib/archive.zig");
const diag = @import("../lib/diag.zig");
const fsx = @import("../lib/fsx.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

const gpa = diag.gpa;
const magic = "!<arch>\n";

const Member = struct { name: []const u8, body: []const u8 };

fn parse(data: []const u8) ?std.ArrayList(Member) {
    if (!std.mem.startsWith(u8, data, magic)) return null;
    var ms: std.ArrayList(Member) = .empty;
    var pos: usize = 8;
    const n = data.len;
    while (pos < n) {
        if (n - pos < 60) return null;
        const h = data[pos..][0..60];
        if (!std.mem.eql(u8, h[58..60], "`\n")) return null;
        var name = std.mem.trimEnd(u8, h[0..16], " ");
        if (name.len > 0 and name[name.len - 1] == '/') name = name[0 .. name.len - 1];
        const sf = std.mem.trimEnd(u8, h[48..58], " ");
        if (sf.len == 0) return null;
        var size: u64 = 0;
        for (sf) |c| {
            if (c < '0' or c > '9') return null;
            size = std.math.mul(u64, size, 10) catch return null;
            size = std.math.add(u64, size, c - '0') catch return null;
        }
        pos += 60;
        if (size > n - pos) return null;
        const sz: usize = @intCast(size);
        ms.append(gpa, .{ .name = name, .body = data[pos..][0..sz] }) catch diag.oom();
        pos += sz + (sz & 1);
    }
    return ms;
}

fn padded(out: *std.ArrayList(u8), s: []const u8, width: usize) void {
    out.appendSlice(gpa, s) catch diag.oom();
    if (s.len < width) out.appendNTimes(gpa, ' ', width - s.len) catch diag.oom();
}

fn write(path: []const u8, ms: []const Member) bool {
    var out: std.ArrayList(u8) = .empty;
    defer out.deinit(gpa);
    out.appendSlice(gpa, magic) catch diag.oom();
    for (ms) |m| {
        const nm = std.mem.concat(gpa, u8, &.{ m.name, "/" }) catch diag.oom();
        defer gpa.free(nm);
        padded(&out, nm, 16);
        padded(&out, "0", 12);
        padded(&out, "0", 6);
        padded(&out, "0", 6);
        padded(&out, "644", 8);
        var b: [20]u8 = undefined;
        padded(&out, numconv.formatU64(m.body.len, &b), 10);
        out.appendSlice(gpa, "`\n") catch diag.oom();
        out.appendSlice(gpa, m.body) catch diag.oom();
        if (m.body.len & 1 != 0) out.append(gpa, '\n') catch diag.oom();
    }
    const fd = fsx.open(path, .{ .ACCMODE = .WRONLY, .CREAT = true, .TRUNC = true }, 0o666) catch |e| {
        diag.fileError(path, e);
        return false;
    };
    defer fsx.close(fd);
    fsx.writeAll(fd, out.items) catch |e| {
        diag.fileError(path, e);
        return false;
    };
    return true;
}

fn line(prefix: []const u8, name: []const u8) void {
    stream.write(prefix);
    stream.write(name);
    stream.byte('\n');
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    if (o.next("") catch return 2) |_| unreachable;
    const ops = o.operands();
    if (ops.len < 1) return diag.usageMsg("missing operand");
    const key = ops[0];
    if (key.len == 0 or std.mem.indexOfScalar(u8, "rdtxp", key[0]) == null) return diag.usage("invalid argument: ", key);
    for (key[1..]) |c| if (c != 'c' and c != 'v') return diag.usage("invalid argument: ", key);
    if (ops.len < 2) return diag.usageMsg("missing operand");
    const op = key[0];
    const verbose = std.mem.indexOfScalar(u8, key[1..], 'v') != null;
    const path = ops[1];
    const names = ops[2..];
    var data: std.ArrayList(u8) = .empty;
    stream.readOperand(path, &data) catch |e| {
        if (!(e == error.NoEnt and op == 'r')) {
            diag.fileError(path, e);
            return 2;
        }
        data.clearRetainingCapacity();
        data.appendSlice(gpa, magic) catch diag.oom();
    };
    var ms = parse(data.items) orelse {
        diag.fileMsg(path, "invalid input");
        return 2;
    };
    var failed = false;
    switch (op) {
        'r' => {
            for (names) |f| {
                const mname = if (std.mem.lastIndexOfScalar(u8, f, '/')) |k| f[k + 1 ..] else f;
                if (mname.len > 15) {
                    diag.fileMsg(f, "name too long");
                    failed = true;
                    continue;
                }
                var body: std.ArrayList(u8) = .empty;
                stream.readOperand(f, &body) catch |e| {
                    diag.fileError(f, e);
                    failed = true;
                    continue;
                };
                for (ms.items) |*m| {
                    if (std.mem.eql(u8, m.name, mname)) {
                        m.body = body.items;
                        break;
                    }
                } else ms.append(gpa, .{ .name = mname, .body = body.items }) catch diag.oom();
                if (verbose) line("a - ", mname);
            }
            if (!write(path, ms.items)) return 2;
        },
        'd' => {
            for (names) |nm| {
                for (ms.items, 0..) |m, k| {
                    if (std.mem.eql(u8, m.name, nm)) {
                        _ = ms.orderedRemove(k);
                        if (verbose) line("d - ", nm);
                        break;
                    }
                } else {
                    diag.fileMsg(nm, "not found");
                    failed = true;
                }
            }
            if (!write(path, ms.items)) return 2;
        },
        else => {
            var chosen: std.ArrayList(Member) = .empty;
            if (names.len > 0) {
                for (names) |nm| {
                    var hit = false;
                    for (ms.items) |m| if (std.mem.eql(u8, m.name, nm)) {
                        chosen.append(gpa, m) catch diag.oom();
                        hit = true;
                    };
                    if (!hit) {
                        diag.fileMsg(nm, "not found");
                        failed = true;
                    }
                }
            } else chosen = ms;
            for (chosen.items) |m| switch (op) {
                't' => {
                    if (verbose) {
                        stream.write("rw-r--r-- 0/0 ");
                        stream.writeU64(m.body.len);
                        stream.byte(' ');
                    }
                    line("", m.name);
                },
                'p' => stream.write(m.body),
                else => {
                    if (!fsx.putFile(m.name, m.body)) {
                        failed = true;
                        continue;
                    }
                    if (verbose) line("x - ", m.name);
                },
            };
        },
    }
    return if (failed) 2 else 0;
}
