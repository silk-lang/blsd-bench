//! UTF-8 validation and line splitting (spec/m1.md section 2) and small
//! lexical helpers shared by the parsers.

const std = @import("std");

/// Byte offsets into the original file, end exclusive.
pub const Span = struct {
    start: usize,
    end: usize,
};

/// Returns the offset of the first byte of the first invalid UTF-8
/// sequence, or null when `data` is valid (no overlongs, no surrogates,
/// nothing above U+10FFFF).
pub fn firstInvalidUtf8(data: []const u8) ?usize {
    var i: usize = 0;
    const n = data.len;
    while (i < n) {
        const b = data[i];
        if (b < 0x80) {
            i += 1;
            continue;
        }
        var len: usize = undefined;
        var lo: u8 = 0x80;
        var hi: u8 = 0xBF;
        switch (b) {
            0xC2...0xDF => len = 2,
            0xE0 => {
                len = 3;
                lo = 0xA0;
            },
            0xE1...0xEC, 0xEE, 0xEF => len = 3,
            0xED => {
                len = 3;
                hi = 0x9F;
            },
            0xF0 => {
                len = 4;
                lo = 0x90;
            },
            0xF1...0xF3 => len = 4,
            0xF4 => {
                len = 4;
                hi = 0x8F;
            },
            else => return i,
        }
        if (i + 1 >= n or data[i + 1] < lo or data[i + 1] > hi) return i;
        var k: usize = 2;
        while (k < len) : (k += 1) {
            if (i + k >= n or data[i + k] < 0x80 or data[i + k] > 0xBF) return i;
        }
        i += len;
    }
    return null;
}

/// One line: its text without LF (and without a CR right before the LF),
/// and the offset of its first byte.
pub const Line = struct {
    start: usize,
    text: []const u8,

    pub fn span(l: Line) Span {
        return .{ .start = l.start, .end = l.start + l.text.len };
    }
};

/// Splits at LF; a CR immediately before an LF is removed; a final line
/// without LF is still a line. Slices point into `data`.
pub fn splitLines(gpa: std.mem.Allocator, data: []const u8) error{OutOfMemory}![]Line {
    var lines: std.ArrayList(Line) = .empty;
    errdefer lines.deinit(gpa);
    var pos: usize = 0;
    while (pos < data.len) {
        const nl = std.mem.indexOfScalarPos(u8, data, pos, '\n');
        const end = nl orelse data.len;
        var t = data[pos..end];
        if (nl != null and t.len > 0 and t[t.len - 1] == '\r') t = t[0 .. t.len - 1];
        try lines.append(gpa, .{ .start = pos, .text = t });
        pos = if (nl) |x| x + 1 else data.len;
    }
    return lines.toOwnedSlice(gpa);
}

pub const ws = " \t";

pub fn isWs(c: u8) bool {
    return c == ' ' or c == '\t';
}

pub fn trimWs(s: []const u8) []const u8 {
    return std.mem.trim(u8, s, ws);
}

/// Empty, or only spaces and tabs.
pub fn isBlank(s: []const u8) bool {
    for (s) |c| if (!isWs(c)) return false;
    return true;
}

/// Number of leading spaces (0x20); tabs are never indentation.
pub fn indentOf(s: []const u8) usize {
    var i: usize = 0;
    while (i < s.len and s[i] == ' ') i += 1;
    return i;
}

/// `[a-z0-9_-]+`: page path segments, template names, partial names.
pub fn isName(s: []const u8) bool {
    if (s.len == 0) return false;
    for (s) |c| switch (c) {
        'a'...'z', '0'...'9', '_', '-' => {},
        else => return false,
    };
    return true;
}

/// A `key: value` entry (m1 entry syntax, shared by front matter and
/// site.conf). The value is trimmed of spaces and tabs.
pub const Entry = struct {
    key: []const u8,
    value: []const u8,
};

/// Returns the entry on this line, or null when the line is not an entry.
pub fn parseEntry(line: []const u8) ?Entry {
    const colon = std.mem.indexOfScalar(u8, line, ':') orelse return null;
    if (colon == 0) return null;
    const key = line[0..colon];
    for (key) |c| switch (c) {
        'a'...'z', 'A'...'Z', '0'...'9', '_', '-' => {},
        else => return null,
    };
    const rest = line[colon + 1 ..];
    if (rest.len > 0 and !isWs(rest[0])) return null;
    return .{ .key = key, .value = trimWs(rest) };
}

test parseEntry {
    try std.testing.expectEqualStrings("A b", parseEntry("title:\t A b \t").?.value);
    try std.testing.expectEqualStrings("", parseEntry("x:").?.value);
    try std.testing.expect(parseEntry(":x") == null);
    try std.testing.expect(parseEntry("a b: x") == null);
    try std.testing.expect(parseEntry("a:x") == null);
}

test firstInvalidUtf8 {
    try std.testing.expectEqual(@as(?usize, null), firstInvalidUtf8("caf\xc3\xa9 \xf0\x9f\x98\x80"));
    try std.testing.expectEqual(@as(?usize, 1), firstInvalidUtf8("a\xc0\xafb")); // overlong
    try std.testing.expectEqual(@as(?usize, 2), firstInvalidUtf8("ab\xed\xa0\x80")); // surrogate
    try std.testing.expectEqual(@as(?usize, 0), firstInvalidUtf8("\xf4\x90\x80\x80")); // > U+10FFFF
    try std.testing.expectEqual(@as(?usize, 1), firstInvalidUtf8("x\xe2\x82")); // truncated
    try std.testing.expectEqual(@as(?usize, 0), firstInvalidUtf8("\x80"));
}

test splitLines {
    const gpa = std.testing.allocator;
    const lines = try splitLines(gpa, "a\r\nb\rc\n\nd");
    defer gpa.free(lines);
    try std.testing.expectEqual(@as(usize, 4), lines.len);
    try std.testing.expectEqualStrings("a", lines[0].text);
    try std.testing.expectEqualStrings("b\rc", lines[1].text);
    try std.testing.expectEqual(@as(usize, 3), lines[1].start);
    try std.testing.expectEqualStrings("", lines[2].text);
    try std.testing.expectEqualStrings("d", lines[3].text);
}

/// FNV-1a 64 of `data` (spec/m3.md section 2).
pub fn fnv1a64(data: []const u8) u64 {
    var h: u64 = 0xcbf29ce484222325;
    for (data) |c| h = (h ^ c) *% 0x100000001b3;
    return h;
}

test fnv1a64 {
    try std.testing.expectEqual(@as(u64, 0xcbf29ce484222325), fnv1a64(""));
    try std.testing.expectEqual(@as(u64, 0xaf63dc4c8601ec8c), fnv1a64("a"));
    try std.testing.expectEqual(@as(u64, 0x85944171f73967e8), fnv1a64("foobar"));
}
