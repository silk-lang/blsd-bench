//! HTML rendering of the block tree, inline nodes and the table of
//! contents (spec/m2.md sections 6 and 7).

const std = @import("std");
const escape = @import("escape.zig");
const blocks = @import("blocks.zig");
const inl = @import("inline.zig");
const page_mod = @import("page.zig");
const links = @import("links.zig");
const Slot = @import("facts.zig").Slot;
const Block = blocks.Block;

const Buf = std.ArrayList(u8);

pub const Renderer = struct {
    gpa: std.mem.Allocator,
    out: *Buf,
    resolved: links.Resolved,
    /// Receives a slot per cross-reference label (spec/m3.md section 3).
    slots: *std.ArrayList(Slot),

    /// Blocks rendered and joined with LF.
    pub fn body(r: Renderer, bs: []const Block) error{OutOfMemory}!void {
        for (bs, 0..) |b, i| {
            if (i > 0) try r.out.append(r.gpa, '\n');
            try r.block(b);
        }
    }

    fn block(r: Renderer, b: Block) error{OutOfMemory}!void {
        const gpa = r.gpa;
        const out = r.out;
        switch (b) {
            .heading => |h| {
                try out.print(gpa, "<h{d} id=\"{s}\">", .{ h.level, h.slug });
                try r.nodes(h.inl.nodes);
                try out.print(gpa, "</h{d}>", .{h.level});
            },
            .paragraph => |p| {
                try out.appendSlice(gpa, "<p>");
                try r.nodes(p.nodes);
                try out.appendSlice(gpa, "</p>");
            },
            .code => |c| {
                if (c.lang.len > 0) {
                    try out.appendSlice(gpa, "<pre><code class=\"language-");
                    try escape.html(gpa, out, c.lang);
                    try out.appendSlice(gpa, "\">");
                } else try out.appendSlice(gpa, "<pre><code>");
                for (c.lines) |l| {
                    try escape.html(gpa, out, l);
                    try out.append(gpa, '\n');
                }
                try out.appendSlice(gpa, "</code></pre>");
            },
            .quote => |children| {
                if (children.len == 0) return out.appendSlice(gpa, "<blockquote></blockquote>");
                try out.appendSlice(gpa, "<blockquote>\n");
                try r.body(children);
                try out.appendSlice(gpa, "\n</blockquote>");
            },
            .list => |l| {
                if (!l.ordered) {
                    try out.appendSlice(gpa, "<ul>\n");
                } else if (l.start == 1) {
                    try out.appendSlice(gpa, "<ol>\n");
                } else try out.print(gpa, "<ol start=\"{d}\">\n", .{l.start});
                for (l.items, 0..) |item, i| {
                    if (i > 0) try out.append(gpa, '\n');
                    try out.appendSlice(gpa, "<li>");
                    for (item, 0..) |child, k| {
                        if (k > 0) try out.append(gpa, '\n');
                        if (k == 0 and child == .paragraph) {
                            try r.nodes(child.paragraph.nodes);
                        } else try r.block(child);
                    }
                    try out.appendSlice(gpa, "</li>");
                }
                try out.appendSlice(gpa, if (l.ordered) "\n</ol>" else "\n</ul>");
            },
        }
    }

    fn nodes(r: Renderer, ns: []const inl.Node) error{OutOfMemory}!void {
        const gpa = r.gpa;
        const out = r.out;
        for (ns) |n| switch (n) {
            .text => |s| try escape.html(gpa, out, s),
            .code => |s| {
                try out.appendSlice(gpa, "<code>");
                try escape.html(gpa, out, s);
                try out.appendSlice(gpa, "</code>");
            },
            .em => |c| {
                try out.appendSlice(gpa, "<em>");
                try r.nodes(c);
                try out.appendSlice(gpa, "</em>");
            },
            .strong => |c| {
                try out.appendSlice(gpa, "<strong>");
                try r.nodes(c);
                try out.appendSlice(gpa, "</strong>");
            },
            .link => |l| {
                try out.appendSlice(gpa, "<a href=\"");
                try escape.html(gpa, out, r.resolved.hrefs[l.id]);
                try out.appendSlice(gpa, "\">");
                try r.nodes(l.label);
                try out.appendSlice(gpa, "</a>");
            },
            .xref => |x| {
                try out.appendSlice(gpa, "<a href=\"");
                try escape.html(gpa, out, r.resolved.hrefs[x.id]);
                try out.appendSlice(gpa, "\">");
                try r.slots.append(gpa, .{ .pos = @intCast(out.items.len), .target = r.resolved.targets[x.id] });
                try out.appendSlice(gpa, "</a>");
            },
        };
    }
};

/// Fills a body's slots with the escaped titles `titleOf` returns.
pub fn fillBody(gpa: std.mem.Allocator, out: *Buf, html: []const u8, slots: []const Slot, ctx: anytype, comptime titleOf: fn (@TypeOf(ctx), []const u8) []const u8) error{OutOfMemory}!void {
    var prev: usize = 0;
    for (slots) |s| {
        try out.appendSlice(gpa, html[prev..s.pos]);
        try escape.html(gpa, out, titleOf(ctx, s.target));
        prev = s.pos;
    }
    try out.appendSlice(gpa, html[prev..]);
}

/// The table of contents fragment; empty without level 2-3 headings.
pub fn toc(gpa: std.mem.Allocator, out: *Buf, entries: []const page_mod.TocEntry) error{OutOfMemory}!void {
    if (entries.len == 0) return;
    try out.appendSlice(gpa, "<ul class=\"toc\">\n");
    for (entries) |e| {
        try out.print(gpa, "<li class=\"toc-{d}\"><a href=\"#{s}\">", .{ e.level, e.slug });
        try escape.html(gpa, out, e.plain);
        try out.appendSlice(gpa, "</a></li>\n");
    }
    try out.appendSlice(gpa, "</ul>");
}
