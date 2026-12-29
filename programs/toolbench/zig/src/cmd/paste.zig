//! paste [-s] [-d LIST] [FILE]... (spec/small.md)
const std = @import("std");
const diag = @import("../lib/diag.zig");
const lines = @import("../lib/lines.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

/// Delimiters of LIST (each one byte or empty); null if malformed.
fn parseDelims(s: []const u8) ?[]const []const u8 {
    var out: std.ArrayList([]const u8) = .empty;
    var i: usize = 0;
    while (i < s.len) : (i += 1) {
        if (s[i] != '\\') {
            out.append(diag.gpa, s[i .. i + 1]) catch diag.oom();
            continue;
        }
        i += 1;
        if (i == s.len) return null;
        const d: []const u8 = switch (s[i]) {
            '\\' => "\\",
            'n' => "\n",
            't' => "\t",
            '0' => "",
            else => return null,
        };
        out.append(diag.gpa, d) catch diag.oom();
    }
    return out.items;
}

pub fn main(args: []const []const u8) u8 {
    const gpa = diag.gpa;
    var o = opts.Parser.init(args);
    var serial = false;
    var list: ?[]const u8 = null;
    while (o.next("sd:") catch return 2) |c| switch (c) {
        's' => serial = true,
        'd' => list = o.arg,
        else => unreachable,
    };
    var delims: []const []const u8 = &.{"\t"};
    if (list) |l| {
        if (l.len == 0) return diag.usage("invalid argument: ", "");
        delims = parseDelims(l) orelse return diag.usage("invalid argument: ", l);
    }
    const ops: []const []const u8 = if (o.operands().len > 0) o.operands() else &.{"-"};
    var dashes: usize = 0;
    for (ops) |op| {
        if (std.mem.eql(u8, op, "-")) dashes += 1;
    }
    if (dashes > 1) return diag.usage("invalid argument: ", "-");
    const fds = gpa.alloc(stream.Fd, ops.len) catch diag.oom();
    var failed = false;
    for (ops, fds) |op, *fd| {
        fd.* = stream.openInput(op) catch |e| {
            diag.fileError(op, e);
            failed = true;
            fd.* = -1;
            continue;
        };
    }
    if (failed) return 2;
    const files = gpa.alloc(lines.Splitter, ops.len) catch diag.oom();
    for (ops, fds, files) |op, fd, *f| {
        var data: std.ArrayList(u8) = .empty;
        stream.readAll(fd, &data) catch |e| {
            diag.fileError(op, e);
            return 2;
        };
        stream.closeInput(fd);
        f.* = lines.Splitter.init(data.items);
    }
    if (serial) {
        for (files) |*f| {
            var gap: usize = 0;
            while (f.next()) |l| : (gap += 1) {
                if (gap > 0) stream.write(delims[(gap - 1) % delims.len]);
                stream.write(lines.content(l));
            }
            stream.byte('\n');
        }
        return 0;
    }
    while (true) {
        var more = false;
        for (files) |f| more = more or f.pos < f.data.len;
        if (!more) break;
        for (files, 0..) |*f, j| {
            if (j > 0) stream.write(delims[(j - 1) % delims.len]);
            if (f.next()) |line| stream.write(lines.content(line));
        }
        stream.byte('\n');
    }
    return 0;
}
