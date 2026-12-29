//! File format version 2 (spec/format.md): constants, header and page field
//! accessors. Page bytes stay in the cache frames; fields are decoded on
//! access with explicit little-endian helpers.

const std = @import("std");
const root = @import("root.zig");
const Diag = root.Diag;
const Error = root.Error;

pub const page_size = 4096;
pub const version = 2;
pub const magic = "SQLBENCH";
pub const max_depth = 16;

/// Internal node capacity (keys), the same for both tables.
pub const ic = 253;

pub const kind_leaf = 1;
pub const kind_internal = 2;

/// Offset of the first row in a leaf and of child 0 in an internal page.
pub const body_off = 32;

pub const Table = enum(u32) {
    customers = 0,
    orders = 1,

    pub fn cols(t: Table) usize {
        return switch (t) {
            .customers => 2,
            .orders => 5,
        };
    }
    /// Leaf capacity LC.
    pub fn lc(t: Table) usize {
        return switch (t) {
            .customers => 254,
            .orders => 101,
        };
    }
    pub fn rowBytes(t: Table) usize {
        return 8 * t.cols();
    }
    pub fn name(t: Table) []const u8 {
        return @tagName(t);
    }
    pub fn parse(s: []const u8) ?Table {
        if (std.mem.eql(u8, s, "customers")) return .customers;
        if (std.mem.eql(u8, s, "orders")) return .orders;
        return null;
    }
};

pub const tables = [_]Table{ .customers, .orders };

/// The orders row, as the SQL executor sees it (spec/m1.md).
pub const ncols = 5;
pub const col_id = 0;
pub const Row = [ncols]i64;
/// Large enough for a row of either table.
pub const AnyRow = [ncols]i64;

pub const Page = [page_size]u8;

pub inline fn getU32(p: []const u8, off: usize) u32 {
    return std.mem.readInt(u32, p[off..][0..4], .little);
}
pub inline fn getU64(p: []const u8, off: usize) u64 {
    return std.mem.readInt(u64, p[off..][0..8], .little);
}
pub inline fn getI64(p: []const u8, off: usize) i64 {
    return std.mem.readInt(i64, p[off..][0..8], .little);
}
pub inline fn putU32(p: []u8, off: usize, v: u32) void {
    std.mem.writeInt(u32, p[off..][0..4], v, .little);
}
pub inline fn putU64(p: []u8, off: usize, v: u64) void {
    std.mem.writeInt(u64, p[off..][0..8], v, .little);
}
pub inline fn putI64(p: []u8, off: usize, v: i64) void {
    std.mem.writeInt(i64, p[off..][0..8], v, .little);
}

// ------------------------------------------------------------------ pages

pub inline fn kind(p: *const Page) u32 {
    return getU32(p, 0);
}
pub inline fn tableId(p: *const Page) u32 {
    return getU32(p, 4);
}
pub inline fn count(p: *const Page) usize {
    return getU32(p, 8);
}
pub inline fn setCount(p: *Page, n: usize) void {
    putU32(p, 8, @intCast(n));
}

pub inline fn leafNext(p: *const Page) u64 {
    return getU64(p, 16);
}
pub inline fn setLeafNext(p: *Page, v: u64) void {
    putU64(p, 16, v);
}
pub inline fn leafKey(p: *const Page, rb: usize, i: usize) i64 {
    return getI64(p, body_off + i * rb);
}

/// The row layout: the stored slot of column `c` in a row of table `t`.
/// Every row encoder and decoder goes through it.
pub inline fn slot(t: Table, c: usize) usize {
    const orders_layout = [ncols]usize{ 0, 1, 2, 3, 4 };
    return if (t == .orders) orders_layout[c] else c;
}
pub fn leafRow(p: *const Page, t: Table, i: usize) AnyRow {
    var r: AnyRow = @splat(0);
    const off = body_off + i * t.rowBytes();
    for (0..t.cols()) |c| r[c] = getI64(p, off + 8 * slot(t, c));
    return r;
}
/// Encodes one row (t.cols() values) at the start of `dst`.
pub fn putRow(dst: []u8, t: Table, row: []const i64) void {
    for (row, 0..) |v, c| putI64(dst, 8 * slot(t, c), v);
}

pub inline fn childAt(p: *const Page, i: usize) u64 {
    return if (i == 0) getU64(p, body_off) else getU64(p, 48 + 16 * (i - 1));
}
pub inline fn keyAt(p: *const Page, i: usize) i64 {
    return getI64(p, 40 + 16 * i);
}

pub fn initLeaf(p: *Page, t: Table) void {
    putU32(p, 0, kind_leaf);
    putU32(p, 4, @backingInt(t));
}
pub fn initInternal(p: *Page, t: Table) void {
    putU32(p, 0, kind_internal);
    putU32(p, 4, @backingInt(t));
}

