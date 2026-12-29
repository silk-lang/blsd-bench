//! The incremental build cache (spec/m3.md section 2): one binary file
//! `CACHE/siteb-zig.cache`, written to `siteb-zig.cache.tmp` and renamed.
//!
//! Layout (integers little-endian; `str` = u32 length + bytes):
//!
//!     magic     16 bytes  "siteb-zig-m3v1\n\x00" (the schema id)
//!     length    u64       payload length
//!     checksum  u64       FNV-1a 64 over magic, length and payload
//!     payload:
//!       str OUT argument
//!       u64 site.conf hash
//!       u32 n, n x (str template name, u64 hash)
//!       u32 n, n x page record (path order)
//!       u32 n, n x (str output path, u64 hash)   managed outputs
//!
//! Page record: str path, u64 source hash, u8 draft, str title, i32
//! weight, u32 n + n x str tags, str template, i64 template line offset
//! (-1: none), u32 n + n x str anchors, str rendered toc, u32 n + n x
//! (u64 offset, u8 is-xref, str destination) links, u32 n + n x (str
//! term, u32 count) terms, u8 has-body [str body html, u32 n + n x (u32
//! position, str target path) slots], u8 has-output [u64 output hash].
//!
//! Loading verifies magic, length (file size must match exactly) and
//! checksum, then bounds-checks every read; any failure means no cache.

const std = @import("std");
const Io = std.Io;
const text = @import("text.zig");
const facts_mod = @import("facts.zig");
const page_mod = @import("page.zig");
const template = @import("template.zig");
const diag = @import("diag.zig");
const Facts = facts_mod.Facts;
const Diag = diag.Diag;
const Error = diag.Error;

pub const file_name = "siteb-zig.cache";
const tmp_name = "siteb-zig.cache.tmp";
const magic = "siteb-zig-m3v1\n\x00";
const header_len = magic.len + 16;

pub const Output = struct {
    path: []const u8,
    hash: u64,
};

/// A loaded cache. Strings point into the file contents.
pub const Cache = struct {
    conf_hash: u64,
    templates: std.StringHashMapUnmanaged(u64),
    pages: []Facts,
    by_path: std.StringHashMapUnmanaged(u32),
    outputs: []Output,
    output_map: std.StringHashMapUnmanaged(u64),

    pub fn page(c: *const Cache, path: []const u8) ?*Facts {
        const i = c.by_path.get(path) orelse return null;
        return &c.pages[i];
    }
};

// ---------------------------------------------------------------- save

const Enc = struct {
    gpa: std.mem.Allocator,
    buf: std.ArrayList(u8) = .empty,

    fn int(e: *Enc, comptime T: type, v: T) error{OutOfMemory}!void {
        var b: [@sizeOf(T)]u8 = undefined;
        std.mem.writeInt(T, &b, v, .little);
        try e.buf.appendSlice(e.gpa, &b);
    }

    fn str(e: *Enc, s: []const u8) error{OutOfMemory}!void {
        try e.int(u32, @intCast(s.len));
        try e.buf.appendSlice(e.gpa, s);
    }

    fn count(e: *Enc, n: usize) error{OutOfMemory}!void {
        try e.int(u32, @intCast(n));
    }
};

fn encodePage(e: *Enc, f: *const Facts) error{OutOfMemory}!void {
    try e.str(f.path);
    try e.int(u64, f.hash);
    try e.int(u8, @intFromBool(f.draft));
    try e.str(f.title);
    try e.int(i32, f.weight);
    try e.count(f.tags.len);
    for (f.tags) |t| try e.str(t);
    try e.str(f.template);
    try e.int(i64, f.template_off);
    try e.count(f.anchors.count());
    var it = f.anchors.keyIterator();
    while (it.next()) |a| try e.str(a.*);
    try e.str(f.toc);
    try e.count(f.links.len);
    for (f.links) |l| {
        try e.int(u64, l.offset);
        try e.int(u8, @intFromBool(l.xref));
        try e.str(l.dest);
    }
    try e.count(f.terms.len);
    for (f.terms) |t| {
        try e.str(t.word);
        try e.int(u32, t.count);
    }
    if (f.body) |b| {
        try e.int(u8, 1);
        try e.str(b.html);
        try e.count(b.slots.len);
        for (b.slots) |s| {
            try e.int(u32, s.pos);
            try e.str(s.target);
        }
    } else try e.int(u8, 0);
    if (f.out_hash) |h| {
        try e.int(u8, 1);
        try e.int(u64, h);
    } else try e.int(u8, 0);
}

pub const SaveInput = struct {
    out: []const u8,
    conf_hash: u64,
    tpls: template.Set,
    tpl_hashes: []const u64,
    facts: []const Facts,
    outputs: []const Output,
};

