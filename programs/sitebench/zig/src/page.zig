//! One page: read, validate, parse, and derive its facts (spec/m2.md
//! sections 3-6, 9): title, weight, tags, draft, template, anchors, table
//! of contents, outbound links with offsets and term counts. Everything
//! global (link resolution, navigation, sitemap, search) is computed from
//! these facts without reparsing.

const std = @import("std");
const text = @import("text.zig");
const frontmatter = @import("frontmatter.zig");
const blocks = @import("blocks.zig");
const inl = @import("inline.zig");
const slug = @import("slug.zig");
const template = @import("template.zig");
const diag = @import("diag.zig");
const Diag = diag.Diag;
const Error = diag.Error;
const Block = blocks.Block;

pub const TocEntry = struct {
    level: u8,
    slug: []const u8,
    /// Plain text (unescaped).
    plain: []const u8,
};

/// A link or cross-reference in document order; inline nodes refer to it
/// by index.
pub const Link = struct {
    xref: bool,
    dest: []const u8,
    /// File offset of the `[` (or `[[`).
    offset: usize,
};

pub const Term = struct {
    word: []const u8,
    count: u32,
};

pub const Page = struct {
    /// Relative to SRC, e.g. `content/guide/intro.md`.
    path: []const u8,
    /// `guide/intro.html`.
    url: []const u8,
    /// Number of directories in `url`.
    depth: usize,
    meta: frontmatter.Meta,
    blocks: []Block,
    anchors: std.StringHashMapUnmanaged(void),
    toc: []const TocEntry,
    links: []const Link,
    /// Distinct terms with their counts (empty for drafts, which are never
    /// indexed).
    terms: []const Term,
};

/// Every directory name and the file name without `.md` match
/// `[a-z0-9_-]+` (section 2). `path` starts with `content/`, ends in `.md`.
pub fn validPath(path: []const u8) bool {
    const stem = path["content/".len .. path.len - ".md".len];
    var it = std.mem.splitScalar(u8, stem, '/');
    while (it.next()) |seg| if (!text.isName(seg)) return false;
    return true;
}

/// Validates and parses one page and derives its facts. The page path is
/// already known to be valid. The page lives in `gpa` (an arena) and
/// points into `source`; `tmp` is a per-page arena for data needed only
/// while parsing (the caller may reset it once this returns).
pub fn parse(gpa: std.mem.Allocator, tmp: std.mem.Allocator, path: []const u8, source: []const u8, tpls: template.Set, d: *Diag) Error!Page {
    if (text.firstInvalidUtf8(source)) |off| return d.fail(.bad_utf8, path, off);
    const lines = try text.splitLines(tmp, source);
    const meta = try frontmatter.parse(gpa, lines, path, source.len, tpls, d);
    const bs = try blocks.parse(.{ .gpa = gpa, .tmp = tmp }, lines[meta.body_line..], 0, path, d);
    const stem = path["content/".len .. path.len - ".md".len];
    var p: Page = .{
        .path = path,
        .url = try std.mem.concat(gpa, u8, &.{ stem, ".html" }),
        .depth = std.mem.count(u8, stem, "/"),
        .meta = meta,
        .blocks = bs,
        .anchors = .empty,
        .toc = &.{},
        .links = &.{},
        .terms = &.{},
    };
    var f: Facts = .{ .gpa = gpa, .tmp = tmp, .index = !meta.draft };
    try f.walk(bs);
    p.anchors = try f.anchors.clone(gpa);
    p.toc = try gpa.dupe(TocEntry, f.toc.items);
    p.links = try gpa.dupe(Link, f.links.items);
    if (f.index) {
        const terms = try gpa.alloc(Term, f.terms.count());
        var it = f.terms.iterator();
        var k: usize = 0;
        while (it.next()) |e| : (k += 1) terms[k] = .{ .word = try gpa.dupe(u8, e.key_ptr.*), .count = e.value_ptr.* };
        p.terms = terms;
    }
    return p;
}

