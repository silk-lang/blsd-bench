//! cpio -o|-i|-t [-d] [-v] (spec/full.md section 8): SVR4 newc archives.
const std = @import("std");
const linux = std.os.linux;
const archive = @import("../lib/archive.zig");
const diag = @import("../lib/diag.zig");
const fsx = @import("../lib/fsx.zig");
const lines = @import("../lib/lines.zig");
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

fn pad4(out: *std.ArrayList(u8)) void {
    out.appendNTimes(gpa, 0, (4 - out.items.len % 4) % 4) catch diag.oom();
}

fn entry(out: *std.ArrayList(u8), fields: [11]u64, name: []const u8, body: []const u8) void {
    out.appendSlice(gpa, "070701") catch diag.oom();
    var b: [32]u8 = undefined;
    for (fields) |f| out.appendSlice(gpa, archive.hexUpper(&b, f & 0xffffffff, 8)) catch diag.oom();
    out.appendSlice(gpa, archive.hexUpper(&b, name.len + 1, 8)) catch diag.oom();
    out.appendSlice(gpa, "00000000") catch diag.oom();
    out.appendSlice(gpa, name) catch diag.oom();
    out.append(gpa, 0) catch diag.oom();
    pad4(out);
    out.appendSlice(gpa, body) catch diag.oom();
    pad4(out);
}

fn create(verbose: bool) u8 {
    var list: std.ArrayList(u8) = .empty;
    defer list.deinit(gpa);
    stream.readOperand("-", &list) catch |e| {
        diag.fileError("-", e);
        return 2;
    };
    var out: std.ArrayList(u8) = .empty;
    defer out.deinit(gpa);
    var failed = false;
    var ino: u64 = 0;
    var body: std.ArrayList(u8) = .empty;
    defer body.deinit(gpa);
    var it = lines.Splitter.init(list.items);
    while (it.next()) |raw| {
        const name = lines.content(raw);
        body.clearRetainingCapacity();
        const s = fsx.lstat(name) catch |e| {
            diag.fileError(name, e);
            failed = true;
            continue;
        };
        const r = if (s.isReg()) fsx.readFile(name, &body) else if (s.isLink()) fsx.readLink(name, &body) else {};
        r catch |e| {
            diag.fileError(name, e);
            failed = true;
            continue;
        };
        ino += 1;
        entry(&out, .{ ino, s.mode, 0, 0, if (s.isDir()) 2 else 1, @bitCast(s.mtime), body.items.len, 0, 0, 0, 0 }, name, body.items);
        if (verbose) rawLine(name);
    }
    entry(&out, .{ 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0 }, "TRAILER!!!", "");
    out.appendNTimes(gpa, 0, (512 - out.items.len % 512) % 512) catch diag.oom();
    stream.write(out.items);
    return if (failed) 2 else 0;
}

const Entry = struct { name: []const u8, mode: u64, mtime: u64, body: []const u8 };

fn hexField(h: []const u8) u64 {
    var v: u64 = 0;
    for (h) |c| v = v * 16 + (std.fmt.charToDigit(c, 16) catch unreachable);
    return v;
}

const Entries = struct {
    data: []const u8,
    pos: usize = 0,

    fn next(e: *Entries) error{Bad}!?Entry {
        const d = e.data;
        if (e.pos > d.len or d.len - e.pos < 110) return error.Bad;
        const h = d[e.pos..][0..110];
        if (!std.mem.eql(u8, h[0..6], "070701")) return error.Bad;
        for (h[6..]) |c| if (!std.ascii.isHex(c)) return error.Bad;
        const mode = hexField(h[14..22]);
        const mtime = hexField(h[46..54]);
        const filesize = hexField(h[54..62]);
        const namesize = hexField(h[94..102]);
        if (namesize == 0 or namesize > d.len - e.pos - 110) return error.Bad;
        const ns: usize = @intCast(namesize);
        const name = d[e.pos + 110 ..][0 .. ns - 1];
        e.pos += 110 + ns;
        e.pos += (4 - e.pos % 4) % 4;
        if (std.mem.eql(u8, name, "TRAILER!!!")) return null;
        if (e.pos > d.len or filesize > d.len - e.pos) return error.Bad;
        const body = d[e.pos..][0..@intCast(filesize)];
        e.pos += @intCast(filesize);
        e.pos += (4 - e.pos % 4) % 4;
        return .{ .name = name, .mode = mode, .mtime = mtime, .body = body };
    }
};

fn readArchive(extract: bool, parents: bool, verbose: bool) u8 {
    var data: std.ArrayList(u8) = .empty;
    defer data.deinit(gpa);
    stream.readOperand("-", &data) catch |e| {
        diag.fileError("-", e);
        return 2;
    };
    var x = archive.Extractor{ .make_parents = parents };
    defer x.finish();
    var failed = false;
    var it = Entries{ .data = data.items };
    while (true) {
        const m = (it.next() catch {
            diag.fileMsg("-", "invalid input");
            return 2;
        }) orelse break;
        if (!extract) {
            stream.write(m.name);
            stream.byte('\n');
            if (verbose) rawLine(m.name);
            continue;
        }
        const kind: archive.Kind = switch (@as(u32, @truncate(m.mode)) & linux.S.IFMT) {
            linux.S.IFREG => .file,
            linux.S.IFDIR => .dir,
            linux.S.IFLNK => .link,
            else => continue,
        };
        if (archive.isUnsafeName(m.name)) {
            diag.fileMsg(m.name, "unsafe path");
            failed = true;
            continue;
        }
        x.extract(.{ .name = m.name, .kind = kind, .mode = m.mode, .mtime = @intCast(m.mtime), .data = m.body, .link = m.body }) catch |e| {
            diag.fileError(m.name, e);
            failed = true;
            continue;
        };
        if (verbose) rawLine(m.name);
    }
    return if (failed) 2 else 0;
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var out = false;
    var in = false;
    var list = false;
    var parents = false;
    var verbose = false;
    while (o.next("oitdv") catch return 2) |c| switch (c) {
        'o' => out = true,
        'i' => in = true,
        't' => list = true,
        'd' => parents = true,
        'v' => verbose = true,
        else => unreachable,
    };
    const n = @as(u8, @intFromBool(out)) + @intFromBool(in) + @intFromBool(list);
    if (n > 1) return diag.usageMsg("conflicting options");
    if (n == 0) return diag.usageMsg("missing option");
    const ops = o.operands();
    if (ops.len > 0) return diag.usage("extra operand: ", ops[0]);
    if (out) return create(verbose);
    return readArchive(in, parents, verbose);
}
