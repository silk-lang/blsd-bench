//! Block parser (spec/m2.md section 4): a block tree whose inline sources
//! keep their original file offsets. Containers (blockquotes, list items)
//! re-parse their content lines, each line keeping its file offset.

const std = @import("std");
const text = @import("text.zig");
const inl = @import("inline.zig");
const diag = @import("diag.zig");
const Line = text.Line;
const Diag = diag.Diag;
const Error = diag.Error;

pub const max_depth = 8;

/// A piece of inline source: where line `k` of the joined text starts
/// (`pos`) and the file offset of that byte (`off`).
pub const Seg = struct {
    pos: usize,
    off: usize,
};

/// Heading or paragraph text: trimmed lines joined with LF.
pub const Inline = struct {
    text: []const u8,
    segs: []const Seg,
    /// Parsed inline nodes, filled in by `page.derive`.
    nodes: []const inl.Node = &.{},

    /// File offset of byte `pos` of `text`.
    pub fn offset(s: Inline, pos: usize) usize {
        var lo: usize = 0;
        var hi: usize = s.segs.len;
        while (hi - lo > 1) {
            const mid = (lo + hi) / 2;
            if (s.segs[mid].pos <= pos) lo = mid else hi = mid;
        }
        return s.segs[lo].off + (pos - s.segs[lo].pos);
    }
};

pub const Heading = struct {
    level: u8,
    inl: Inline,
    /// Final (unique) slug, filled in by `page.derive`.
    slug: []const u8 = "",
};

pub const Code = struct {
    /// Possibly empty.
    lang: []const u8,
    lines: []const []const u8,
};

pub const List = struct {
    ordered: bool,
    start: u32,
    items: []const []Block,
};

pub const Block = union(enum) {
    heading: Heading,
    paragraph: Inline,
    code: Code,
    quote: []Block,
    list: List,
};

/// Fence length (>= 3 backticks at column 0), or 0.
fn fenceOf(s: []const u8) usize {
    var n: usize = 0;
    while (n < s.len and s[n] == '`') n += 1;
    return if (n >= 3) n else 0;
}

const HeadingLine = struct { level: u8, start: usize, text: []const u8 };

fn headingOf(s: []const u8) ?HeadingLine {
    var n: usize = 0;
    while (n < s.len and s[n] == '#') n += 1;
    if (n < 1 or n > 6) return null;
    if (n != s.len and !text.isWs(s[n])) return null;
    var lead = n;
    while (lead < s.len and text.isWs(s[lead])) lead += 1;
    return .{ .level = @intCast(n), .start = lead, .text = text.trimWs(s[n..]) };
}

const Marker = struct {
    indent: usize,
    ordered: bool,
    num: u32,
    /// Content column C = I + M + 1.
    col: usize,
};

fn listMarker(s: []const u8) ?Marker {
    const i = text.indentOf(s);
    const rest = s[i..];
    if (rest.len == 0) return null;
    var m: usize = 1;
    var ordered = false;
    var num: u32 = 0;
    if (rest[0] != '-' and rest[0] != '*') {
        var dn: usize = 0;
        while (dn < rest.len and dn < 9 and rest[dn] >= '0' and rest[dn] <= '9') dn += 1;
        if (dn == 0 or dn >= rest.len or rest[dn] != '.') return null;
        num = std.fmt.parseInt(u32, rest[0..dn], 10) catch unreachable;
        m = dn + 1;
        ordered = true;
    }
    if (rest.len > m and rest[m] != ' ') return null;
    return .{ .indent = i, .ordered = ordered, .num = num, .col = i + m + 1 };
}

fn isBlockStart(s: []const u8) bool {
    return fenceOf(s) != 0 or headingOf(s) != null or (s.len > 0 and s[0] == '>') or listMarker(s) != null;
}

/// Python `bytes.isspace` bytes: the reference splits the fence info with
/// `bytes.split()`, which splits at all of these, not only space and tab.
fn isPySpace(c: u8) bool {
    return c == ' ' or (c >= '\t' and c <= '\r');
}

