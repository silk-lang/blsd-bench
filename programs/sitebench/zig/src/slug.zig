//! Heading slugs (spec/m1.md section 3, Slugs; spec/m2.md section 6: LF
//! counts as space). Uniqueness suffixes are added in page.zig.

const std = @import("std");

/// Appends the slug of `s` (a heading's plain text) to `out`.
pub fn append(gpa: std.mem.Allocator, out: *std.ArrayList(u8), s: []const u8) error{OutOfMemory}!void {
    const start = out.items.len;
    for (s) |c| {
        const o: u8 = switch (c) {
            'A'...'Z' => c + 32,
            'a'...'z', '0'...'9', '_' => c,
            '-', ' ', '\t', '\n' => '-',
            0x80...0xFF => c,
            else => continue,
        };
        if (o == '-') {
            // Collapse runs and drop a leading dash as we go.
            if (out.items.len == start or out.items[out.items.len - 1] == '-') continue;
        }
        try out.append(gpa, o);
    }
    if (out.items.len > start and out.items[out.items.len - 1] == '-') out.items.len -= 1;
    if (out.items.len == start) try out.appendSlice(gpa, "section");
}

fn check(want: []const u8, in: []const u8) !void {
    const gpa = std.testing.allocator;
    var out: std.ArrayList(u8) = .empty;
    defer out.deinit(gpa);
    try append(gpa, &out, in);
    try std.testing.expectEqualStrings(want, out.items);
}

test append {
    try check("hello-world", "Hello, World!");
    try check("a-b", " -a -!- b- ");
    try check("section", "?!");
    try check("a-b", "a\nb");
    try check("caf\xc3\xa9_1", "Caf\xc3\xa9_1");
}