/// Writes the cache atomically into directory `dir` (which exists).
/// Returns the cache file size.
pub fn save(io: Io, dir: []const u8, in: SaveInput, d: *Diag) Error!u64 {
    // The (large) buffer lives outside the build arena and is freed here.
    var e: Enc = .{ .gpa = std.heap.page_allocator };
    defer e.buf.deinit(e.gpa);
    try e.buf.appendSlice(e.gpa, magic);
    try e.buf.appendNTimes(e.gpa, 0, 16);
    try e.str(in.out);
    try e.int(u64, in.conf_hash);
    try e.count(in.tpls.templates.len);
    for (in.tpls.templates, in.tpl_hashes) |t, h| {
        try e.str(t.name);
        try e.int(u64, h);
    }
    try e.count(in.facts.len);
    for (in.facts) |*f| try encodePage(&e, f);
    try e.count(in.outputs.len);
    for (in.outputs) |o| {
        try e.str(o.path);
        try e.int(u64, o.hash);
    }
    const data = e.buf.items;
    std.mem.writeInt(u64, data[magic.len..][0..8], data.len - header_len, .little);
    var h = text.fnv1a64(data[0 .. magic.len + 8]);
    for (data[header_len..]) |c| h = (h ^ c) *% 0x100000001b3;
    std.mem.writeInt(u64, data[magic.len + 8 ..][0..8], h, .little);

    var cdir = Io.Dir.cwd().openDir(io, dir, .{}) catch return d.fail(.io, dir, 0);
    defer cdir.close(io);
    cdir.writeFile(io, .{ .sub_path = tmp_name, .data = data }) catch return d.fail(.io, dir, 0);
    Io.Dir.rename(cdir, tmp_name, cdir, file_name, io) catch return d.fail(.io, dir, 0);
    return data.len;
}

// ---------------------------------------------------------------- load

const Bad = error{ Bad, OutOfMemory };

const Dec = struct {
    data: []const u8,
    pos: usize = 0,

    fn bytes(r: *Dec, n: usize) Bad![]const u8 {
        if (n > r.data.len - r.pos) return error.Bad;
        defer r.pos += n;
        return r.data[r.pos..][0..n];
    }

    fn int(r: *Dec, comptime T: type) Bad!T {
        const b = try r.bytes(@sizeOf(T));
        return std.mem.readInt(T, b[0..@sizeOf(T)], .little);
    }

    fn str(r: *Dec) Bad![]const u8 {
        return r.bytes(try r.int(u32));
    }

    fn flag(r: *Dec) Bad!bool {
        return switch (try r.int(u8)) {
            0 => false,
            1 => true,
            else => error.Bad,
        };
    }

    /// An item count; each item takes at least `min` bytes, so a damaged
    /// count cannot ask for a huge allocation.
    fn count(r: *Dec, min: usize) Bad!usize {
        const n: usize = try r.int(u32);
        if (n * min > r.data.len - r.pos) return error.Bad;
        return n;
    }
};

fn decodePage(gpa: std.mem.Allocator, r: *Dec) Bad!Facts {
    const path = try r.str();
    if (path.len < "content/".len + ".md".len or !std.mem.startsWith(u8, path, "content/") or
        !std.mem.endsWith(u8, path, ".md")) return error.Bad;
    const u = try facts_mod.urlOf(gpa, path);
    const hash = try r.int(u64);
    const draft = try r.flag();
    const title = try r.str();
    const weight = try r.int(i32);
    const tags = try gpa.alloc([]const u8, try r.count(4));
    for (tags) |*t| t.* = try r.str();
    const tpl_name = try r.str();
    const tpl_off = try r.int(i64);
    var anchors: std.StringHashMapUnmanaged(void) = .empty;
    const na = try r.count(4);
    try anchors.ensureTotalCapacity(gpa, @intCast(na));
    for (0..na) |_| anchors.putAssumeCapacity(try r.str(), {});
    const toc = try r.str();
    const ls = try gpa.alloc(page_mod.Link, try r.count(13));
    for (ls) |*l| {
        const off = try r.int(u64);
        const xref = try r.flag();
        l.* = .{ .offset = @intCast(off), .xref = xref, .dest = try r.str() };
    }
    const terms = try gpa.alloc(page_mod.Term, try r.count(8));
    for (terms) |*t| {
        const w = try r.str();
        t.* = .{ .word = w, .count = try r.int(u32) };
    }
    var body: ?facts_mod.Body = null;
    if (try r.flag()) {
        const html = try r.str();
        const slots = try gpa.alloc(facts_mod.Slot, try r.count(8));
        var prev: u32 = 0;
        for (slots) |*s| {
            const pos = try r.int(u32);
            if (pos < prev or pos > html.len) return error.Bad;
            prev = pos;
            s.* = .{ .pos = pos, .target = try r.str() };
        }
        body = .{ .html = html, .slots = slots };
    }
    const out_hash: ?u64 = if (try r.flag()) try r.int(u64) else null;
    return .{
        .path = path,
        .hash = hash,
        .url = u.url,
        .depth = u.depth,
        .draft = draft,
        .title = title,
        .weight = weight,
        .tags = tags,
        .template = tpl_name,
        .template_off = tpl_off,
        .anchors = anchors,
        .toc = toc,
        .links = ls,
        .terms = terms,
        .body = body,
        .out_hash = out_hash,
    };
}

