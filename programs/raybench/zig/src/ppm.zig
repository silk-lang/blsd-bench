//! Binary PPM (P6) image buffer: header followed by the RGB payload.

const std = @import("std");

pub const Image = struct {
    /// Header plus payload, ready to write.
    bytes: []u8,
    /// Offset of the payload inside `bytes`.
    header_len: usize,

    pub fn pixels(self: Image) []u8 {
        return self.bytes[self.header_len..];
    }

    pub fn deinit(self: Image, gpa: std.mem.Allocator) void {
        gpa.free(self.bytes);
    }
};

/// Allocates `P6\n<w> <h>\n255\n` followed by w*h*3 zero bytes.
pub fn alloc(gpa: std.mem.Allocator, width: u32, height: u32) !Image {
    var hdr: [64]u8 = undefined;
    const h = std.fmt.bufPrint(&hdr, "P6\n{d} {d}\n255\n", .{ width, height }) catch unreachable;
    const n = @as(usize, width) * height * 3;
    const bytes = try gpa.alloc(u8, h.len + n);
    @memcpy(bytes[0..h.len], h);
    @memset(bytes[h.len..], 0);
    return .{ .bytes = bytes, .header_len = h.len };
}
