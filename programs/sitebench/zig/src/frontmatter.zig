//! Front matter (spec/m2.md section 3): `---`, `key: value` entries, `---`.
//! Keys: title, weight, tags, draft, template.

const std = @import("std");
const text = @import("text.zig");
const template = @import("template.zig");
const Diag = @import("diag.zig").Diag;
const Error = @import("diag.zig").Error;
const Line = text.Line;

pub const Key = enum { title, weight, tags, draft, template };

pub const Meta = struct {
    /// Raw (unescaped) title, pointing into the page source.
    title: []const u8,
    weight: i32 = 0,
    /// Tag names, pointing into the page source.
    tags: []const []const u8 = &.{},
    draft: bool = false,
    /// Index of the page template in the template Set.
    template: u32,
    /// File offset of the `template:` line, or -1 without one.
    template_off: i64 = -1,
    /// Index of the first body line in the page's line array.
    body_line: usize,
};

/// `-?[0-9]+`, no leading zeros, no `-0`, absolute value <= 1000000.
pub fn parseWeight(v: []const u8) ?i32 {
    const neg = v.len > 0 and v[0] == '-';
    const digits = if (neg) v[1..] else v;
    if (digits.len == 0 or digits.len > 7) return null;
    for (digits) |c| if (c < '0' or c > '9') return null;
    if (digits.len > 1 and digits[0] == '0') return null;
    if (neg and digits[0] == '0') return null;
    const n = std.fmt.parseInt(i32, digits, 10) catch return null;
    if (n > 1000000) return null;
    return if (neg) -n else n;
}

fn isTag(s: []const u8) bool {
    if (s.len == 0) return false;
    for (s) |c| switch (c) {
        'a'...'z', '0'...'9', '-' => {},
        else => return false,
    };
    return true;
}

/// `[a, b]`: items trimmed of spaces, `[a-z0-9-]+`, no duplicates.
pub fn parseTags(gpa: std.mem.Allocator, v: []const u8) error{OutOfMemory}!?[]const []const u8 {
    if (v.len < 2 or v[0] != '[' or v[v.len - 1] != ']') return null;
    const inner = v[1 .. v.len - 1];
    if (std.mem.trim(u8, inner, " ").len == 0) return &.{};
    var tags: std.ArrayList([]const u8) = .empty;
    var it = std.mem.splitScalar(u8, inner, ',');
    while (it.next()) |part| {
        const t = std.mem.trim(u8, part, " ");
        var ok = isTag(t);
        for (tags.items) |seen| ok = ok and !std.mem.eql(u8, seen, t);
        if (!ok) {
            tags.deinit(gpa);
            return null;
        }
        try tags.append(gpa, t);
    }
    return try tags.toOwnedSlice(gpa);
}

/// Parses the front matter at the start of `lines`. `data_len` is the file
/// length (offset of a missing closing line). `gpa` is an arena.
pub fn parse(gpa: std.mem.Allocator, lines: []const Line, path: []const u8, data_len: usize, tpls: template.Set, d: *Diag) Error!Meta {
    if (lines.len == 0 or !std.mem.eql(u8, lines[0].text, "---"))
        return d.fail(.front_matter, path, 0);
    var seen = std.EnumSet(Key).empty;
    var m: Meta = .{ .title = "", .template = tpls.index("page").?, .body_line = 0 };
    var i: usize = 1;
    while (i < lines.len) : (i += 1) {
        const l = lines[i];
        if (std.mem.eql(u8, l.text, "---")) {
            if (!seen.contains(.title)) return d.fail(.missing_title, path, l.start);
            m.body_line = i + 1;
            return m;
        }
        if (text.isBlank(l.text)) continue;
        const e = text.parseEntry(l.text) orelse return d.fail(.front_matter, path, l.start);
        const key = std.meta.stringToEnum(Key, e.key) orelse return d.fail(.front_matter, path, l.start);
        if (seen.contains(key)) return d.fail(.front_matter, path, l.start);
        seen.insert(key);
        const v = e.value;
        const ok = switch (key) {
            .title => blk: {
                m.title = v;
                break :blk v.len > 0;
            },
            .weight => blk: {
                m.weight = parseWeight(v) orelse break :blk false;
                break :blk true;
            },
            .tags => blk: {
                m.tags = (try parseTags(gpa, v)) orelse break :blk false;
                break :blk true;
            },
            .draft => blk: {
                m.draft = std.mem.eql(u8, v, "true");
                break :blk m.draft or std.mem.eql(u8, v, "false");
            },
            .template => blk: {
                m.template_off = @intCast(l.start);
                m.template = tpls.pageTemplate(v) orelse break :blk false;
                break :blk true;
            },
        };
        if (!ok) return d.fail(.bad_value, path, l.start);
    }
    return d.fail(.front_matter, path, data_len);
}

test parseWeight {
    try std.testing.expectEqual(@as(?i32, -1000000), parseWeight("-1000000"));
    try std.testing.expectEqual(@as(?i32, 0), parseWeight("0"));
    try std.testing.expectEqual(@as(?i32, null), parseWeight("-0"));
    try std.testing.expectEqual(@as(?i32, null), parseWeight("01"));
    try std.testing.expectEqual(@as(?i32, null), parseWeight("1000001"));
    try std.testing.expectEqual(@as(?i32, null), parseWeight("+1"));
    try std.testing.expectEqual(@as(?i32, null), parseWeight("-"));
}

test parseTags {
    const gpa = std.testing.allocator;
    const t = (try parseTags(gpa, "[a,  b-1 ]")).?;
    defer gpa.free(t);
    try std.testing.expectEqual(@as(usize, 2), t.len);
    try std.testing.expectEqualStrings("b-1", t[1]);
    try std.testing.expectEqual(@as(usize, 0), (try parseTags(gpa, "[ ]")).?.len);
    try std.testing.expect((try parseTags(gpa, "[a,a]")) == null);
    try std.testing.expect((try parseTags(gpa, "[a,]")) == null);
    try std.testing.expect((try parseTags(gpa, "[A]")) == null);
}
