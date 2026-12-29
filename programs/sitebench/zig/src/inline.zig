//! Inline syntax (spec/m2.md section 5): escapes, code spans, links,
//! cross-references and emphasis. Two passes like the reference: a
//! tokenizer, then delimiter matching into a node tree.

const std = @import("std");

pub const Node = union(enum) {
    text: []const u8,
    code: []const u8,
    em: []const Node,
    strong: []const Node,
    /// `id` indexes the page's link list (see `Found`).
    link: struct { label: []const Node, id: u32 },
    xref: struct { id: u32 },
};

/// A link or cross-reference found while parsing, in document order.
pub const Found = struct {
    xref: bool,
    /// Link DEST or cross-reference TARGET.
    dest: []const u8,
    /// Position of the `[` (or `[[`) in the inline text.
    pos: usize,
};

const Tok = union(enum) {
    text: []const u8,
    code: []const u8,
    star: struct { size: u8, open: bool, close: bool },
    link: struct { dest: []const u8, pos: usize, label: []const Tok },
    xref: struct { target: []const u8, pos: usize },
};

fn isPunct(c: u8) bool {
    return switch (c) {
        '!'...'/', ':'...'@', '['...'`', '{'...'~' => true,
        else => false,
    };
}

fn isInlineWs(c: u8) bool {
    return c == ' ' or c == '\t' or c == '\n';
}

const Tokenizer = struct {
    /// Holds text node bytes (kept); tokens and the buffer use `tmp`.
    gpa: std.mem.Allocator,
    tmp: std.mem.Allocator,
    src: []const u8,
    buf: std.ArrayList(u8) = .empty,

    fn flush(t: *Tokenizer, toks: *std.ArrayList(Tok)) !void {
        if (t.buf.items.len == 0) return;
        try toks.append(t.tmp, .{ .text = try t.gpa.dupe(u8, t.buf.items) });
        t.buf.clearRetainingCapacity();
    }

    fn run(t: *Tokenizer, start: usize, end: usize, allow_links: bool) error{OutOfMemory}![]const Tok {
        const s = t.src;
        var toks: std.ArrayList(Tok) = .empty;
        var i = start;
        while (i < end) {
            const c = s[i];
            if (c == '\\' and i + 1 < end and isPunct(s[i + 1])) {
                try t.buf.append(t.tmp, s[i + 1]);
                i += 2;
            } else if (c == '`') {
                var n: usize = 1;
                while (i + n < end and s[i + n] == '`') n += 1;
                var j = i + n;
                var found: ?usize = null;
                while (j < end) {
                    if (s[j] != '`') {
                        j += 1;
                        continue;
                    }
                    var m: usize = 1;
                    while (j + m < end and s[j + m] == '`') m += 1;
                    if (m == n) {
                        found = j;
                        break;
                    }
                    j += m;
                }
                if (found) |f| {
                    try t.flush(&toks);
                    try toks.append(t.tmp, .{ .code = s[i + n .. f] });
                    i = f + n;
                } else {
                    try t.buf.appendSlice(t.tmp, s[i .. i + n]);
                    i += n;
                }
            } else if (c == '[' and allow_links) {
                if (i + 1 < end and s[i + 1] == '[') {
                    if (std.mem.indexOfPos(u8, s[0..end], i + 2, "]]")) |j| {
                        const target = s[i + 2 .. j];
                        if (target.len > 0 and std.mem.indexOfAny(u8, target, " \t\n]") == null) {
                            try t.flush(&toks);
                            try toks.append(t.tmp, .{ .xref = .{ .target = target, .pos = i } });
                            i = j + 2;
                            continue;
                        }
                    }
                }
                var k = i + 1;
                var ok = false;
                while (k < end) {
                    const ch = s[k];
                    if (ch == '\\' and k + 1 < end) {
                        k += 2;
                        continue;
                    }
                    if (ch == '[') break;
                    if (ch == ']') {
                        ok = true;
                        break;
                    }
                    k += 1;
                }
                if (ok and k + 1 < end and s[k + 1] == '(') {
                    if (std.mem.indexOfScalarPos(u8, s[0..end], k + 2, ')')) |m| {
                        const dest = s[k + 2 .. m];
                        if (dest.len > 0 and std.mem.indexOfAny(u8, dest, " \t\n(") == null) {
                            try t.flush(&toks);
                            const label = try t.run(i + 1, k, false);
                            try toks.append(t.tmp, .{ .link = .{ .dest = dest, .pos = i, .label = label } });
                            i = m + 1;
                            continue;
                        }
                    }
                }
                try t.buf.append(t.tmp, c);
                i += 1;
            } else if (c == '*') {
                var n: usize = 1;
                while (i + n < end and s[i + n] == '*') n += 1;
                try t.flush(&toks);
                var p = i;
                var left = n;
                while (left > 0) {
                    const size: u8 = if (left >= 2) 2 else 1;
                    const open = p + size < end and !isInlineWs(s[p + size]);
                    const close = p > start and !isInlineWs(s[p - 1]);
                    try toks.append(t.tmp, .{ .star = .{ .size = size, .open = open, .close = close } });
                    p += size;
                    left -= size;
                }
                i += n;
            } else {
                try t.buf.append(t.tmp, c);
                i += 1;
            }
        }
        try t.flush(&toks);
        return toks.items;
    }
};