const Facts = struct {
    /// Kept data: slugs, toc text. Everything else here uses `tmp`.
    gpa: std.mem.Allocator,
    tmp: std.mem.Allocator,
    buf: std.ArrayList(u8) = .empty,
    word: std.ArrayList(u8) = .empty,
    /// Whether to count terms (published pages only).
    index: bool,
    found: std.ArrayList(inl.Found) = .empty,
    links: std.ArrayList(Link) = .empty,
    anchors: std.StringHashMapUnmanaged(void) = .empty,
    /// Next suffix to try per base slug, so repeated slugs stay linear.
    next_suffix: std.StringHashMapUnmanaged(u32) = .empty,
    toc: std.ArrayList(TocEntry) = .empty,
    terms: std.StringHashMapUnmanaged(u32) = .empty,

    /// Visits blocks in document order (containers before their children).
    fn walk(f: *Facts, bs: []Block) Error!void {
        for (bs) |*b| switch (b.*) {
            .heading => |*h| {
                try f.parseInline(&h.inl);
                const buf = &f.buf;
                buf.clearRetainingCapacity();
                try inl.plainText(f.tmp, buf, h.inl.nodes, f.found.items);
                const plain = try f.gpa.dupe(u8, buf.items);
                h.slug = try f.uniqueSlug(plain);
                if (h.level == 2 or h.level == 3)
                    try f.toc.append(f.tmp, .{ .level = h.level, .slug = h.slug, .plain = plain });
                try f.countTerms(h.inl.nodes);
            },
            .paragraph => |*p| {
                try f.parseInline(p);
                try f.countTerms(p.nodes);
            },
            .code => {},
            .quote => |children| try f.walk(children),
            .list => |l| for (l.items) |item| try f.walk(item),
        };
    }

    fn parseInline(f: *Facts, s: *blocks.Inline) Error!void {
        // `found` spans the whole page, so node ids index the page's links.
        const first = f.found.items.len;
        s.nodes = try inl.parse(f.gpa, f.tmp, s.text, &f.found);
        for (f.found.items[first..]) |x|
            try f.links.append(f.tmp, .{ .xref = x.xref, .dest = x.dest, .offset = s.offset(x.pos) });
        s.segs = &.{}; // they live in `tmp`
    }

    fn uniqueSlug(f: *Facts, plain: []const u8) Error![]const u8 {
        const buf = &f.word;
        buf.clearRetainingCapacity();
        try slug.append(f.tmp, buf, plain);
        const base = try f.gpa.dupe(u8, buf.items);
        if (!f.anchors.contains(base)) {
            try f.anchors.put(f.tmp, base, {});
            return base;
        }
        const next = try f.next_suffix.getOrPut(f.tmp, base);
        var k: u32 = if (next.found_existing) next.value_ptr.* else 2;
        while (true) : (k += 1) {
            buf.clearRetainingCapacity();
            try buf.print(f.tmp, "{s}-{d}", .{ base, k });
            if (!f.anchors.contains(buf.items)) break;
        }
        next.value_ptr.* = k + 1;
        const s = try f.gpa.dupe(u8, buf.items);
        try f.anchors.put(f.tmp, s, {});
        return s;
    }

    /// Counts the words of the search text (section 9, Terms).
    fn countTerms(f: *Facts, nodes: []const inl.Node) Error!void {
        if (!f.index) return;
        const buf = &f.buf;
        buf.clearRetainingCapacity();
        try inl.searchText(f.tmp, buf, nodes);
        try buf.append(f.tmp, ' '); // terminates the last word
        const word = &f.word;
        word.clearRetainingCapacity();
        for (buf.items) |c| {
            switch (c) {
                'A'...'Z' => try word.append(f.tmp, c + 32),
                'a'...'z', '0'...'9', 0x80...0xff => try word.append(f.tmp, c),
                else => {
                    if (word.items.len >= 2) {
                        const e = try f.terms.getOrPut(f.tmp, word.items);
                        if (e.found_existing) {
                            e.value_ptr.* += 1;
                        } else {
                            e.key_ptr.* = try f.tmp.dupe(u8, word.items);
                            e.value_ptr.* = 1;
                        }
                    }
                    word.clearRetainingCapacity();
                },
            }
        }
    }
};

test validPath {
    try std.testing.expect(validPath("content/a-b/c_1.md"));
    try std.testing.expect(!validPath("content/A.md"));
    try std.testing.expect(!validPath("content/.md"));
    try std.testing.expect(!validPath("content/a//b.md"));
}

test parse {
    var arena = std.heap.ArenaAllocator.init(std.testing.allocator);
    defer arena.deinit();
    const a = arena.allocator();
    var d: Diag = .{};
    var ts = [_]template.Template{.{ .name = "page", .path = "templates/page.html", .nodes = &.{} }};
    const set = try template.Set.init(a, &ts);
    const src = "---\ntitle: T\n---\n## A b\n# a  B\n> ## A-b\n\nSee [x](o.md#a-b) and [[p.md]] ok, A b.\n";
    const p = try parse(a, a, "content/g/x.md", src, set, &d);
    try std.testing.expectEqualStrings("g/x.html", p.url);
    try std.testing.expectEqual(@as(usize, 1), p.depth);
    try std.testing.expectEqual(@as(usize, 2), p.toc.len);
    try std.testing.expectEqualStrings("a-b-3", p.toc[1].slug);
    try std.testing.expectEqual(@as(usize, 2), p.links.len);
    try std.testing.expectEqual(@as(usize, 45), p.links[0].offset);
    try std.testing.expect(p.links[1].xref);
    var ok: u32 = 0;
    for (p.terms) |t| if (std.mem.eql(u8, t.word, "ok")) {
        ok = t.count;
    };
    try std.testing.expectEqual(@as(u32, 1), ok);
}
