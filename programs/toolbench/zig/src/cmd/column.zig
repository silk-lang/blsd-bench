//! column [-t] [-s SEPS] [-o OSEP] [-c WIDTH] [FILE] (spec/full.md section 7).
const std = @import("std");
const diag = @import("../lib/diag.zig");
const lines = @import("../lib/lines.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var table = false;
    var seps: ?[]const u8 = null;
    var osep: ?[]const u8 = null;
    var width_arg: ?[]const u8 = null;
    while (o.next("ts:o:c:") catch return 2) |c| switch (c) {
        't' => table = true,
        's' => seps = o.arg,
        'o' => osep = o.arg,
        'c' => width_arg = o.arg,
        else => unreachable,
    };
    if (!table and (seps != null or osep != null)) return diag.usageMsg("missing option");
    const width: u64 = if (width_arg) |a| numconv.parsePositive(a) orelse return diag.usage("invalid number: ", a) else 80;
    const sepset = seps orelse " \t";
    if (sepset.len == 0) return diag.usageMsg("invalid argument: ");
    const os = osep orelse "  ";
    const ops = o.operands();
    if (ops.len > 1) return diag.usage("extra operand: ", ops[1]);
    const op = if (ops.len > 0) ops[0] else "-";
    const gpa = diag.gpa;
    var data: std.ArrayList(u8) = .empty;
    defer data.deinit(gpa);
    stream.readOperand(op, &data) catch |e| {
        diag.fileError(op, e);
        return 2;
    };
    var entries: std.ArrayList([]const u8) = .empty;
    defer entries.deinit(gpa);
    var it = lines.Splitter.init(data.items);
    while (it.next()) |raw| {
        const line = lines.content(raw);
        if (line.len > 0) entries.append(gpa, line) catch diag.oom();
    }
    if (table) {
        var rows: std.ArrayList([]const []const u8) = .empty;
        defer rows.deinit(gpa);
        var widths: std.ArrayList(usize) = .empty;
        defer widths.deinit(gpa);
        for (entries.items) |line| {
            var fields: std.ArrayList([]const u8) = .empty;
            var tk = std.mem.tokenizeAny(u8, line, sepset);
            while (tk.next()) |f| fields.append(gpa, f) catch diag.oom();
            if (fields.items.len == 0) continue;
            for (fields.items, 0..) |f, k| {
                if (k >= widths.items.len) widths.append(gpa, 0) catch diag.oom();
                widths.items[k] = @max(widths.items[k], f.len);
            }
            rows.append(gpa, fields.toOwnedSlice(gpa) catch diag.oom()) catch diag.oom();
        }
        for (rows.items) |r| {
            for (r, 0..) |f, k| {
                stream.write(f);
                if (k + 1 < r.len) {
                    stream.spaces(widths.items[k] - f.len);
                    stream.write(os);
                }
            }
            stream.byte('\n');
        }
        return 0;
    }
    const n = entries.items.len;
    if (n == 0) return 0;
    var longest: usize = 0;
    for (entries.items) |e| longest = @max(longest, e.len);
    const w: u64 = (longest + 7) / 8 * 8;
    const cols: usize = @intCast(@max(1, width / w));
    const nrows = (n + cols - 1) / cols;
    for (0..nrows) |r| {
        var c: usize = 0;
        while (c < cols and c * nrows + r < n) : (c += 1) {
            const e = entries.items[c * nrows + r];
            stream.write(e);
            const more = c + 1 < cols and (c + 1) * nrows + r < n;
            if (more) stream.spaces(w - e.len);
        }
        stream.byte('\n');
    }
    return 0;
}