/// Number of keys in the internal page that are <= x (upper bound).
pub fn upperBound(p: *const Page, x: i64) usize {
    var lo: usize = 0;
    var hi: usize = count(p);
    while (lo < hi) {
        const mid = (lo + hi) / 2;
        if (keyAt(p, mid) <= x) lo = mid + 1 else hi = mid;
    }
    return lo;
}

/// First row index in the leaf whose id is >= x (lower bound).
pub fn lowerBound(p: *const Page, rb: usize, x: i64) usize {
    var lo: usize = 0;
    var hi: usize = count(p);
    while (lo < hi) {
        const mid = (lo + hi) / 2;
        if (leafKey(p, rb, mid) < x) lo = mid + 1 else hi = mid;
    }
    return lo;
}

/// Validates a page just read from the file (format.md section 9): table id,
/// kind, count range, key order and pointer ranges. The caller checks that
/// kind and table are the expected ones.
pub fn validatePage(p: *const Page, page_count: u64, d: *Diag) Error!void {
    const tid = tableId(p);
    if (tid > 1) return d.fail(2, "format: bad table id", .{});
    const t: Table = @fromBackingInt(@intCast(tid));
    const n = count(p);
    switch (kind(p)) {
        kind_leaf => {
            if (n < 1 or n > t.lc()) return d.fail(2, "format: bad leaf row count", .{});
            if (leafNext(p) >= page_count) return d.fail(2, "format: bad next pointer", .{});
            const rb = t.rowBytes();
            var prev = leafKey(p, rb, 0);
            for (1..n) |i| {
                const k = leafKey(p, rb, i);
                if (k <= prev) return d.fail(2, "format: keys out of order", .{});
                prev = k;
            }
        },
        kind_internal => {
            if (n < 1 or n > ic) return d.fail(2, "format: bad key count", .{});
            for (0..n + 1) |i| {
                const c = childAt(p, i);
                if (c < 1 or c >= page_count) return d.fail(2, "format: bad child pointer", .{});
            }
            var prev = keyAt(p, 0);
            for (1..n) |i| {
                const k = keyAt(p, i);
                if (k <= prev) return d.fail(2, "format: keys out of order", .{});
                prev = k;
            }
        },
        else => return d.fail(2, "format: bad page kind", .{}),
    }
}

// ------------------------------------------------------------------ header

pub const TableDesc = struct {
    root: u64 = 0,
    rows: u64 = 0,
    depth: u32 = 0,
    first: u64 = 0,
};

pub const Header = struct {
    page_count: u64 = 1,
    t: [2]TableDesc = .{ .{}, .{} },

    pub fn encode(h: *const Header, b: *Page) void {
        @memset(b, 0);
        @memcpy(b[0..8], magic);
        putU32(b, 8, version);
        putU32(b, 12, page_size);
        putU64(b, 16, h.page_count);
        putU32(b, 24, 2);
        for (tables) |t| {
            const off = 32 + 32 * @as(usize, @backingInt(t));
            const td = h.t[@backingInt(t)];
            putU64(b, off, td.root);
            putU64(b, off + 8, td.rows);
            putU32(b, off + 16, @intCast(t.cols()));
            putU32(b, off + 20, td.depth);
            putU64(b, off + 24, td.first);
        }
    }

    /// Decodes and validates a header page read from a file of `size` bytes.
    pub fn decode(b: *const Page, size: u64, d: *Diag) Error!Header {
        if (!std.mem.eql(u8, b[0..8], magic)) return d.fail(2, "format: bad magic", .{});
        if (getU32(b, 8) != version) return d.fail(2, "format: unsupported version", .{});
        if (getU32(b, 12) != page_size or getU32(b, 24) != 2)
            return d.fail(2, "format: bad page size or table count", .{});
        const pc = getU64(b, 16);
        if (pc == 0 or pc > size / page_size or size != pc * page_size)
            return d.fail(2, "format: file size does not match page count", .{});
        var h: Header = .{ .page_count = pc };
        for (tables) |t| {
            const off = 32 + 32 * @as(usize, @backingInt(t));
            const td: TableDesc = .{
                .root = getU64(b, off),
                .rows = getU64(b, off + 8),
                .depth = getU32(b, off + 20),
                .first = getU64(b, off + 24),
            };
            if (getU32(b, off + 16) != t.cols()) return d.fail(2, "format: bad column count", .{});
            if (td.root == 0) {
                if (td.rows != 0 or td.depth != 0 or td.first != 0)
                    return d.fail(2, "format: bad empty table descriptor", .{});
            } else if (!(td.root < pc and td.first >= 1 and td.first < pc and td.depth >= 1 and td.depth <= max_depth)) {
                return d.fail(2, "format: bad table descriptor", .{});
            }
            h.t[@backingInt(t)] = td;
        }
        return h;
    }
};
