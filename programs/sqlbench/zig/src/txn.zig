//! Per-transaction write buffers (spec/m3.md section 6.1).

const std = @import("std");
const format = @import("format.zig");
const AnyRow = format.AnyRow;

pub const Entry = struct {
    row: AnyRow,
    /// The key is not in the tree: commit inserts it.
    new: bool,
};

/// One table's buffer: key -> new full row, plus the sorted list of new keys.
pub const Buffer = struct {
    rows: std.AutoHashMapUnmanaged(i64, Entry) = .empty,
    new_keys: std.ArrayList(i64) = .empty,
    /// new_keys is sorted; cleared whenever a key is appended.
    sorted: bool = true,

    pub fn deinit(b: *Buffer, gpa: std.mem.Allocator) void {
        b.rows.deinit(gpa);
        b.new_keys.deinit(gpa);
    }

    pub fn get(b: *const Buffer, k: i64) ?*const AnyRow {
        const e = b.rows.getPtr(k) orelse return null;
        return &e.row;
    }

    /// Buffers a row. `new` applies only to a key not buffered yet; an
    /// existing entry keeps its flag.
    pub fn put(b: *Buffer, gpa: std.mem.Allocator, row: AnyRow, new: bool) error{OutOfMemory}!void {
        const gop = try b.rows.getOrPut(gpa, row[0]);
        if (gop.found_existing) {
            gop.value_ptr.row = row;
            return;
        }
        gop.value_ptr.* = .{ .row = row, .new = new };
        if (new) {
            try b.new_keys.append(gpa, row[0]);
            b.sorted = false;
        }
    }

    /// The new keys in [lo, hi], ascending. Re-sorts only after a change.
    pub fn newKeysIn(b: *Buffer, lo: i64, hi: i64) []const i64 {
        if (!b.sorted) {
            std.mem.sortUnstable(i64, b.new_keys.items, {}, std.sort.asc(i64));
            b.sorted = true;
        }
        if (lo > hi) return &.{};
        const keys = b.new_keys.items;
        const order = struct {
            fn f(x: i64, k: i64) std.math.Order {
                return std.math.order(x, k);
            }
        }.f;
        const start = std.sort.lowerBound(i64, keys, lo, order);
        const end = std.sort.upperBound(i64, keys, hi, order);
        return keys[start..@max(start, end)];
    }
};

pub const Txn = struct {
    bufs: [2]Buffer = .{ .{}, .{} },

    pub fn deinit(t: *Txn, gpa: std.mem.Allocator) void {
        for (&t.bufs) |*b| b.deinit(gpa);
    }

    pub fn empty(t: *const Txn) bool {
        return t.bufs[0].rows.count() == 0 and t.bufs[1].rows.count() == 0;
    }

    pub fn buf(t: *Txn, table: format.Table) *Buffer {
        return &t.bufs[@backingInt(table)];
    }
};
