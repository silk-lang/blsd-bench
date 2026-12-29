//! Pager: database file, in-memory header and a 4096-frame LRU page cache
//! (spec/format.md sections 7 and 8).
//!
//! Frames are allocated lazily, one 4 KiB buffer each. A hash map from page
//! number to frame index finds cached pages; an index-linked doubly linked
//! list orders frames by recency (head = most recently used), so fetch,
//! allocate and evict are O(1).

const std = @import("std");
const Io = std.Io;
const root = @import("root.zig");
const format = @import("format.zig");
const Page = format.Page;
const Header = format.Header;
const Diag = root.Diag;
const Error = root.Error;

pub const cache_frames = 4096;
const none: u32 = std.math.maxInt(u32);

pub const Stats = struct {
    page_reads: u64 = 0,
    cache_hits: u64 = 0,
    page_writes: u64 = 0,
    page_allocs: u64 = 0,
    leaf_splits: u64 = 0,
    internal_splits: u64 = 0,
    root_splits: u64 = 0,
    rows_visited: u64 = 0,

    pub fn print(s: *const Stats, buf: []u8) []const u8 {
        return std.fmt.bufPrint(buf, "stats page_reads={d} cache_hits={d} page_writes={d} page_allocs={d} " ++
            "leaf_splits={d} internal_splits={d} root_splits={d} rows_visited={d}\n", .{
            s.page_reads,  s.cache_hits,      s.page_writes, s.page_allocs,
            s.leaf_splits, s.internal_splits, s.root_splits, s.rows_visited,
        }) catch unreachable;
    }
};

const Frame = struct {
    page: u64,
    data: *Page,
    dirty: bool,
    prev: u32,
    next: u32,
};

/// A page held in a frame. Valid for the current operation: path pages are
/// never evicted while the operation runs (section 7.5).
pub const Ref = struct {
    frame: u32,
    page: u64,
    data: *Page,
};

