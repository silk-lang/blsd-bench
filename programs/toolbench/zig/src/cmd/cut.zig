//! cut -b LIST | -f LIST [-d SEP] [-s] [FILE] (spec/small.md)
const std = @import("std");
const diag = @import("../lib/diag.zig");
const lines = @import("../lib/lines.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

/// 1-based inclusive range; hi is maxInt for an open end.
const Range = struct { lo: u64, hi: u64 };

fn byLo(_: void, a: Range, b: Range) bool {
    return a.lo < b.lo;
}

/// Parses LIST into sorted, disjoint ranges; null if malformed.
fn parseList(s: []const u8) ?[]Range {
    if (s.len == 0) return null;
    var out: std.ArrayList(Range) = .empty;
    var parts = std.mem.splitScalar(u8, s, ',');
    while (parts.next()) |part| {
        var r: Range = undefined;
        if (std.mem.indexOfScalar(u8, part, '-')) |d| {
            const a = part[0..d];
            const b = part[d + 1 ..];
            if (a.len == 0 and b.len == 0) return null;
            r.lo = if (a.len > 0) numconv.parsePositive(a) orelse return null else 1;
            r.hi = if (b.len > 0) numconv.parsePositive(b) orelse return null else std.math.maxInt(u64);
            if (r.lo > r.hi) return null;
        } else {
            r.lo = numconv.parsePositive(part) orelse return null;
            r.hi = r.lo;
        }
        out.append(diag.gpa, r) catch diag.oom();
    }
    std.sort.pdq(Range, out.items, {}, byLo);
    var n: usize = 0;
    for (out.items) |r| {
        if (n > 0 and r.lo <= out.items[n - 1].hi +| 1) {
            out.items[n - 1].hi = @max(out.items[n - 1].hi, r.hi);
        } else {
            out.items[n] = r;
            n += 1;
        }
    }
    return out.items[0..n];
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var bytes_list: ?[]const u8 = null;
    var fields_list: ?[]const u8 = null;
    var sep_arg: ?[]const u8 = null;
    var only_delimited = false;
    while (o.next("sb:f:d:") catch return 2) |c| switch (c) {
        's' => only_delimited = true,
        'b' => bytes_list = o.arg,
        'f' => fields_list = o.arg,
        'd' => sep_arg = o.arg,
        else => unreachable,
    };
    if (bytes_list != null and fields_list != null) return diag.usageMsg("conflicting options");
    const list = bytes_list orelse fields_list orelse return diag.usageMsg("missing option");
    const ranges = parseList(list) orelse return diag.usage("invalid argument: ", list);
    var sep: u8 = '\t';
    if (sep_arg) |a| {
        if (a.len != 1) return diag.usage("invalid argument: ", a);
        sep = a[0];
    }
    const ops = o.operands();
    if (ops.len > 1) return diag.usage("extra operand: ", ops[1]);
    const op = if (ops.len > 0) ops[0] else "-";
    const fd = stream.openInput(op) catch |e| {
        diag.fileError(op, e);
        return 2;
    };
    defer stream.closeInput(fd);
    var r = lines.Reader.init(fd);
    defer r.deinit();
    while (r.next() catch |e| {
        diag.fileError(op, e);
        return 2;
    }) |l| {
        const line = lines.content(l);
        if (bytes_list != null) {
            for (ranges) |rg| {
                if (rg.lo > line.len) break;
                stream.write(line[rg.lo - 1 .. @min(rg.hi, line.len)]);
            }
        } else if (std.mem.indexOfScalar(u8, line, sep) == null) {
            if (only_delimited) continue;
            stream.write(line);
        } else {
            var it = std.mem.splitScalar(u8, line, sep);
            var i: u64 = 0;
            var ri: usize = 0;
            var first = true;
            while (it.next()) |field| {
                i += 1;
                while (ri < ranges.len and ranges[ri].hi < i) ri += 1;
                if (ri == ranges.len) break;
                if (i < ranges[ri].lo) continue;
                if (!first) stream.byte(sep);
                stream.write(field);
                first = false;
            }
        }
        stream.byte('\n');
    }
    return 0;
}
