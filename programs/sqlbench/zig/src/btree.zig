//! B+ tree over the pager (spec/format.md sections 5 and 6): lookup,
//! insertion with the exact split rules, range and full-scan cursors.

const std = @import("std");
const root = @import("root.zig");
const format = @import("format.zig");
const pager_mod = @import("pager.zig");
const Pager = pager_mod.Pager;
const Ref = pager_mod.Ref;
const Page = format.Page;
const Table = format.Table;
const AnyRow = format.AnyRow;
const Diag = root.Diag;
const Error = root.Error;

pub const InsertError = Error || error{Duplicate};

/// Fetches page `page` and checks that it has the expected kind and table.
fn fetchAs(p: *Pager, page: u64, t: Table, kind: u32, d: *Diag) Error!Ref {
    const r = try p.fetch(page, d);
    if (format.kind(r.data) != kind or format.tableId(r.data) != @backingInt(t))
        return d.fail(2, "format: unexpected page kind or table", .{});
    return r;
}

const PathEnt = struct { ref: Ref, idx: usize };

/// Descends from the root to the leaf for `x`, recording internal pages and
/// the child index taken in each. The table must be non-empty.
fn descend(p: *Pager, t: Table, x: i64, path: *[format.max_depth]PathEnt, d: *Diag) Error!Ref {
    const td = p.header.t[@backingInt(t)];
    var page = td.root;
    var level: u32 = 1;
    while (level < td.depth) : (level += 1) {
        const r = try fetchAs(p, page, t, format.kind_internal, d);
        const i = format.upperBound(r.data, x);
        path[level - 1] = .{ .ref = r, .idx = i };
        page = format.childAt(r.data, i);
    }
    return fetchAs(p, page, t, format.kind_leaf, d);
}

/// Primary-key lookup. Does not touch rows_visited.
pub fn lookup(p: *Pager, t: Table, x: i64, d: *Diag) Error!?AnyRow {
    if (p.header.t[@backingInt(t)].root == 0) return null;
    var path: [format.max_depth]PathEnt = undefined;
    const leaf = try descend(p, t, x, &path, d);
    const i = format.lowerBound(leaf.data, t.rowBytes(), x);
    if (i < format.count(leaf.data) and format.leafKey(leaf.data, t.rowBytes(), i) == x)
        return format.leafRow(leaf.data, t, i);
    return null;
}

