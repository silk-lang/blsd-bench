//! Output escaping: HTML text/attributes, XML, JSON strings
//! (spec/m2.md sections 7 and 9).

const std = @import("std");

const Buf = std.ArrayList(u8);

/// Appends `s` with `&`, `<`, `>` and `"` escaped (text and attributes).
pub fn html(gpa: std.mem.Allocator, out: *Buf, s: []const u8) error{OutOfMemory}!void {
    try escaped(gpa, out, s, false);
}

/// The HTML rule plus `'` as `&apos;` (sitemap locations).
pub fn xml(gpa: std.mem.Allocator, out: *Buf, s: []const u8) error{OutOfMemory}!void {
    try escaped(gpa, out, s, true);
}

fn escaped(gpa: std.mem.Allocator, out: *Buf, s: []const u8, apos: bool) error{OutOfMemory}!void {
    var run: usize = 0;
    for (s, 0..) |c, i| {
        const rep: []const u8 = switch (c) {
            '&' => "&amp;",
            '<' => "&lt;",
            '>' => "&gt;",
            '"' => "&quot;",
            '\'' => if (apos) "&apos;" else continue,
            else => continue,
        };
        try out.appendSlice(gpa, s[run..i]);
        try out.appendSlice(gpa, rep);
        run = i + 1;
    }
    try out.appendSlice(gpa, s[run..]);
}

/// Appends `s` as a JSON string: `"` and `\` backslash-escaped, bytes
/// below 0x20 as `\u00xx`, everything else copied.
pub fn json(gpa: std.mem.Allocator, out: *Buf, s: []const u8) error{OutOfMemory}!void {
    try out.append(gpa, '"');
    var run: usize = 0;
    for (s, 0..) |c, i| {
        if (c != '"' and c != '\\' and c >= 0x20) continue;
        try out.appendSlice(gpa, s[run..i]);
        switch (c) {
            '"' => try out.appendSlice(gpa, "\\\""),
            '\\' => try out.appendSlice(gpa, "\\\\"),
            else => try out.print(gpa, "\\u{x:0>4}", .{c}),
        }
        run = i + 1;
    }
    try out.appendSlice(gpa, s[run..]);
    try out.append(gpa, '"');
}

test json {
    const gpa = std.testing.allocator;
    var out: Buf = .empty;
    defer out.deinit(gpa);
    try json(gpa, &out, "a\"\\\x01\x1f\xc3\xa9");
    try std.testing.expectEqualStrings("\"a\\\"\\\\\\u0001\\u001f\xc3\xa9\"", out.items);
    out.clearRetainingCapacity();
    try xml(gpa, &out, "a'&<\"");
    try std.testing.expectEqualStrings("a&apos;&amp;&lt;&quot;", out.items);
}
