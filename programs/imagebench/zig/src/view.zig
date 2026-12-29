//! The shared image-view API (C: include/imgb.h): interleaved RGBA8 pixels
//! inside a byte slice, `stride` bytes per row (stride >= 4 * width; with
//! --test-layout rows carry padding).

pub const max_dim: u32 = 16384;
pub const max_area: u64 = 64000000;

/// Read-only view.
pub const View = struct {
    data: []const u8,
    width: u32,
    height: u32,
    stride: usize,

    /// The 4 * width pixel bytes of row `y` (padding excluded).
    pub fn row(v: View, y: usize) []const u8 {
        const start = y * v.stride;
        return v.data[start .. start + @as(usize, v.width) * 4];
    }
};

/// Writable view.
pub const MutView = struct {
    data: []u8,
    width: u32,
    height: u32,
    stride: usize,

    pub fn row(v: MutView, y: usize) []u8 {
        const start = y * v.stride;
        return v.data[start .. start + @as(usize, v.width) * 4];
    }

    pub fn view(v: MutView) View {
        return .{ .data = v.data, .width = v.width, .height = v.height, .stride = v.stride };
    }
};

/// One resize tap pair for an output coordinate (spec/m2.md).
pub const AxisTap = struct {
    i0: u32,
    i1: u32,
    w0: u32,
    w1: u32,
};