/// Inserts one row (t.cols() values, id first). Fails with error.Duplicate
/// and leaves the tree unchanged if the id exists.
pub fn insert(p: *Pager, t: Table, row: []const i64, d: *Diag) InsertError!void {
    const td = &p.header.t[@backingInt(t)];
    const rb = t.rowBytes();
    const lc = t.lc();
    const x = row[0];
    if (td.root == 0) {
        const r = try p.allocate(d);
        format.initLeaf(r.data, t);
        format.setCount(r.data, 1);
        format.putRow(r.data[format.body_off..], t, row);
        td.* = .{ .root = r.page, .first = r.page, .depth = 1, .rows = 1 };
        return;
    }
    var path: [format.max_depth]PathEnt = undefined;
    var depth = td.depth - 1;
    const leaf = try descend(p, t, x, &path, d);
    const n = format.count(leaf.data);
    const i = format.lowerBound(leaf.data, rb, x);
    if (i < n and format.leafKey(leaf.data, rb, i) == x) return error.Duplicate;
    p.markDirty(leaf);
    const at = format.body_off + i * rb;
    const end = format.body_off + n * rb;
    if (n < lc) {
        std.mem.copyBackwards(u8, leaf.data[at + rb .. end + rb], leaf.data[at..end]);
        format.putRow(leaf.data[at..], t, row);
        format.setCount(leaf.data, n + 1);
        td.rows += 1;
        return;
    }

    // Leaf split (step 4): the LC + 1 rows in order, left keeps L of them.
    var tmp: [format.page_size]u8 = undefined;
    const body = leaf.data[format.body_off..end];
    const rel = i * rb;
    @memcpy(tmp[0..rel], body[0..rel]);
    format.putRow(tmp[rel..], t, row);
    @memcpy(tmp[rel + rb .. body.len + rb], body[rel..]);
    const total = (lc + 1) * rb;
    const half = (lc + 1) / 2;
    const right = try p.allocate(d);
    format.initLeaf(right.data, t);
    format.setCount(right.data, lc + 1 - half);
    format.setLeafNext(right.data, format.leafNext(leaf.data));
    @memcpy(right.data[format.body_off..][0 .. total - half * rb], tmp[half * rb .. total]);
    @memcpy(leaf.data[format.body_off..][0 .. half * rb], tmp[0 .. half * rb]);
    @memset(leaf.data[format.body_off + half * rb ..], 0);
    format.setCount(leaf.data, half);
    format.setLeafNext(leaf.data, right.page);
    p.stats.leaf_splits += 1;

    var sep = format.leafKey(right.data, rb, 0);
    var child = right.page;
    var left_page = leaf.page;
    while (true) {
        if (depth == 0) {
            // Root split (step 7).
            const r = try p.allocate(d);
            format.initInternal(r.data, t);
            format.setCount(r.data, 1);
            format.putU64(r.data, 32, left_page);
            format.putI64(r.data, 40, sep);
            format.putU64(r.data, 48, child);
            td.root = r.page;
            td.depth += 1;
            p.stats.root_splits += 1;
            break;
        }
        depth -= 1;
        const node = path[depth].ref;
        const ci = path[depth].idx;
        p.markDirty(node);
        const k = format.count(node.data);
        if (k < format.ic) {
            // Step 5: the pair (key ci, child ci + 1) is 16 contiguous bytes.
            const pat = 40 + 16 * ci;
            const pend = 40 + 16 * k;
            std.mem.copyBackwards(u8, node.data[pat + 16 .. pend + 16], node.data[pat..pend]);
            format.putI64(node.data, pat, sep);
            format.putU64(node.data, pat + 8, child);
            format.setCount(node.data, k + 1);
            break;
        }
        // Internal split (step 6).
        var keys: [format.ic + 1]i64 = undefined;
        var children: [format.ic + 2]u64 = undefined;
        children[0] = format.childAt(node.data, 0);
        var j: usize = 0;
        var o: usize = 0;
        while (o < format.ic + 1) : (o += 1) {
            if (o == ci) {
                keys[o] = sep;
                children[o + 1] = child;
            } else {
                keys[o] = format.keyAt(node.data, j);
                children[o + 1] = format.childAt(node.data, j + 1);
                j += 1;
            }
        }
        const m = (format.ic + 1) / 2;
        const r = try p.allocate(d);
        format.initInternal(r.data, t);
        writeInternal(r.data, keys[m + 1 ..], children[m + 1 ..]);
        @memset(node.data[format.body_off..], 0);
        writeInternal(node.data, keys[0..m], children[0 .. m + 1]);
        sep = keys[m];
        child = r.page;
        left_page = node.page;
        p.stats.internal_splits += 1;
    }
    td.rows += 1;
}

/// Overwrites an existing row in place (spec/m3.md 6.4): descend as a
/// lookup, overwrite the row in the leaf, mark the leaf dirty.
pub fn updateInPlace(p: *Pager, t: Table, row: []const i64, d: *Diag) Error!void {
    var path: [format.max_depth]PathEnt = undefined;
    const leaf = try descend(p, t, row[0], &path, d);
    const rb = t.rowBytes();
    const i = format.lowerBound(leaf.data, rb, row[0]);
    if (i >= format.count(leaf.data) or format.leafKey(leaf.data, rb, i) != row[0])
        return d.fail(2, "format: updated key not found", .{});
    format.putRow(leaf.data[format.body_off + i * rb ..], t, row);
    p.markDirty(leaf);
}

