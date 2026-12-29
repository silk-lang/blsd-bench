//! tar -c|-t|-x [-v] [-f ARCHIVE] [-C DIR] [PATH]... (spec/full.md section 8): ustar.
const std = @import("std");
const linux = std.os.linux;
const archive = @import("../lib/archive.zig");
const diag = @import("../lib/diag.zig");
const fsx = @import("../lib/fsx.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

const gpa = diag.gpa;

fn rawLine(text: []const u8) void {
    const l = gpa.alloc(u8, text.len + 1) catch diag.oom();
    defer gpa.free(l);
    @memcpy(l[0..text.len], text);
    l[text.len] = '\n';
    _ = diag.writeAll(2, l);
}

fn enterDir(dir: ?[]const u8) bool {
    const d = dir orelse return true;
    fsx.chdir(d) catch |e| {
        diag.fileError(d, e);
        return false;
    };
    return true;
}

// ---------------------------------------------------------------- create

fn splitName(name: []const u8) ?[2][]const u8 {
    if (name.len <= 100) return .{ "", name };
    for (name, 0..) |c, i| {
        if (c == '/' and name.len - i - 1 <= 100) {
            if (name.len - i - 1 >= 1 and i <= 155) return .{ name[0..i], name[i + 1 ..] };
            return null;
        }
    }
    return null;
}

fn putOctal(h: *[512]u8, off: usize, v: u64, width: usize) void {
    var b: [32]u8 = undefined;
    const d = archive.octal(&b, v, width);
    @memcpy(h[off..][0..d.len], d);
    h[off + d.len] = 0;
}

fn header(name: []const u8, mode: u64, size: u64, mtime: i64, typ: u8, link: []const u8) ?[512]u8 {
    const parts = splitName(name) orelse return null;
    if (link.len > 100) return null;
    var h: [512]u8 = @splat(0);
    @memcpy(h[0..parts[1].len], parts[1]);
    putOctal(&h, 100, mode, 7);
    putOctal(&h, 108, 0, 7);
    putOctal(&h, 116, 0, 7);
    putOctal(&h, 124, size, 11);
    putOctal(&h, 136, @bitCast(mtime), 11);
    @memset(h[148..156], ' ');
    h[156] = typ;
    @memcpy(h[157..][0..link.len], link);
    @memcpy(h[257..263], "ustar\x00");
    @memcpy(h[263..265], "00");
    putOctal(&h, 329, 0, 7);
    putOctal(&h, 337, 0, 7);
    @memcpy(h[345..][0..parts[0].len], parts[0]);
    var sum: u64 = 0;
    for (h) |b| sum += b;
    putOctal(&h, 148, sum, 6);
    h[155] = ' ';
    return h;
}

const Creator = struct {
    out: std.ArrayList(u8) = .empty,
    verbose: bool,
    failed: bool = false,

    fn add(c: *Creator, path: []const u8) void {
        const s = fsx.lstat(path) catch |e| {
            diag.fileError(path, e);
            c.failed = true;
            return;
        };
        var body: std.ArrayList(u8) = .empty;
        defer body.deinit(gpa);
        var link: std.ArrayList(u8) = .empty;
        defer link.deinit(gpa);
        var name: []const u8 = path;
        var typ: u8 = '0';
        var slashed: ?[]u8 = null;
        defer if (slashed) |x| gpa.free(x);
        if (s.isDir()) {
            typ = '5';
            if (path.len == 0 or path[path.len - 1] != '/') {
                slashed = std.mem.concat(gpa, u8, &.{ path, "/" }) catch diag.oom();
                name = slashed.?;
            }
        } else if (s.isLink()) {
            typ = '2';
            fsx.readLink(path, &link) catch |e| {
                diag.fileError(path, e);
                c.failed = true;
                return;
            };
        } else if (s.isReg()) {
            fsx.readFile(path, &body) catch |e| {
                diag.fileError(path, e);
                c.failed = true;
                return;
            };
        } else {
            diag.fileError(path, error.Io);
            c.failed = true;
            return;
        }
        if (header(name, s.mode & 0o7777, body.items.len, s.mtime, typ, link.items)) |h| {
            c.out.appendSlice(gpa, &h) catch diag.oom();
            c.out.appendSlice(gpa, body.items) catch diag.oom();
            c.out.appendNTimes(gpa, 0, (512 - body.items.len % 512) % 512) catch diag.oom();
            if (c.verbose) rawLine(name);
        } else {
            diag.fileMsg(path, "name too long");
            c.failed = true;
        }
        if (typ != '5') return;
        var l = fsx.listDir(path) catch |e| {
            diag.fileError(path, e);
            c.failed = true;
            return;
        };
        defer l.deinit();
        for (l.names.items) |n| {
            const ch = fsx.child(path, n);
            defer gpa.free(ch);
            c.add(ch);
        }
    }
};

fn create(file: []const u8, dir: ?[]const u8, ops: []const []const u8, verbose: bool) u8 {
    var fd: ?linux.fd_t = null;
    if (!std.mem.eql(u8, file, "-")) {
        fd = fsx.open(file, .{ .ACCMODE = .WRONLY, .CREAT = true, .TRUNC = true }, 0o666) catch |e| {
            diag.fileError(file, e);
            return 2;
        };
    }
    defer if (fd) |f| fsx.close(f);
    if (!enterDir(dir)) return 2;
    var c = Creator{ .verbose = verbose };
    defer c.out.deinit(gpa);
    for (ops) |p| c.add(p);
    c.out.appendNTimes(gpa, 0, 1024) catch diag.oom();
    c.out.appendNTimes(gpa, 0, (10240 - c.out.items.len % 10240) % 10240) catch diag.oom();
    if (fd) |f| {
        fsx.writeAll(f, c.out.items) catch |e| {
            diag.fileError(file, e);
            return 2;
        };
    } else stream.write(c.out.items);
    return if (c.failed) 2 else 0;
}

// ---------------------------------------------------------------- list and extract

const Raw = struct { name: []const u8, typ: u8, mode: u64, size: u64, mtime: u64, link: []const u8, body: []const u8 };

const Members = struct {
    data: []const u8,
    pos: usize = 0,
    name_buf: std.ArrayList(u8) = .empty,

    /// The next member, null at the end; error.Bad for a data error.
    fn next(m: *Members) error{Bad}!?Raw {
        const d = m.data;
        if (m.pos == d.len) return null;
        if (d.len - m.pos < 512) return error.Bad;
        const h = d[m.pos..][0..512];
        for (h) |b| {
            if (b != 0) break;
        } else return null;
        const stored = archive.parseOctal(h[148..156]) orelse return error.Bad;
        var sum: u64 = 256;
        for (h[0..148]) |b| sum += b;
        for (h[156..]) |b| sum += b;
        if (stored != sum) return error.Bad;
        const mode = archive.parseOctal(h[100..108]) orelse return error.Bad;
        const size = archive.parseOctal(h[124..136]) orelse return error.Bad;
        const mtime = archive.parseOctal(h[136..148]) orelse return error.Bad;
        var name = archive.cstr(h[0..100]);
        if (std.mem.eql(u8, h[257..263], "ustar\x00")) {
            const prefix = archive.cstr(h[345..500]);
            if (prefix.len > 0) {
                m.name_buf.clearRetainingCapacity();
                m.name_buf.appendSlice(gpa, prefix) catch diag.oom();
                m.name_buf.append(gpa, '/') catch diag.oom();
                m.name_buf.appendSlice(gpa, name) catch diag.oom();
                name = m.name_buf.items;
            }
        }
        const link = archive.cstr(h[157..257]);
        m.pos += 512;
        const blocks = size / 512 + @intFromBool(size % 512 != 0);
        if (blocks > (d.len - m.pos) / 512) return error.Bad;
        const body = d[m.pos..][0..@intCast(size)];
        m.pos += @intCast(blocks * 512);
        return .{ .name = name, .typ = h[156], .mode = mode, .size = size, .mtime = mtime, .link = link, .body = body };
    }
};

fn kindOf(typ: u8) ?archive.Kind {
    return switch (typ) {
        '0', 0 => .file,
        '5' => .dir,
        '2' => .link,
        else => null,
    };
}

fn readMembers(file: []const u8, dir: ?[]const u8, ops: []const []const u8, extract: bool, verbose: bool) u8 {
    var data: std.ArrayList(u8) = .empty;
    defer data.deinit(gpa);
    stream.readOperand(file, &data) catch |e| {
        diag.fileError(file, e);
        return 2;
    };
    if (!enterDir(dir)) return 2;
    const paths = gpa.alloc([]const u8, ops.len) catch diag.oom();
    defer gpa.free(paths);
    for (ops, paths) |op, *p| p.* = std.mem.trimEnd(u8, op, "/");
    const matched = gpa.alloc(bool, ops.len) catch diag.oom();
    defer gpa.free(matched);
    @memset(matched, false);
    var failed = false;
    var names: std.ArrayList([]const u8) = .empty;
    defer {
        for (names.items) |n| gpa.free(n);
        names.deinit(gpa);
    }
    // Declared after names: directory times are set before the names are freed.
    var x = archive.Extractor{ .make_parents = true };
    defer x.finish();
    var it = Members{ .data = data.items };
    defer it.name_buf.deinit(gpa);
    while (true) {
        const m = (it.next() catch {
            diag.fileMsg(file, "invalid input");
            return 2;
        }) orelse break;
        const kind = kindOf(m.typ) orelse continue;
        if (ops.len > 0) {
            const n = std.mem.trimEnd(u8, m.name, "/");
            var hit = false;
            for (paths, 0..) |p, k| {
                if (std.mem.eql(u8, n, p) or (n.len > p.len and std.mem.startsWith(u8, n, p) and n[p.len] == '/')) {
                    matched[k] = true;
                    hit = true;
                }
            }
            if (!hit) continue;
        }
        if (!extract) {
            if (verbose) {
                const bits: u32 = switch (kind) {
                    .file => linux.S.IFREG,
                    .dir => linux.S.IFDIR,
                    .link => linux.S.IFLNK,
                };
                stream.write(&fsx.modeStringOf(bits | @as(u32, @intCast(m.mode & 0o777))));
                stream.byte(' ');
                stream.writeU64(m.size);
                stream.byte(' ');
                stream.write(m.name);
                if (kind == .link) {
                    stream.write(" -> ");
                    stream.write(m.link);
                }
            } else stream.write(m.name);
            stream.byte('\n');
            continue;
        }
        if (archive.isUnsafeName(m.name)) {
            diag.fileMsg(m.name, "unsafe path");
            failed = true;
            continue;
        }
        // The member name outlives this iteration (directory times are set at the end).
        const name = gpa.dupe(u8, m.name) catch diag.oom();
        names.append(gpa, name) catch diag.oom();
        x.extract(.{ .name = name, .kind = kind, .mode = m.mode, .mtime = @bitCast(m.mtime), .data = m.body, .link = m.link }) catch |e| {
            diag.fileError(name, e);
            failed = true;
            continue;
        };
        if (verbose) rawLine(name);
    }
    for (ops, matched) |p, hit| if (!hit) {
        diag.fileMsg(p, "not found");
        failed = true;
    };
    return if (failed) 2 else 0;
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var c = false;
    var t = false;
    var x = false;
    var verbose = false;
    var file: []const u8 = "-";
    var dir: ?[]const u8 = null;
    while (o.next("ctxvf:C:") catch return 2) |ch| switch (ch) {
        'c' => c = true,
        't' => t = true,
        'x' => x = true,
        'v' => verbose = true,
        'f' => file = o.arg,
        'C' => dir = o.arg,
        else => unreachable,
    };
    const nmodes = @as(u8, @intFromBool(c)) + @intFromBool(t) + @intFromBool(x);
    if (nmodes > 1) return diag.usageMsg("conflicting options");
    if (nmodes == 0) return diag.usageMsg("missing option");
    const ops = o.operands();
    if (c) {
        if (ops.len < 1) return diag.usageMsg("missing operand");
        return create(file, dir, ops, verbose);
    }
    return readMembers(file, dir, ops, x, verbose);
}