/// The first word of the info string (see `isPySpace`), possibly empty.
fn fenceLang(info: []const u8) []const u8 {
    var i: usize = 0;
    while (i < info.len and isPySpace(info[i])) i += 1;
    var j = i;
    while (j < info.len and !isPySpace(info[j])) j += 1;
    return info[i..j];
}

fn isClosingFence(s: []const u8, n: usize) bool {
    const t = std.mem.trimEnd(u8, s, text.ws);
    if (t.len < n) return false;
    for (t) |c| if (c != '`') return false;
    return true;
}

/// Allocators of a parse: `gpa` (an arena) holds the block tree; `tmp`
/// (a per-page arena) holds container lines and inline segments, which are
/// only needed until the page's facts are derived.
pub const Alloc = struct {
    gpa: std.mem.Allocator,
    tmp: std.mem.Allocator,
};

/// Parses the lines of one container (the body at depth 0).
pub fn parse(al: Alloc, lines: []const Line, depth: usize, path: []const u8, d: *Diag) Error![]Block {
    const gpa = al.gpa;
    const tmp = al.tmp;
    var out: std.ArrayList(Block) = .empty;
    var i: usize = 0;
    const n = lines.len;
    while (i < n) {
        const l = lines[i];
        if (text.isBlank(l.text)) {
            i += 1;
            continue;
        }
        const ft = fenceOf(l.text);
        if (ft != 0) {
            var j = i + 1;
            while (j < n and !isClosingFence(lines[j].text, ft)) j += 1;
            if (j >= n) return d.fail(.unclosed_fence, path, l.start);
            const code = try gpa.alloc([]const u8, j - i - 1);
            for (lines[i + 1 .. j], code) |cl, *c| c.* = cl.text;
            const info = text.trimWs(l.text[ft..]);
            try out.append(tmp, .{ .code = .{ .lang = fenceLang(info), .lines = code } });
            i = j + 1;
            continue;
        }
        if (headingOf(l.text)) |h| {
            const segs = try tmp.alloc(Seg, 1);
            segs[0] = .{ .pos = 0, .off = l.start + h.start };
            try out.append(tmp, .{ .heading = .{ .level = h.level, .inl = .{ .text = h.text, .segs = segs } } });
            i += 1;
            continue;
        }
        if (l.text[0] == '>') {
            if (depth + 1 > max_depth) return d.fail(.too_deep, path, l.start);
            var sub: std.ArrayList(Line) = .empty;
            var j = i;
            while (j < n and lines[j].text.len > 0 and lines[j].text[0] == '>') : (j += 1) {
                const t = lines[j].text;
                const cut: usize = if (t.len > 1 and t[1] == ' ') 2 else 1;
                try sub.append(tmp, .{ .start = lines[j].start + cut, .text = t[cut..] });
            }
            try out.append(tmp, .{ .quote = try parse(al, sub.items, depth + 1, path, d) });
            i = j;
            continue;
        }
        if (listMarker(l.text)) |first| {
            if (depth + 1 > max_depth) return d.fail(.too_deep, path, l.start);
            i = try parseList(al, lines, i, first, &out, depth, path, d);
            continue;
        }
        // Paragraph: find its end, then record segments and join.
        var end = i + 1;
        while (end < n and !text.isBlank(lines[end].text) and !isBlockStart(lines[end].text)) end += 1;
        const segs = try tmp.alloc(Seg, end - i);
        var pos: usize = 0;
        for (lines[i..end], segs) |pl, *sg| {
            const lead = pl.text.len - std.mem.trimStart(u8, pl.text, text.ws).len;
            sg.* = .{ .pos = pos, .off = pl.start + lead };
            pos += text.trimWs(pl.text).len + 1;
        }
        const ptext = if (end - i == 1) text.trimWs(l.text) else blk: {
            const buf = try gpa.alloc(u8, pos - 1);
            for (lines[i..end], segs, 0..) |pl, sg, k| {
                const t = text.trimWs(pl.text);
                @memcpy(buf[sg.pos..][0..t.len], t);
                if (k + 1 < segs.len) buf[sg.pos + t.len] = '\n';
            }
            break :blk buf;
        };
        try out.append(tmp, .{ .paragraph = .{ .text = ptext, .segs = segs } });
        i = end;
    }
    return gpa.dupe(Block, out.items);
}