fn writeInternal(b: *Page, keys: []const i64, children: []const u64) void {
    format.setCount(b, keys.len);
    format.putU64(b, 32, children[0]);
    for (keys, 0..) |k, i| {
        format.putI64(b, 40 + 16 * i, k);
        format.putU64(b, 48 + 16 * i, children[i + 1]);
    }
}

/// Rows with lo <= id <= hi in ascending order (section 5).
pub const Range = struct {
    p: *Pager,
    t: Table,
    hi: i64,
    leaf: ?*const Page = null,
    pos: usize = 0,
    /// Next-leaf links followed; reaching the page count means a cycle.
    hops: u64 = 0,

    pub fn init(p: *Pager, t: Table, lo: i64, hi: i64, d: *Diag) Error!Range {
        var it: Range = .{ .p = p, .t = t, .hi = hi };
        if (lo > hi or p.header.t[@backingInt(t)].root == 0) return it;
        var path: [format.max_depth]PathEnt = undefined;
        const leaf = try descend(p, t, lo, &path, d);
        it.leaf = leaf.data;
        it.pos = format.lowerBound(leaf.data, t.rowBytes(), lo);
        return it;
    }

    pub fn next(it: *Range, d: *Diag) Error!?AnyRow {
        const leaf = while (it.leaf) |leaf| {
            if (it.pos < format.count(leaf)) break leaf;
            const nx = format.leafNext(leaf);
            if (nx == 0) {
                it.leaf = null;
                return null;
            }
            it.hops += 1;
            if (it.hops >= it.p.header.page_count) return d.fail(2, "format: leaf chain cycle", .{});
            it.leaf = (try fetchAs(it.p, nx, it.t, format.kind_leaf, d)).data;
            it.pos = 0;
        } else return null;
        if (format.leafKey(leaf, it.t.rowBytes(), it.pos) > it.hi) {
            it.leaf = null;
            return null;
        }
        const r = format.leafRow(leaf, it.t, it.pos);
        it.pos += 1;
        it.p.stats.rows_visited += 1;
        return r;
    }
};

/// Full scan of a table's leaf chain with the checks of section 9.
pub const Scan = struct {
    p: *Pager,
    t: Table,
    gpa: std.mem.Allocator,
    seen: std.DynamicBitSetUnmanaged,
    leaf: ?*const Page = null,
    n: usize = 0,
    pos: usize = 0,
    next_page: u64,
    prev: ?i64 = null,
    total: u64 = 0,

    pub fn init(gpa: std.mem.Allocator, p: *Pager, t: Table) Error!Scan {
        return .{
            .p = p,
            .t = t,
            .gpa = gpa,
            .seen = try std.DynamicBitSetUnmanaged.initEmpty(gpa, @intCast(p.header.page_count)),
            .next_page = p.header.t[@backingInt(t)].first,
        };
    }

    pub fn deinit(s: *Scan) void {
        s.seen.deinit(s.gpa);
    }

    pub fn next(s: *Scan, d: *Diag) Error!?AnyRow {
        while (s.pos == s.n) {
            if (s.next_page == 0) {
                if (s.total != s.p.header.t[@backingInt(s.t)].rows)
                    return d.fail(2, "format: row count mismatch", .{});
                return null;
            }
            const pg = s.next_page;
            if (s.seen.isSet(@intCast(pg))) return d.fail(2, "format: leaf chain cycle", .{});
            s.seen.set(@intCast(pg));
            const r = try fetchAs(s.p, pg, s.t, format.kind_leaf, d);
            s.leaf = r.data;
            s.n = format.count(r.data);
            s.pos = 0;
            s.next_page = format.leafNext(r.data);
        }
        const r = format.leafRow(s.leaf.?, s.t, s.pos);
        if (s.prev) |pv| {
            if (r[0] <= pv) return d.fail(2, "format: ids not increasing", .{});
        }
        s.prev = r[0];
        s.pos += 1;
        s.total += 1;
        s.p.stats.rows_visited += 1;
        return r;
    }
};
