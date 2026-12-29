//! site.conf (spec/m2.md section 2): `title` and `base_url` entries.

const std = @import("std");
const text = @import("text.zig");
const Diag = @import("diag.zig").Diag;

pub const path = "site.conf";

pub const Config = struct {
    title: []const u8,
    base_url: []const u8,
};

fn validBaseUrl(v: []const u8) bool {
    if (!std.mem.startsWith(u8, v, "http://") and !std.mem.startsWith(u8, v, "https://")) return false;
    if (!std.mem.endsWith(u8, v, "/")) return false;
    for (v) |c| if (c <= 0x20 or c == '"' or c == '<' or c == '>') return false;
    return true;
}

/// Parses site.conf. `data` must already be valid UTF-8; `lines` are its
/// lines. Values point into `data`.
pub fn parse(data: []const u8, lines: []const text.Line, d: *Diag) error{Failed}!Config {
    var title: ?[]const u8 = null;
    var base_url: ?[]const u8 = null;
    for (lines) |l| {
        if (text.isBlank(l.text)) continue;
        const e = text.parseEntry(l.text) orelse return d.fail(.config, path, l.start);
        if (std.mem.eql(u8, e.key, "title")) {
            if (title != null) return d.fail(.config, path, l.start);
            if (e.value.len == 0) return d.fail(.bad_value, path, l.start);
            title = e.value;
        } else if (std.mem.eql(u8, e.key, "base_url")) {
            if (base_url != null) return d.fail(.config, path, l.start);
            if (!validBaseUrl(e.value)) return d.fail(.bad_value, path, l.start);
            base_url = e.value;
        } else return d.fail(.config, path, l.start);
    }
    return .{
        .title = title orelse return d.fail(.config, path, data.len),
        .base_url = base_url orelse return d.fail(.config, path, data.len),
    };
}

test parse {
    const gpa = std.testing.allocator;
    var d: Diag = .{};
    const src = "title: T\n\nbase_url: https://x.org/\n";
    const lines = try text.splitLines(gpa, src);
    defer gpa.free(lines);
    const c = try parse(src, lines, &d);
    try std.testing.expectEqualStrings("https://x.org/", c.base_url);
    const bad = "title: T\nbase_url: https://x.org\n";
    const bl = try text.splitLines(gpa, bad);
    defer gpa.free(bl);
    try std.testing.expectError(error.Failed, parse(bad, bl, &d));
    try std.testing.expectEqual(@as(@import("diag.zig").Category, .bad_value), d.category);
}