/// Parses a list starting at line `start` (a list item line). Returns the
/// index of the first line after the list.
fn parseList(al: Alloc, lines: []const Line, start: usize, first: Marker, out: *std.ArrayList(Block), depth: usize, path: []const u8, d: *Diag) Error!usize {
    const tmp = al.tmp;
    const n = lines.len;
    var items: std.ArrayList([]Block) = .empty;
    var i = start;
    var m = first;
    while (true) {
        const l = lines[i];
        const c = m.col;
        var content: std.ArrayList(Line) = .empty;
        try content.append(tmp, .{ .start = l.start + c, .text = if (l.text.len > c) l.text[c..] else "" });
        var j = i + 1;
        while (j < n) {
            const t = lines[j].text;
            if (text.isBlank(t)) {
                var k = j;
                while (k < n and text.isBlank(lines[k].text)) k += 1;
                if (k < n and text.indentOf(lines[k].text) >= c) {
                    for (lines[j..k]) |bl| {
                        const cut = @min(c, bl.text.len);
                        try content.append(tmp, .{ .start = bl.start + cut, .text = bl.text[cut..] });
                    }
                    j = k;
                    continue;
                }
                break;
            }
            if (text.indentOf(t) >= c) {
                try content.append(tmp, .{ .start = lines[j].start + c, .text = t[c..] });
                j += 1;
                continue;
            }
            break;
        }
        try items.append(tmp, try parse(al, content.items, depth + 1, path, d));
        var k = j;
        while (k < n and text.isBlank(lines[k].text)) k += 1;
        if (k < n) {
            if (listMarker(lines[k].text)) |nm| {
                if (nm.indent == first.indent and nm.ordered == first.ordered) {
                    i = k;
                    m = nm;
                    continue;
                }
            }
        }
        try out.append(tmp, .{ .list = .{ .ordered = first.ordered, .start = first.num, .items = try al.gpa.dupe([]Block, items.items) } });
        return j;
    }
}

test parse {
    var arena = std.heap.ArenaAllocator.init(std.testing.allocator);
    defer arena.deinit();
    const a = arena.allocator();
    const al: Alloc = .{ .gpa = a, .tmp = a };
    var d: Diag = .{};
    const src = "# Hi\n a \n b\n####### x\n\n> q\n>\n- one\n  two\n\n  three\n- four\n```py x\ncode\n```\n";
    const bs = try parse(al, try text.splitLines(a, src), 0, "p", &d);
    try std.testing.expectEqual(@as(usize, 5), bs.len);
    try std.testing.expectEqualStrings("Hi", bs[0].heading.inl.text);
    try std.testing.expectEqualStrings("a\nb\n####### x", bs[1].paragraph.text);
    try std.testing.expectEqual(@as(usize, 12), bs[1].paragraph.offset(4));
    try std.testing.expectEqual(@as(usize, 11), bs[1].paragraph.offset(3));
    try std.testing.expectEqualStrings("q", bs[2].quote[0].paragraph.text);
    try std.testing.expectEqual(@as(usize, 2), bs[3].list.items.len);
    try std.testing.expectEqual(@as(usize, 2), bs[3].list.items[0].len);
    try std.testing.expectEqualStrings("py", bs[4].code.lang);

    try std.testing.expectError(error.Failed, parse(al, try text.splitLines(a, "x\n```\nab"), 0, "p", &d));
    try std.testing.expectEqual(@as(usize, 2), d.offset);
    try std.testing.expectError(error.Failed, parse(al, try text.splitLines(a, ">>>>>>>> a\n>>>>>>>>> b"), 0, "p", &d));
    try std.testing.expectEqual(diag.Category.too_deep, d.category);
    try std.testing.expectEqual(@as(usize, 19), d.offset);
}
