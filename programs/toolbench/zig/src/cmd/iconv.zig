//! iconv -f FROM -t TO [FILE] (spec/full.md section 5).
const std = @import("std");
const diag = @import("../lib/diag.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

const Enc = enum { utf8, ascii, latin1, utf16le, utf16be, utf32le, utf32be };

const names = [_]struct { []const u8, Enc }{
    .{ "UTF-8", .utf8 },        .{ "UTF8", .utf8 },
    .{ "ASCII", .ascii },       .{ "US-ASCII", .ascii },
    .{ "LATIN1", .latin1 },     .{ "ISO-8859-1", .latin1 },
    .{ "ISO8859-1", .latin1 },  .{ "UTF-16LE", .utf16le },
    .{ "UTF-16BE", .utf16be },  .{ "UTF-32LE", .utf32le },
    .{ "UTF-32BE", .utf32be },
};

fn lookup(name: []const u8) ?Enc {
    for (names) |e| if (std.ascii.eqlIgnoreCase(e[0], name)) return e[1];
    return null;
}

const Cps = std.ArrayList(u21);

fn cont(d: []const u8, i: usize, lo: u8, hi: u8) ?u21 {
    if (i >= d.len or d[i] < lo or d[i] > hi) return null;
    return d[i] & 0x3f;
}

fn decodeUtf8(d: []const u8, out: *Cps) bool {
    var i: usize = 0;
    while (i < d.len) {
        const b = d[i];
        var cp: u21 = undefined;
        var n: usize = undefined;
        switch (b) {
            0x00...0x7f => {
                cp = b;
                n = 1;
            },
            0xc2...0xdf => {
                cp = @as(u21, b & 0x1f) << 6 | (cont(d, i + 1, 0x80, 0xbf) orelse return false);
                n = 2;
            },
            0xe0...0xef => {
                const lo: u8 = if (b == 0xe0) 0xa0 else 0x80;
                const hi: u8 = if (b == 0xed) 0x9f else 0xbf;
                const c1 = cont(d, i + 1, lo, hi) orelse return false;
                const c2 = cont(d, i + 2, 0x80, 0xbf) orelse return false;
                cp = @as(u21, b & 0x0f) << 12 | c1 << 6 | c2;
                n = 3;
            },
            0xf0...0xf4 => {
                const lo: u8 = if (b == 0xf0) 0x90 else 0x80;
                const hi: u8 = if (b == 0xf4) 0x8f else 0xbf;
                const c1 = cont(d, i + 1, lo, hi) orelse return false;
                const c2 = cont(d, i + 2, 0x80, 0xbf) orelse return false;
                const c3 = cont(d, i + 3, 0x80, 0xbf) orelse return false;
                cp = @as(u21, b & 0x07) << 18 | c1 << 12 | c2 << 6 | c3;
                n = 4;
            },
            else => return false,
        }
        out.append(diag.gpa, cp) catch diag.oom();
        i += n;
    }
    return true;
}

fn decode(enc: Enc, d: []const u8, out: *Cps) bool {
    const gpa = diag.gpa;
    switch (enc) {
        .utf8 => return decodeUtf8(d, out),
        .ascii, .latin1 => for (d) |b| {
            if (enc == .ascii and b > 0x7f) return false;
            out.append(gpa, b) catch diag.oom();
        },
        .utf16le, .utf16be => {
            if (d.len % 2 != 0) return false;
            const e: std.builtin.Endian = if (enc == .utf16le) .little else .big;
            var i: usize = 0;
            while (i < d.len) : (i += 2) {
                const u = std.mem.readInt(u16, d[i..][0..2], e);
                if (u >= 0xdc00 and u <= 0xdfff) return false;
                if (u >= 0xd800 and u <= 0xdbff) {
                    if (i + 4 > d.len) return false;
                    const l = std.mem.readInt(u16, d[i + 2 ..][0..2], e);
                    if (l < 0xdc00 or l > 0xdfff) return false;
                    out.append(gpa, 0x10000 + ((@as(u21, u) - 0xd800) << 10 | (l - 0xdc00))) catch diag.oom();
                    i += 2;
                } else out.append(gpa, u) catch diag.oom();
            }
        },
        .utf32le, .utf32be => {
            if (d.len % 4 != 0) return false;
            const e: std.builtin.Endian = if (enc == .utf32le) .little else .big;
            var i: usize = 0;
            while (i < d.len) : (i += 4) {
                const u = std.mem.readInt(u32, d[i..][0..4], e);
                if (u > 0x10ffff or (u >= 0xd800 and u <= 0xdfff)) return false;
                out.append(gpa, @intCast(u)) catch diag.oom();
            }
        },
    }
    return true;
}

fn encode(enc: Enc, cps: []const u21, out: *std.ArrayList(u8)) bool {
    const gpa = diag.gpa;
    for (cps) |cp| {
        switch (enc) {
            .ascii, .latin1 => {
                if (cp > @as(u21, if (enc == .ascii) 0x7f else 0xff)) return false;
                out.append(gpa, @intCast(cp)) catch diag.oom();
            },
            .utf8 => {
                var b: [4]u8 = undefined;
                const n: usize = if (cp < 0x80) 1 else if (cp < 0x800) 2 else if (cp < 0x10000) 3 else 4;
                if (n == 1) b[0] = @intCast(cp) else {
                    const lead = [5]u8{ 0, 0, 0xc0, 0xe0, 0xf0 };
                    var v = cp;
                    var k = n;
                    while (k > 1) : (k -= 1) {
                        b[k - 1] = 0x80 | @as(u8, @intCast(v & 0x3f));
                        v >>= 6;
                    }
                    b[0] = lead[n] | @as(u8, @intCast(v));
                }
                out.appendSlice(gpa, b[0..n]) catch diag.oom();
            },
            .utf16le, .utf16be => {
                const e: std.builtin.Endian = if (enc == .utf16le) .little else .big;
                var b: [2]u8 = undefined;
                if (cp >= 0x10000) {
                    const v = cp - 0x10000;
                    std.mem.writeInt(u16, &b, @intCast(0xd800 + (v >> 10)), e);
                    out.appendSlice(gpa, &b) catch diag.oom();
                    std.mem.writeInt(u16, &b, @intCast(0xdc00 + (v & 0x3ff)), e);
                } else std.mem.writeInt(u16, &b, @intCast(cp), e);
                out.appendSlice(gpa, &b) catch diag.oom();
            },
            .utf32le, .utf32be => {
                var b: [4]u8 = undefined;
                std.mem.writeInt(u32, &b, cp, if (enc == .utf32le) .little else .big);
                out.appendSlice(gpa, &b) catch diag.oom();
            },
        }
    }
    return true;
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var from: ?[]const u8 = null;
    var to: ?[]const u8 = null;
    while (o.next("f:t:") catch return 2) |c| switch (c) {
        'f' => from = o.arg,
        't' => to = o.arg,
        else => unreachable,
    };
    if (from == null or to == null) return diag.usageMsg("missing option");
    const fe = lookup(from.?) orelse return diag.usage("invalid argument: ", from.?);
    const te = lookup(to.?) orelse return diag.usage("invalid argument: ", to.?);
    const ops = o.operands();
    if (ops.len > 1) return diag.usage("extra operand: ", ops[1]);
    const op = if (ops.len > 0) ops[0] else "-";
    var data: std.ArrayList(u8) = .empty;
    defer data.deinit(diag.gpa);
    stream.readOperand(op, &data) catch |e| {
        diag.fileError(op, e);
        return 2;
    };
    var cps: Cps = .empty;
    defer cps.deinit(diag.gpa);
    if (!decode(fe, data.items, &cps)) {
        diag.fileMsg(op, "invalid input");
        return 2;
    }
    var out: std.ArrayList(u8) = .empty;
    defer out.deinit(diag.gpa);
    if (!encode(te, cps.items, &out)) {
        diag.fileMsg(op, "cannot convert");
        return 2;
    }
    stream.write(out.items);
    return 0;
}
