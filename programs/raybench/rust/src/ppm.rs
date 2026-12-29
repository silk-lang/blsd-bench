//! Binary PPM (P6) encoding.

pub fn header(width: u32, height: u32) -> Vec<u8> {
    format!("P6\n{} {}\n255\n", width, height).into_bytes()
}

/// Full P6 file: header followed by the RGB payload.
pub fn encode(width: u32, height: u32, rgb: &[u8]) -> Vec<u8> {
    let mut out = header(width, height);
    out.reserve(rgb.len());
    out.extend_from_slice(rgb);
    out
}