pub const Pager = struct {
    gpa: std.mem.Allocator,
    io: Io,
    file: Io.File,
    header: Header,
    stats: Stats = .{},
    frames: std.ArrayList(Frame) = .empty,
    map: std.AutoHashMapUnmanaged(u64, u32) = .empty,
    head: u32 = none,
    tail: u32 = none,
    /// Removals since the map was last rehashed (see takeFrame).
    removals: u32 = 0,

    /// `load`: create or truncate the file; empty in-memory header, no read.
    pub fn create(gpa: std.mem.Allocator, io: Io, path: []const u8, d: *Diag) Error!Pager {
        const f = Io.Dir.cwd().createFile(io, path, .{ .read = true, .truncate = true }) catch
            return d.fail(2, "io: cannot create {s}", .{path});
        return init(gpa, io, f, .{});
    }

    /// Opens an existing database, reading and validating its header.
    pub fn open(gpa: std.mem.Allocator, io: Io, path: []const u8, write: bool, d: *Diag) Error!Pager {
        const f = Io.Dir.cwd().openFile(io, path, .{ .mode = if (write) .read_write else .read_only }) catch
            return d.fail(2, "io: cannot open {s}", .{path});
        errdefer f.close(io);
        var b: Page = undefined;
        const n = f.readPositionalAll(io, &b, 0) catch return d.fail(2, "io: cannot read {s}", .{path});
        if (n != format.page_size) return d.fail(2, "format: truncated header page", .{});
        const size = f.length(io) catch return d.fail(2, "io: cannot stat {s}", .{path});
        const h = try Header.decode(&b, size, d);
        var p = try init(gpa, io, f, h);
        p.stats.page_reads = 1;
        return p;
    }

    fn init(gpa: std.mem.Allocator, io: Io, f: Io.File, h: Header) Error!Pager {
        var p: Pager = .{ .gpa = gpa, .io = io, .file = f, .header = h };
        errdefer p.deinitMemory();
        try p.frames.ensureTotalCapacityPrecise(gpa, cache_frames);
        try p.map.ensureTotalCapacity(gpa, cache_frames);
        return p;
    }

    fn deinitMemory(p: *Pager) void {
        for (p.frames.items) |fr| p.gpa.destroy(fr.data);
        p.frames.deinit(p.gpa);
        p.map.deinit(p.gpa);
    }

    /// Closes the file without writing anything.
    pub fn close(p: *Pager) void {
        p.file.close(p.io);
        p.deinitMemory();
    }

    /// Writes every dirty frame in ascending page order, then the header.
    pub fn flush(p: *Pager, d: *Diag) Error!void {
        var dirty: std.ArrayList(u32) = .empty;
        defer dirty.deinit(p.gpa);
        for (p.frames.items, 0..) |fr, i| {
            if (fr.dirty) try dirty.append(p.gpa, @intCast(i));
        }
        const frames = p.frames.items;
        std.mem.sortUnstable(u32, dirty.items, frames, struct {
            fn lt(fs: []const Frame, a: u32, b: u32) bool {
                return fs[a].page < fs[b].page;
            }
        }.lt);
        for (dirty.items) |i| {
            try p.writePage(frames[i].page, frames[i].data, d);
            frames[i].dirty = false;
        }
        var b: Page = undefined;
        p.header.encode(&b);
        try p.writePage(0, &b, d);
    }

    fn writePage(p: *Pager, page: u64, data: *const Page, d: *Diag) Error!void {
        p.file.writePositionalAll(p.io, data, page * format.page_size) catch
            return d.fail(2, "io: cannot write page {d}", .{page});
        p.stats.page_writes += 1;
    }

    // -------------------------------------------------------- recency list

    fn unlink(p: *Pager, i: u32) void {
        const fs = p.frames.items;
        const fr = &fs[i];
        if (fr.prev != none) fs[fr.prev].next = fr.next else p.head = fr.next;
        if (fr.next != none) fs[fr.next].prev = fr.prev else p.tail = fr.prev;
    }

    fn pushFront(p: *Pager, i: u32) void {
        const fs = p.frames.items;
        fs[i].prev = none;
        fs[i].next = p.head;
        if (p.head != none) fs[p.head].prev = i else p.tail = i;
        p.head = i;
    }

    /// Returns a frame for a new page: a fresh one while fewer than
    /// cache_frames exist, otherwise the least recently used one (written
    /// first if dirty). The frame is unlinked from the list and the map.
    fn takeFrame(p: *Pager, d: *Diag) Error!u32 {
        if (p.frames.items.len < cache_frames) {
            const data = try p.gpa.create(Page);
            p.frames.appendAssumeCapacity(.{ .page = 0, .data = data, .dirty = false, .prev = none, .next = none });
            return @intCast(p.frames.items.len - 1);
        }
        const i = p.tail;
        const fr = &p.frames.items[i];
        if (fr.dirty) {
            try p.writePage(fr.page, fr.data, d);
            fr.dirty = false;
        }
        _ = p.map.remove(fr.page);
        // std.HashMap deletes with tombstones and never reclaims them on its
        // own, so a long eviction sequence would eventually make every miss
        // probe the whole table. Rehashing in place every 1024 removals keeps
        // probe lengths bounded (amortized O(1) per eviction).
        p.removals += 1;
        if (p.removals == 1024) {
            p.map.rehash(std.hash_map.AutoContext(u64){});
            p.removals = 0;
        }
        p.unlink(i);
        return i;
    }

    // -------------------------------------------------------- fetch / allocate

    /// fetch(p) of section 7.2. A page read from the file is validated
    /// (format.validatePage) before it enters the cache.
    pub fn fetch(p: *Pager, page: u64, d: *Diag) Error!Ref {
        if (p.map.get(page)) |i| {
            p.stats.cache_hits += 1;
            if (p.head != i) {
                p.unlink(i);
                p.pushFront(i);
            }
            return .{ .frame = i, .page = page, .data = p.frames.items[i].data };
        }
        const i = try p.takeFrame(d);
        const fr = &p.frames.items[i];
        const n = p.file.readPositionalAll(p.io, fr.data, page * format.page_size) catch
            return p.dropFrame(i, d.fail(2, "io: cannot read page {d}", .{page}));
        if (n != format.page_size) return p.dropFrame(i, d.fail(2, "format: truncated page", .{}));
        p.stats.page_reads += 1;
        format.validatePage(fr.data, p.header.page_count, d) catch |e| return p.dropFrame(i, e);
        fr.page = page;
        fr.dirty = false;
        p.map.putAssumeCapacity(page, i);
        p.pushFront(i);
        return .{ .frame = i, .page = page, .data = fr.data };
    }

    /// Puts a taken frame back as least recently used, holding no page, so
    /// the cache stays consistent after a failed read.
    fn dropFrame(p: *Pager, i: u32, e: Error) Error {
        const fs = p.frames.items;
        fs[i].prev = p.tail;
        fs[i].next = none;
        if (p.tail != none) fs[p.tail].next = i else p.head = i;
        p.tail = i;
        fs[i].page = std.math.maxInt(u64);
        fs[i].dirty = false;
        return e;
    }

    /// allocate() of section 7.3: a zeroed, dirty, most recently used page
    /// numbered `page count`.
    pub fn allocate(p: *Pager, d: *Diag) Error!Ref {
        const i = try p.takeFrame(d);
        const page = p.header.page_count;
        p.header.page_count += 1;
        p.stats.page_allocs += 1;
        const fr = &p.frames.items[i];
        @memset(fr.data, 0);
        fr.page = page;
        fr.dirty = true;
        p.map.putAssumeCapacity(page, i);
        p.pushFront(i);
        return .{ .frame = i, .page = page, .data = fr.data };
    }

    /// Marks a page held in a frame as modified. Recency does not change.
    pub inline fn markDirty(p: *Pager, r: Ref) void {
        p.frames.items[r.frame].dirty = true;
    }
};
