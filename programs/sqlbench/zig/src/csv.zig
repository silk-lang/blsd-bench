//! CSV loader for both tables (spec/m2.md section 2): rows are checked and
//! inserted one at a time, in file order.

const std = @import("std");
const Io = std.Io;
const root = @import("root.zig");
const format = @import("format.zig");
const btree = @import("btree.zig");
const Pager = @import("pager.zig").Pager;
const Table = format.Table;
const Diag = root.Diag;
const Error = root.Error;

fn header(t: Table) []const u8 {
    return switch (t) {
        .customers => "id,region\n",
        .orders => "id,customer_id,day,amount_cents,status\n",
    };
}

/// Parses `-?[0-9]+` fitting i64 at data[pos..], which must be followed by
/// `end`; advances pos past `end`.
fn parseField(data: []const u8, pos: *usize, end: u8) ?i64 {
    var i = pos.*;
    const neg = i < data.len and data[i] == '-';
    if (neg) i += 1;
    const limit: u64 = if (neg) @as(u64, std.math.maxInt(i64)) + 1 else std.math.maxInt(i64);
    var mag: u64 = 0;
    const start = i;
    while (i < data.len and data[i] >= '0' and data[i] <= '9') : (i += 1) {
        const dig: u64 = data[i] - '0';
        if (mag > (limit - dig) / 10) return null;
        mag = mag * 10 + dig;
    }
    if (i == start or i >= data.len or data[i] != end) return null;
    pos.* = i + 1;
    return if (neg) @bitCast(0 -% mag) else @intCast(mag);
}

/// Reads the CSV at `path` and inserts its rows into table `t`.
pub fn insertCsv(gpa: std.mem.Allocator, io: Io, p: *Pager, t: Table, path: []const u8, d: *Diag) Error!void {
    const data = Io.Dir.cwd().readFileAlloc(io, path, gpa, .unlimited) catch |e| switch (e) {
        error.OutOfMemory => return error.OutOfMemory,
        else => return d.fail(2, "io: cannot read {s}", .{path}),
    };
    defer gpa.free(data);
    const name = t.name();
    const h = header(t);
    if (!std.mem.startsWith(u8, data, h)) return d.fail(2, "csv {s} at line 1: bad header", .{name});
    const ncols = t.cols();
    var pos: usize = h.len;
    var line: u64 = 1;
    var row: format.AnyRow = undefined;
    while (pos < data.len) {
        line += 1;
        for (0..ncols) |c| {
            const end: u8 = if (c == ncols - 1) '\n' else ',';
            row[c] = parseField(data, &pos, end) orelse
                return d.fail(2, "csv {s} at line {d}: bad field", .{ name, line });
        }
        if (row[0] < 1) return d.fail(2, "csv {s} at line {d}: id must be positive", .{ name, line });
        if (t == .orders and try btree.lookup(p, .customers, row[1], d) == null)
            return d.fail(2, "csv {s} at line {d}: unknown customer {d}", .{ name, line, row[1] });
        btree.insert(p, t, row[0..ncols], d) catch |e| switch (e) {
            error.Duplicate => return d.fail(2, "csv {s} at line {d}: duplicate id {d}", .{ name, line, row[0] }),
            else => |e2| return e2,
        };
    }
}
