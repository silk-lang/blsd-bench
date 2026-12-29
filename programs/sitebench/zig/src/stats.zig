//! Work counters (spec/m3.md section 6).

const std = @import("std");

pub const Stats = struct {
    files_discovered: u64 = 0,
    bytes_read: u64 = 0,
    pages_parsed: u64 = 0,
    pages_rendered: u64 = 0,
    outputs_written: u64 = 0,
    outputs_deleted: u64 = 0,
    links_resolved: u64 = 0,
    index_terms: u64 = 0,
    terms_changed: u64 = 0,
    cache_used: u64 = 0,
    cache_bytes: u64 = 0,

    /// Counts one input file of `len` bytes read.
    pub fn read(s: *Stats, len: usize) void {
        s.files_discovered += 1;
        s.bytes_read += len;
    }

    /// The `--stats` file contents: `name value` lines in field order.
    pub fn format(s: Stats, gpa: std.mem.Allocator) error{OutOfMemory}![]u8 {
        var out: std.ArrayList(u8) = .empty;
        errdefer out.deinit(gpa);
        inline for (@typeInfo(Stats).@"struct".field_names) |name| {
            try out.print(gpa, "{s} {d}\n", .{ name, @field(s, name) });
        }
        return out.toOwnedSlice(gpa);
    }
};

test "format" {
    const gpa = std.testing.allocator;
    var s: Stats = .{};
    s.read(10);
    const t = try s.format(gpa);
    defer gpa.free(t);
    try std.testing.expect(std.mem.startsWith(u8, t, "files_discovered 1\nbytes_read 10\npages_parsed 0\n"));
}