fn decode(gpa: std.mem.Allocator, data: []const u8, out: []const u8) Bad!Cache {
    if (data.len < header_len or !std.mem.eql(u8, data[0..magic.len], magic)) return error.Bad;
    const len = std.mem.readInt(u64, data[magic.len..][0..8], .little);
    if (len != data.len - header_len) return error.Bad;
    var h = text.fnv1a64(data[0 .. magic.len + 8]);
    for (data[header_len..]) |c| h = (h ^ c) *% 0x100000001b3;
    if (h != std.mem.readInt(u64, data[magic.len + 8 ..][0..8], .little)) return error.Bad;

    var r: Dec = .{ .data = data, .pos = header_len };
    if (!std.mem.eql(u8, try r.str(), out)) return error.Bad;
    var c: Cache = .{
        .conf_hash = try r.int(u64),
        .templates = .empty,
        .pages = &.{},
        .by_path = .empty,
        .outputs = &.{},
        .output_map = .empty,
    };
    const nt = try r.count(12);
    try c.templates.ensureTotalCapacity(gpa, @intCast(nt));
    for (0..nt) |_| {
        const name = try r.str();
        c.templates.putAssumeCapacity(name, try r.int(u64));
    }
    c.pages = try gpa.alloc(Facts, try r.count(16));
    try c.by_path.ensureTotalCapacity(gpa, @intCast(c.pages.len));
    for (c.pages, 0..) |*f, i| {
        f.* = try decodePage(gpa, &r);
        c.by_path.putAssumeCapacity(f.path, @intCast(i));
    }
    c.outputs = try gpa.alloc(Output, try r.count(12));
    try c.output_map.ensureTotalCapacity(gpa, @intCast(c.outputs.len));
    for (c.outputs) |*o| {
        const p = try r.str();
        o.* = .{ .path = p, .hash = try r.int(u64) };
        c.output_map.putAssumeCapacity(p, o.hash);
    }
    if (r.pos != data.len) return error.Bad;
    return c;
}

/// Loads the cache in directory `dir` written for `out`; null when it is
/// missing, damaged, of another schema or for another OUT.
pub fn load(gpa: std.mem.Allocator, io: Io, dir: []const u8, out: []const u8) error{OutOfMemory}!?Cache {
    var cdir = Io.Dir.cwd().openDir(io, dir, .{}) catch return null;
    defer cdir.close(io);
    const data = cdir.readFileAlloc(io, file_name, gpa, .unlimited) catch |e| switch (e) {
        error.OutOfMemory => return error.OutOfMemory,
        else => return null,
    };
    return decode(gpa, data, out) catch |e| switch (e) {
        error.OutOfMemory => error.OutOfMemory,
        error.Bad => null,
    };
}

/// Total size of the regular files under `dir` (recursively).
pub fn dirSize(io: Io, dir: []const u8) u64 {
    var cdir = Io.Dir.cwd().openDir(io, dir, .{ .iterate = true }) catch return 0;
    defer cdir.close(io);
    return sizeOf(io, cdir);
}

fn sizeOf(io: Io, dir: Io.Dir) u64 {
    var total: u64 = 0;
    var it = dir.iterate();
    while (it.next(io) catch return total) |e| {
        const st = dir.statFile(io, e.name, .{ .follow_symlinks = false }) catch continue;
        switch (st.kind) {
            .file => total += st.size,
            .directory => {
                var sub = dir.openDir(io, e.name, .{ .iterate = true, .follow_symlinks = false }) catch continue;
                defer sub.close(io);
                total += sizeOf(io, sub);
            },
            else => {},
        }
    }
    return total;
}

test "round trip and damage" {
    var arena = std.heap.ArenaAllocator.init(std.testing.allocator);
    defer arena.deinit();
    const a = arena.allocator();
    var e: Enc = .{ .gpa = a };
    try e.buf.appendSlice(a, magic);
    try e.buf.appendNTimes(a, 0, 16);
    try e.str("out");
    try e.int(u64, 7);
    try e.count(0);
    try e.count(0);
    try e.count(1);
    try e.str("nav.html");
    try e.int(u64, 9);
    const data = e.buf.items;
    std.mem.writeInt(u64, data[magic.len..][0..8], data.len - header_len, .little);
    var h = text.fnv1a64(data[0 .. magic.len + 8]);
    for (data[header_len..]) |c| h = (h ^ c) *% 0x100000001b3;
    std.mem.writeInt(u64, data[magic.len + 8 ..][0..8], h, .little);
    const c = try decode(a, data, "out");
    try std.testing.expectEqual(@as(u64, 7), c.conf_hash);
    try std.testing.expectEqual(@as(?u64, 9), c.output_map.get("nav.html"));
    try std.testing.expectError(error.Bad, decode(a, data, "other"));
    try std.testing.expectError(error.Bad, decode(a, data[0 .. data.len - 1], "out"));
    data[data.len - 1] ^= 1;
    try std.testing.expectError(error.Bad, decode(a, data, "out"));
}
