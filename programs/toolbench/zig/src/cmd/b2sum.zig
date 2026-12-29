//! b2sum [-c] [FILE]... (spec/full.md section 4): BLAKE2b-512 digests and checks.
const std = @import("std");
const diag = @import("../lib/diag.zig");
const digest = @import("../lib/digest.zig");
const lines = @import("../lib/lines.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

const Hash = digest.Blake2b;
const hexlen = 2 * Hash.digest_len;

var buf: [65536]u8 = undefined;

fn hexOf(op: []const u8, out: *[hexlen]u8) stream.SysError!void {
    const fd = try stream.openInput(op);
    defer stream.closeInput(fd);
    var h = Hash.init();
    while (true) {
        const got = try stream.read(fd, &buf);
        if (got == 0) break;
        h.update(buf[0..got]);
    }
    var d: [Hash.digest_len]u8 = undefined;
    h.final(&d);
    digest.hexLower(out, &d);
}

/// The `\` prefix (when needed) and the name as printed.
fn writeName(name: []const u8) void {
    if (!digest.needsEscape(name)) return stream.write(name);
    var e: std.ArrayList(u8) = .empty;
    defer e.deinit(diag.gpa);
    digest.appendEscaped(diag.gpa, &e, name) catch diag.oom();
    stream.write(e.items);
}

fn prefix(name: []const u8) void {
    if (digest.needsEscape(name)) stream.byte('\\');
}

fn warn(n: usize, one: []const u8, many: []const u8, tail: []const u8) void {
    if (n == 0) return;
    var tmp: [24]u8 = undefined;
    const digits = std.fmt.bufPrint(&tmp, "{d}", .{n}) catch unreachable;
    diag.sayParts(&.{ "WARNING: ", digits, " ", if (n == 1) one else many, tail });
}

fn checkList(op: []const u8) u8 {
    var text: std.ArrayList(u8) = .empty;
    defer text.deinit(diag.gpa);
    stream.readOperand(op, &text) catch |e| {
        diag.fileError(op, e);
        return 2;
    };
    var bad: usize = 0;
    var unread: usize = 0;
    var mismatched: usize = 0;
    var good: usize = 0;
    var scratch: std.ArrayList(u8) = .empty;
    defer scratch.deinit(diag.gpa);
    var it = lines.Splitter.init(text.items);
    while (it.next()) |raw| {
        const line = lines.content(raw);
        const c = (digest.parseCheckLine(diag.gpa, line, hexlen, &scratch) catch diag.oom()) orelse {
            bad += 1;
            continue;
        };
        good += 1;
        var got: [hexlen]u8 = undefined;
        prefix(c.name);
        hexOf(c.name, &got) catch |e| {
            diag.fileError(c.name, e);
            writeName(c.name);
            stream.write(": FAILED open or read\n");
            unread += 1;
            continue;
        };
        writeName(c.name);
        if (std.ascii.eqlIgnoreCase(&got, c.hex)) {
            stream.write(": OK\n");
        } else {
            stream.write(": FAILED\n");
            mismatched += 1;
        }
    }
    if (good == 0) {
        diag.fileMsg(op, "no properly formatted checksum lines found");
        return 1;
    }
    warn(bad, "line is", "lines are", " improperly formatted");
    warn(unread, "listed file", "listed files", " could not be read");
    warn(mismatched, "computed checksum", "computed checksums", " did NOT match");
    return if (unread > 0 or mismatched > 0) 1 else 0;
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var check = false;
    while (o.next("c") catch return 2) |_| check = true;
    const ops: []const []const u8 = if (o.operands().len > 0) o.operands() else &.{"-"};
    var status: u8 = 0;
    for (ops) |op| {
        if (check) {
            status = @max(status, checkList(op));
            continue;
        }
        var hex: [hexlen]u8 = undefined;
        hexOf(op, &hex) catch |e| {
            diag.fileError(op, e);
            status = 2;
            continue;
        };
        prefix(op);
        stream.write(&hex);
        stream.write("  ");
        writeName(op);
        stream.byte('\n');
    }
    return status;
}