const Builder = struct {
    /// Holds the node tree (kept); index arrays and lists use `tmp`.
    gpa: std.mem.Allocator,
    tmp: std.mem.Allocator,
    toks: []const Tok,
    /// next_close[s-1][i]: smallest j >= i where toks[j] is a closing
    /// delimiter of size s, or toks.len. Makes matching linear.
    next_close: [2][]u32,
    links: *std.ArrayList(Found),

    fn init(gpa: std.mem.Allocator, tmp: std.mem.Allocator, toks: []const Tok, links: *std.ArrayList(Found)) !Builder {
        var b: Builder = .{ .gpa = gpa, .tmp = tmp, .toks = toks, .next_close = undefined, .links = links };
        for (&b.next_close, 1..) |*nc, size| {
            nc.* = try tmp.alloc(u32, toks.len + 1);
            nc.*[toks.len] = @intCast(toks.len);
            var i = toks.len;
            while (i > 0) {
                i -= 1;
                const is_close = switch (toks[i]) {
                    .star => |st| st.size == size and st.close,
                    else => false,
                };
                nc.*[i] = if (is_close) @intCast(i) else nc.*[i + 1];
            }
        }
        return b;
    }

    fn build(b: *Builder, lo: usize, hi: usize) error{OutOfMemory}![]const Node {
        var out: std.ArrayList(Node) = .empty;
        var i = lo;
        while (i < hi) {
            switch (b.toks[i]) {
                .star => |st| {
                    if (st.open and i + 2 <= b.toks.len) {
                        const j = b.next_close[st.size - 1][i + 2];
                        if (j < hi) {
                            const inner = try b.build(i + 1, j);
                            try out.append(b.tmp, if (st.size == 2) .{ .strong = inner } else .{ .em = inner });
                            i = j + 1;
                            continue;
                        }
                    }
                    try out.append(b.tmp, .{ .text = if (st.size == 2) "**" else "*" });
                },
                .text => |s| try out.append(b.tmp, .{ .text = s }),
                .code => |s| try out.append(b.tmp, .{ .code = s }),
                .link => |l| {
                    const id: u32 = @intCast(b.links.items.len);
                    try b.links.append(b.tmp, .{ .xref = false, .dest = l.dest, .pos = l.pos });
                    var lb = try Builder.init(b.gpa, b.tmp, l.label, b.links);
                    try out.append(b.tmp, .{ .link = .{ .label = try lb.build(0, l.label.len), .id = id } });
                },
                .xref => |x| {
                    const id: u32 = @intCast(b.links.items.len);
                    try b.links.append(b.tmp, .{ .xref = true, .dest = x.target, .pos = x.pos });
                    try out.append(b.tmp, .{ .xref = .{ .id = id } });
                },
            }
            i += 1;
        }
        return b.gpa.dupe(Node, out.items);
    }
};

/// Parses inline text into nodes; appends the links and cross-references
/// found to `links` (allocated with `tmp`; node ids index that list). The
/// nodes are allocated with `gpa`; scratch data with `tmp` (both arenas).
pub fn parse(gpa: std.mem.Allocator, tmp: std.mem.Allocator, src: []const u8, links: *std.ArrayList(Found)) error{OutOfMemory}![]const Node {
    var t: Tokenizer = .{ .gpa = gpa, .tmp = tmp, .src = src };
    const toks = try t.run(0, src.len, true);
    var b = try Builder.init(gpa, tmp, toks, links);
    return b.build(0, toks.len);
}

/// Appends the plain text (section 5); `links` gives xref targets.
pub fn plainText(gpa: std.mem.Allocator, out: *std.ArrayList(u8), nodes: []const Node, links: []const Found) error{OutOfMemory}!void {
    for (nodes) |n| switch (n) {
        .text, .code => |s| try out.appendSlice(gpa, s),
        .em, .strong => |c| try plainText(gpa, out, c, links),
        .link => |l| try plainText(gpa, out, l.label, links),
        .xref => |x| try out.appendSlice(gpa, links[x.id].dest),
    };
}

/// Appends the search text: code spans and cross-references become one
/// space each.
pub fn searchText(gpa: std.mem.Allocator, out: *std.ArrayList(u8), nodes: []const Node) error{OutOfMemory}!void {
    for (nodes) |n| switch (n) {
        .text => |s| try out.appendSlice(gpa, s),
        .em, .strong => |c| try searchText(gpa, out, c),
        .link => |l| try searchText(gpa, out, l.label),
        .code, .xref => try out.append(gpa, ' '),
    };
}

fn testPlain(src: []const u8, want: []const u8) !void {
    var arena = std.heap.ArenaAllocator.init(std.testing.allocator);
    defer arena.deinit();
    const a = arena.allocator();
    var links: std.ArrayList(Found) = .empty;
    const nodes = try parse(a, a, src, &links);
    var out: std.ArrayList(u8) = .empty;
    try plainText(a, &out, nodes, links.items);
    try std.testing.expectEqualStrings(want, out.items);
}

test parse {
    try testPlain("a \\* `c*d` [x *y*](u.md) [[t.md#a]] **b**", "a * c*d x y t.md#a b");
    var arena = std.heap.ArenaAllocator.init(std.testing.allocator);
    defer arena.deinit();
    const a = arena.allocator();
    var links: std.ArrayList(Found) = .empty;
    const nodes = try parse(a, a, "*a **b** c* ***", &links);
    try std.testing.expect(nodes[0] == .em);
    try std.testing.expect(nodes[0].em[1] == .strong);
    try std.testing.expectEqualStrings("**", nodes[2].text);
    _ = try parse(a, a, "[a](b) [[c]] [d] (e)", &links);
    try std.testing.expectEqual(@as(usize, 2), links.items.len);
    try std.testing.expectEqual(@as(usize, 7), links.items[1].pos);
}
