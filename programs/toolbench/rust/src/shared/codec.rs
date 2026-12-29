//! Base64 and base32 (RFC 4648 standard alphabets, `=` padding) and
//! hexadecimal encoding and decoding.

const B64: &[u8; 64] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
const B32: &[u8; 32] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";
const HEX: &[u8; 16] = b"0123456789abcdef";

pub fn base64_encode(data: &[u8]) -> Vec<u8> {
    let mut out = Vec::with_capacity(data.len().div_ceil(3) * 4);
    for group in data.chunks(3) {
        let v = group.iter().enumerate().fold(0u32, |v, (i, &b)| v | u32::from(b) << (16 - 8 * i));
        for i in 0..4 {
            out.push(if i <= group.len() { B64[(v >> (18 - 6 * i) & 63) as usize] } else { b'=' });
        }
    }
    out
}

fn b64_value(c: u8) -> Option<u32> {
    B64.iter().position(|&x| x == c).map(|i| i as u32)
}

/// Decodes text that is whole 4-character groups, with `=` only as the last
/// one or two characters; trailing bits are not checked. None if invalid.
pub fn base64_decode(text: &[u8]) -> Option<Vec<u8>> {
    if !text.len().is_multiple_of(4) {
        return None;
    }
    let pad = text.iter().rev().take(2).take_while(|&&c| c == b'=').count();
    let mut out = Vec::with_capacity(text.len() / 4 * 3);
    let groups = text.len() / 4;
    for (g, group) in text.chunks(4).enumerate() {
        let used = if g + 1 == groups { 4 - pad } else { 4 };
        let mut v = 0u32;
        for (i, &c) in group[..used].iter().enumerate() {
            v |= b64_value(c)? << (18 - 6 * i);
        }
        out.extend_from_slice(&v.to_be_bytes()[1..used]);
    }
    Some(out)
}

pub fn base32_encode(data: &[u8]) -> Vec<u8> {
    let mut out = Vec::with_capacity(data.len().div_ceil(5) * 8);
    for group in data.chunks(5) {
        let mut bytes = [0u8; 8];
        bytes[3..3 + group.len()].copy_from_slice(group);
        let v = u64::from_be_bytes(bytes);
        let used = [0, 2, 4, 5, 7, 8][group.len()];
        for i in 0..8 {
            out.push(if i < used { B32[(v >> (35 - 5 * i) & 31) as usize] } else { b'=' });
        }
    }
    out
}

/// Decodes whole 8-character groups; only the final group may be padded,
/// with 1, 3, 4 or 6 `=`. Trailing bits are not checked. None if invalid.
pub fn base32_decode(text: &[u8]) -> Option<Vec<u8>> {
    if !text.len().is_multiple_of(8) {
        return None;
    }
    let groups = text.len() / 8;
    let mut out = Vec::with_capacity(groups * 5);
    for (g, group) in text.chunks(8).enumerate() {
        let body_len = group.iter().rposition(|&c| c != b'=').map_or(0, |i| i + 1);
        let pad = 8 - body_len;
        if (pad != 0 && g + 1 != groups) || ![0, 1, 3, 4, 6].contains(&pad) {
            return None;
        }
        let mut v = 0u64;
        for (i, &c) in group[..body_len].iter().enumerate() {
            let d = B32.iter().position(|&x| x == c)? as u64;
            v |= d << (35 - 5 * i);
        }
        out.extend_from_slice(&v.to_be_bytes()[3..3 + body_len * 5 / 8]);
    }
    Some(out)
}

pub fn hex_encode(data: &[u8]) -> Vec<u8> {
    data.iter().flat_map(|&b| [HEX[usize::from(b >> 4)], HEX[usize::from(b & 15)]]).collect()
}

/// Decodes an even number of hex digits of either case; None if invalid.
pub fn hex_decode(text: &[u8]) -> Option<Vec<u8>> {
    if !text.len().is_multiple_of(2) {
        return None;
    }
    let digit = |c: u8| (c as char).to_digit(16).map(|d| d as u8);
    text.chunks(2).map(|p| Some(digit(p[0])? << 4 | digit(p[1])?)).collect()
}
