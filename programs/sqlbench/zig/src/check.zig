//! `check`: validates the whole file (spec/format.md section 9). Reads pages
//! directly with one positional read each, outside the page cache.

const std = @import("std");
const Io = std.Io;
const root = @import("root.zig");
const format = @import("format.zig");
const Page = format.Page;
const Table = format.Table;
const Header = format.Header;
const Diag = root.Diag;
const Error = root.Error;

const Leaf = struct { page: u64, next: u64 };

pub const Result = struct { customers: u64, orders: u64, pages: u64 };

const Checker = struct {
    gpa: std.mem.Allocator,
    io: Io,
    file: Io.File,
    header: Header,
    /// 0 = unclaimed, otherwise 1 + table id of the tree the page belongs to.
    owner: []u8,
    /// The tree's leaves in key order, with their next-leaf pointers.
    leaves: std.ArrayList(Leaf) = .empty,
    rows: u64 = 0,
    d: *Diag,

    fn read(c: *Checker, page: u64, buf: *Page) Error!void {
        const n = c.file.readPositionalAll(c.io, buf, page * format.page_size) catch
            return c.d.fail(2, "io: cannot read page {d}", .{page});
        if (n != format.page_size) return c.d.fail(2, "format: truncated page", .{});
    }

    /// Checks the subtree at `page`, `level` levels below the root (root = 1),
    /// whose keys must lie in [lo, hi) (null = unbounded).
    fn walk(c: *Checker, t: Table, page: u64, level: u32, lo: ?i64, hi: ?i64) Error!void {
        const d = c.d;
        if (page < 1 or page >= c.header.page_count) return d.fail(2, "format: bad child pointer", .{});
        if (c.owner[@intCast(page)] != 0) return d.fail(2, "format: page {d} belongs to more than one tree position", .{page});
        c.owner[@intCast(page)] = @intCast(1 + @backingInt(t));
        var buf: Page = undefined;
        try c.read(page, &buf);
        try format.validatePage(&buf, c.header.page_count, d);
        const depth = c.header.t[@backingInt(t)].depth;
        const want: u32 = if (level == depth) format.kind_leaf else format.kind_internal;
        if (format.kind(&buf) != want or format.tableId(&buf) != @backingInt(t))
            return d.fail(2, "format: unexpected page kind or table at page {d}", .{page});
        const n = format.count(&buf);
        const first: i64, const last: i64 = if (want == format.kind_leaf)
            .{ format.leafKey(&buf, t.rowBytes(), 0), format.leafKey(&buf, t.rowBytes(), n - 1) }
        else
            .{ format.keyAt(&buf, 0), format.keyAt(&buf, n - 1) };
        if (lo) |l| if (first < l) return d.fail(2, "format: key below parent bound at page {d}", .{page});
        if (hi) |h| if (last >= h) return d.fail(2, "format: key above parent bound at page {d}", .{page});
        if (want == format.kind_leaf) {
            try c.leaves.append(c.gpa, .{ .page = page, .next = format.leafNext(&buf) });
            c.rows += n;
            return;
        }
        for (0..n + 1) |i| {
            const clo = if (i == 0) lo else format.keyAt(&buf, i - 1);
            const chi = if (i == n) hi else format.keyAt(&buf, i);
            try c.walk(t, format.childAt(&buf, i), level + 1, clo, chi);
        }
    }

    fn table(c: *Checker, t: Table) Error!void {
        const d = c.d;
        const td = c.header.t[@backingInt(t)];
        if (td.root == 0) return;
        c.leaves.clearRetainingCapacity();
        c.rows = 0;
        try c.walk(t, td.root, 1, null, null);
        if (c.rows != td.rows) return d.fail(2, "format: {s} row count mismatch", .{t.name()});
        // The leaf chain from the first leaf visits exactly the tree's
        // leaves, left to right.
        var page = td.first;
        for (c.leaves.items) |leaf| {
            if (page != leaf.page) return d.fail(2, "format: {s} leaf chain does not match the tree", .{t.name()});
            page = leaf.next;
        }
        if (page != 0) return d.fail(2, "format: {s} leaf chain does not end at the last leaf", .{t.name()});
    }
};

pub fn check(gpa: std.mem.Allocator, io: Io, path: []const u8, d: *Diag) Error!Result {
    const f = Io.Dir.cwd().openFile(io, path, .{}) catch return d.fail(2, "io: cannot open {s}", .{path});
    defer f.close(io);
    var b: Page = undefined;
    const n = f.readPositionalAll(io, &b, 0) catch return d.fail(2, "io: cannot read {s}", .{path});
    if (n != format.page_size) return d.fail(2, "format: truncated header page", .{});
    const size = f.length(io) catch return d.fail(2, "io: cannot stat {s}", .{path});
    const h = try Header.decode(&b, size, d);
    const owner = try gpa.alloc(u8, @intCast(h.page_count));
    defer gpa.free(owner);
    @memset(owner, 0);
    var c: Checker = .{ .gpa = gpa, .io = io, .file = f, .header = h, .owner = owner, .d = d };
    defer c.leaves.deinit(gpa);
    for (format.tables) |t| try c.table(t);
    for (owner[1..], 1..) |o, p| {
        if (o == 0) return d.fail(2, "format: page {d} belongs to no tree", .{p});
    }
    return .{ .customers = h.t[0].rows, .orders = h.t[1].rows, .pages = h.page_count };
}
