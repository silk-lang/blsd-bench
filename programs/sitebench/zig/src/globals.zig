//! Site-wide outputs built from page facts only (spec/m2.md section 9):
//! nav.html (through the `nav` template), sitemap.xml and search.json.

const std = @import("std");
const escape = @import("escape.zig");
const template = @import("template.zig");
const config = @import("config.zig");
const Page = @import("facts.zig").Facts;

const Buf = std.ArrayList(u8);

/// Published page indices sorted by URL.
pub fn byUrl(gpa: std.mem.Allocator, pages: []const Page, published: []const u32) error{OutOfMemory}![]u32 {
    const out = try gpa.dupe(u32, published);
    std.mem.sortUnstable(u32, out, pages, struct {
        fn lt(ps: []const Page, a: u32, b: u32) bool {
            return std.mem.lessThan(u8, ps[a].url, ps[b].url);
        }
    }.lt);
    return out;
}

/// Renders nav.html: navigation items sorted by weight, then URL.
pub fn nav(gpa: std.mem.Allocator, tpls: template.Set, conf: config.Config, pages: []const Page, by_url: []const u32, weights: []const []const u8, depths: []const []const u8) error{OutOfMemory}![]u8 {
    const order = try gpa.dupe(u32, by_url);
    std.mem.sortUnstable(u32, order, pages, struct {
        fn lt(ps: []const Page, a: u32, b: u32) bool {
            if (ps[a].weight != ps[b].weight) return ps[a].weight < ps[b].weight;
            return std.mem.lessThan(u8, ps[a].url, ps[b].url);
        }
    }.lt);
    const items = try gpa.alloc(template.NavItem, order.len);
    for (order, items) |pi, *it| {
        const p = &pages[pi];
        it.* = .{ .title = p.title, .url = p.url, .depth = depths[pi], .weight = weights[pi], .tags = p.tags };
    }
    const vals: template.NavValues = .{ .site_title = conf.title, .base_url = conf.base_url, .pages = items };
    var out: Buf = .empty;
    try tpls.render(gpa, &out, tpls.index("nav").?, .{ .nav = &vals });
    return out.items;
}

pub fn sitemap(gpa: std.mem.Allocator, conf: config.Config, pages: []const Page, by_url: []const u32) error{OutOfMemory}![]u8 {
    var out: Buf = .empty;
    try out.appendSlice(gpa, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n" ++
        "<urlset xmlns=\"http://www.sitemaps.org/schemas/sitemap/0.9\">\n");
    for (by_url) |pi| {
        try out.appendSlice(gpa, "<url><loc>");
        try escape.xml(gpa, &out, conf.base_url);
        try escape.xml(gpa, &out, pages[pi].url);
        try out.appendSlice(gpa, "</loc></url>\n");
    }
    try out.appendSlice(gpa, "</urlset>\n");
    return out.items;
}

const Posting = struct { page: u32, count: u32 };

/// search.json from the published pages' terms. Returns the document and
/// sets `n_terms` to the number of distinct terms.
pub fn search(gpa: std.mem.Allocator, pages: []const Page, by_url: []const u32, n_terms: *u64) error{OutOfMemory}![]u8 {
    var postings: std.StringHashMapUnmanaged(std.ArrayList(Posting)) = .empty;
    for (by_url, 0..) |pi, num| {
        for (pages[pi].terms) |t| {
            const e = try postings.getOrPut(gpa, t.word);
            if (!e.found_existing) e.value_ptr.* = .empty;
            try e.value_ptr.append(gpa, .{ .page = @intCast(num), .count = t.count });
        }
    }
    const terms = try gpa.alloc([]const u8, postings.count());
    var it = postings.keyIterator();
    var k: usize = 0;
    while (it.next()) |key| : (k += 1) terms[k] = key.*;
    std.mem.sortUnstable([]const u8, terms, {}, struct {
        fn lt(_: void, a: []const u8, b: []const u8) bool {
            return std.mem.lessThan(u8, a, b);
        }
    }.lt);
    n_terms.* = terms.len;

    var out: Buf = .empty;
    try out.appendSlice(gpa, "{\"pages\":[\n");
    for (by_url, 0..) |pi, i| {
        if (i > 0) try out.appendSlice(gpa, ",\n");
        try out.appendSlice(gpa, "{\"url\":");
        try escape.json(gpa, &out, pages[pi].url);
        try out.appendSlice(gpa, ",\"title\":");
        try escape.json(gpa, &out, pages[pi].title);
        try out.append(gpa, '}');
    }
    try out.appendSlice(gpa, "\n],\"terms\":[\n");
    for (terms, 0..) |t, i| {
        if (i > 0) try out.appendSlice(gpa, ",\n");
        try out.append(gpa, '[');
        try escape.json(gpa, &out, t);
        try out.appendSlice(gpa, ",[");
        for (postings.get(t).?.items, 0..) |p, j| {
            if (j > 0) try out.append(gpa, ',');
            try out.print(gpa, "[{d},{d}]", .{ p.page, p.count });
        }
        try out.appendSlice(gpa, "]]");
    }
    try out.appendSlice(gpa, "\n]}\n");
    return out.items;
}
