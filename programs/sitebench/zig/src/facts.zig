//! Per-page facts (spec/m3.md section 3): everything later builds reuse
//! without reparsing the page. A reparsed page also keeps its parsed
//! `Page` (block tree) until its body is rendered.

const std = @import("std");
const page_mod = @import("page.zig");
const render = @import("render.zig");
const template = @import("template.zig");
const Page = page_mod.Page;

/// A cross-reference label in a rendered body: the escaped title of the
/// page at `target` (a `content/...md` path) goes at byte `pos`.
pub const Slot = struct {
    pos: u32,
    target: []const u8,
};

/// A rendered body with its cross-reference labels left as slots.
pub const Body = struct {
    html: []const u8,
    slots: []const Slot,
};

pub const Facts = struct {
    /// `content/...md`.
    path: []const u8,
    /// FNV-1a 64 of the source bytes.
    hash: u64,
    /// `....html`, derived from `path`.
    url: []const u8,
    /// Directories in `url`.
    depth: u32,
    draft: bool,
    /// Raw (unescaped) title.
    title: []const u8,
    weight: i32,
    tags: []const []const u8,
    /// Template name (`page` without a `template:` line).
    template: []const u8,
    /// Offset of the `template:` line, -1 without one.
    template_off: i64,
    anchors: std.StringHashMapUnmanaged(void),
    /// Rendered table of contents.
    toc: []const u8,
    links: []const page_mod.Link,
    /// Empty for drafts.
    terms: []const page_mod.Term,
    /// Null for drafts and for reparsed pages until rendered.
    body: ?Body,
    /// Hash of the page's last written output; null for drafts.
    out_hash: ?u64,

    // Per build, not cached:
    /// Index of `template` in this build's template Set.
    tpl: u32 = 0,
    reparsed: bool = false,
    /// The parsed page of a reparsed page.
    page: ?*const Page = null,

    pub fn fromPage(gpa: std.mem.Allocator, p: *const Page, hash: u64, tpls: template.Set) error{OutOfMemory}!Facts {
        var toc: std.ArrayList(u8) = .empty;
        try render.toc(gpa, &toc, p.toc);
        return .{
            .path = p.path,
            .hash = hash,
            .url = p.url,
            .depth = @intCast(p.depth),
            .draft = p.meta.draft,
            .title = p.meta.title,
            .weight = p.meta.weight,
            .tags = p.meta.tags,
            .template = tpls.templates[p.meta.template].name,
            .template_off = p.meta.template_off,
            .anchors = p.anchors,
            .toc = toc.items,
            .links = p.links,
            .terms = p.terms,
            .body = null,
            .out_hash = null,
            .tpl = p.meta.template,
            .reparsed = true,
            .page = p,
        };
    }
};

/// `guide/intro.html` for `content/guide/intro.md`, and its depth. `path`
/// must start with `content/` and end with `.md`.
pub fn urlOf(gpa: std.mem.Allocator, path: []const u8) error{OutOfMemory}!struct { url: []const u8, depth: u32 } {
    const stem = path["content/".len .. path.len - ".md".len];
    return .{
        .url = try std.mem.concat(gpa, u8, &.{ stem, ".html" }),
        .depth = @intCast(std.mem.count(u8, stem, "/")),
    };
}
