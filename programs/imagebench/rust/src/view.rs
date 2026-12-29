//! The shared image-view API (spec/m2.md section 2): interleaved RGBA8,
//! `stride` bytes per row, the slice starting at the first pixel.

/// A read-only view. `data` holds at least `stride * (height - 1) + width * 4` bytes.
#[derive(Clone, Copy)]
pub struct View<'a> {
    pub data: &'a [u8],
    pub width: usize,
    pub height: usize,
    pub stride: usize,
}

impl<'a> View<'a> {
    /// The `width * 4` pixel bytes of row `y`.
    #[inline]
    pub fn row(&self, y: usize) -> &'a [u8] {
        let start = y * self.stride;
        &self.data[start..start + self.width * 4]
    }
}

/// A writable view with the same layout rules as `View`.
pub struct ViewMut<'a> {
    pub data: &'a mut [u8],
    pub width: usize,
    pub height: usize,
    pub stride: usize,
}

impl<'a> ViewMut<'a> {
    /// The `width * 4` pixel bytes of row `y`.
    #[inline]
    pub fn row_mut(&mut self, y: usize) -> &mut [u8] {
        let start = y * self.stride;
        &mut self.data[start..start + self.width * 4]
    }
}

/// One resize tap pair for an output coordinate (spec/m2.md).
#[derive(Clone, Copy, Default)]
pub struct AxisTap {
    pub i0: u32,
    pub i1: u32,
    pub w0: u32,
    pub w1: u32,
}
