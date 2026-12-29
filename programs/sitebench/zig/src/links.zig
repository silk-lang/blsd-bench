//! Link resolution across pages (spec/m2.md section 6). Works only on page
//! facts (cached or fresh): each page's link list and the published pages'
//! anchors and URLs, looked up by path in a hash map.

const std = @import("std");
const Facts = @import("facts.zig").Facts;
const diag = @import("diag.zig");
const Diag = diag.Diag;
const Error = diag.Error;

/// Published pages by path (`content/...md`) -> index into the facts array.
pub const Index = std.StringHashMapUnmanaged(u32);

/// The rendering inputs of one page's links, indexed like `Page.links`.
pub const Resolved = struct {
    /// Final href (not yet escaped).
    hrefs: []const []const u8,
    /// Target page path for cross-references; empty for links.
    targets: []const []const u8,
};

/// Appends the relative URL from a page at `from` to `to` (both site URLs).
pub fn appendRelativeUrl(gpa: std.mem.Allocator, out: *std.ArrayList(u8), from: []const u8, to: []const u8) error{OutOfMemory}!void {
    var fi = std.mem.splitScalar(u8, from, '/');
    var ti = std.mem.splitScalar(u8, to, '/');
    const from_dirs = std.mem.count(u8, from, "/");
    const to_dirs = std.mem.count(u8, to, "/");
    var k: usize = 0;
    while (k < from_dirs and k < to_dirs) : (k += 1) {
        if (!std.mem.eql(u8, fi.next().?, ti.peek().?)) break;
        _ = ti.next();
    }
    for (k..from_dirs) |_| try out.appendSlice(gpa, "../");
    try out.appendSlice(gpa, ti.rest());
}

fn isExternal(dest: []const u8) bool {
    return std.mem.indexOf(u8, dest, "://") != null or std.mem.startsWith(u8, dest, "mailto:");
}

/// Resolves the links of published page `p` in offset order. Adds the
/// number of internal links resolved to `count`.
pub fn resolve(gpa: std.mem.Allocator, p: *const Facts, pages: []const Facts, published: *const Index, count: *u64, d: *Diag) Error!Resolved {
    const hrefs = try gpa.alloc([]const u8, p.links.len);
    const targets = try gpa.alloc([]const u8, p.links.len);
    // Links are collected in document order, which is offset order.
    var segs: std.ArrayList([]const u8) = .empty;
    defer segs.deinit(gpa);
    var key: std.ArrayList(u8) = .empty;
    defer key.deinit(gpa);
    const base_dir = std.fs.path.dirnamePosix(p.path).?; // "content[/...]"
    for (p.links, hrefs, targets) |l, *href, *title| {
        title.* = "";
        const dest = l.dest;
        if (!l.xref) {
            if (isExternal(dest)) {
                href.* = dest;
                continue;
            }
            if (dest.len > 0 and dest[0] == '#') {
                if (!p.anchors.contains(dest[1..])) return d.fail(.broken_anchor, p.path, l.offset);
                href.* = dest;
                count.* += 1;
                continue;
            }
        }
        const hash = std.mem.indexOfScalar(u8, dest, '#');
        const target_path = if (hash) |h| dest[0..h] else dest;
        if (!std.mem.endsWith(u8, target_path, ".md")) {
            if (l.xref) return d.fail(.broken_link, p.path, l.offset);
            href.* = dest;
            continue;
        }
        segs.clearRetainingCapacity();
        if (target_path[0] != '/') {
            var it = std.mem.splitScalar(u8, base_dir, '/');
            _ = it.next(); // "content"
            while (it.next()) |s| try segs.append(gpa, s);
        }
        var it = std.mem.splitScalar(u8, target_path, '/');
        while (it.next()) |s| {
            if (s.len == 0 or std.mem.eql(u8, s, ".")) continue;
            if (std.mem.eql(u8, s, "..")) {
                if (segs.items.len == 0) return d.fail(.broken_link, p.path, l.offset);
                segs.items.len -= 1;
            } else try segs.append(gpa, s);
        }
        if (segs.items.len == 0) return d.fail(.broken_link, p.path, l.offset);
        key.clearRetainingCapacity();
        try key.appendSlice(gpa, "content");
        for (segs.items) |s| {
            try key.append(gpa, '/');
            try key.appendSlice(gpa, s);
        }
        const ti = published.get(key.items) orelse return d.fail(.broken_link, p.path, l.offset);
        const target = &pages[ti];
        var out: std.ArrayList(u8) = .empty;
        try appendRelativeUrl(gpa, &out, p.url, target.url);
        if (hash) |h| {
            if (!target.anchors.contains(dest[h + 1 ..])) return d.fail(.broken_anchor, p.path, l.offset);
            try out.appendSlice(gpa, dest[h..]);
        }
        href.* = out.items;
        if (l.xref) title.* = target.path;
        count.* += 1;
    }
    return .{ .hrefs = hrefs, .targets = targets };
}

fn testRel(from: []const u8, to: []const u8, want: []const u8) !void {
    const gpa = std.testing.allocator;
    var out: std.ArrayList(u8) = .empty;
    defer out.deinit(gpa);
    try appendRelativeUrl(gpa, &out, from, to);
    try std.testing.expectEqualStrings(want, out.items);
}

test appendRelativeUrl {
    try testRel("a/b/x.html", "a/c/y.html", "../c/y.html");
    try testRel("x.html", "a/y.html", "a/y.html");
    try testRel("a/x.html", "y.html", "../y.html");
    try testRel("a/x.html", "a/x.html", "x.html");
    try testRel("a/x.html", "a/b/x.html", "b/x.html");
}
