//! Base64 and base32 (RFC 4648 standard alphabets, `=` padding) and
//! hexadecimal encoding and decoding.

const B64: &[u8; 64] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
const B32: &[u8; 32] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";
const HEX: &[u8; 16] = b"0123456789abcdef";

/// The value of every byte as a digit of alphabet; NO_DIGIT for the others.
const fn values(alphabet: &[u8]) -> [u8; 256] {
    let mut table = [NO_DIGIT; 256];
    let mut i = 0;
    while i < alphabet.len() {
        table[alphabet[i] as usize] = i as u8;
        i += 1;
    }
    table
}

const NO_DIGIT: u8 = 0x80;
static B64_VALUES: [u8; 256] = values(B64);
static B32_VALUES: [u8; 256] = values(B32);

pub fn base64_encode(data: &[u8]) -> Vec<u8> {
    let digits = |&[a, b, c]: &[u8; 3]| {
        let v = u32::from_be_bytes([0, a, b, c]);
        [18, 12, 6, 0].map(|shift| B64[(v >> shift & 63) as usize])
    };
    let mut out = Vec::with_capacity(data.len().div_ceil(3) * 4);
    let (groups, rest) = data.as_chunks();
    out.extend(groups.iter().flat_map(digits));
    if !rest.is_empty() {
        let mut last = [0; 3];
        last[..rest.len()].copy_from_slice(rest);
        out.extend_from_slice(&digits(&last)[..=rest.len()]);
        out.resize(out.len().next_multiple_of(4), b'=');
    }
    out
}

/// The bytes of a group of four digits; None if one is no digit.
fn base64_group(digits: &[u8; 4]) -> Option<[u8; 3]> {
    let values = digits.map(|c| B64_VALUES[usize::from(c)]);
    let v = values.iter().fold(0, |v, &d| v << 6 | u32::from(d));
    let [_, a, b, c] = v.to_be_bytes();
    values.iter().all(|&d| d != NO_DIGIT).then_some([a, b, c])
}

/// Decodes text that is whole 4-character groups, with `=` only as the last
/// one or two characters; trailing bits are not checked. None if invalid.
pub fn base64_decode(text: &[u8]) -> Option<Vec<u8>> {
    if !text.len().is_multiple_of(4) {
        return None;
    }
    let pad = text.iter().rev().take(2).take_while(|&&c| c == b'=').count();
    let mut out = Vec::with_capacity(text.len() / 4 * 3);
    let (groups, _) = text.as_chunks();
    let Some((last, whole)) = groups.split_last() else { return Some(out) };
    for group in whole {
        out.extend_from_slice(&base64_group(group)?);
    }
    let mut last = *last;
    last[4 - pad..].fill(B64[0]);
    out.extend_from_slice(&base64_group(&last)?[..3 - pad]);
    Some(out)
}

pub fn base32_encode(data: &[u8]) -> Vec<u8> {
    let digits = |&[a, b, c, d, e]: &[u8; 5]| {
        let v = u64::from_be_bytes([0, 0, 0, a, b, c, d, e]);
        [35, 30, 25, 20, 15, 10, 5, 0].map(|shift| B32[(v >> shift & 31) as usize])
    };
    let mut out = Vec::with_capacity(data.len().div_ceil(5) * 8);
    let (groups, rest) = data.as_chunks();
    out.extend(groups.iter().flat_map(digits));
    if !rest.is_empty() {
        let mut last = [0; 5];
        last[..rest.len()].copy_from_slice(rest);
        out.extend_from_slice(&digits(&last)[..(rest.len() * 8).div_ceil(5)]);
        out.resize(out.len().next_multiple_of(8), b'=');
    }
    out
}

/// The bytes of a group of eight digits; None if one is no digit.
fn base32_group(digits: &[u8; 8]) -> Option<[u8; 5]> {
    let values = digits.map(|c| B32_VALUES[usize::from(c)]);
    let v = values.iter().fold(0, |v, &d| v << 5 | u64::from(d));
    let [_, _, _, a, b, c, d, e] = v.to_be_bytes();
    values.iter().all(|&d| d != NO_DIGIT).then_some([a, b, c, d, e])
}

/// Decodes whole 8-character groups; only the final group may be padded,
/// with 1, 3, 4 or 6 `=`. Trailing bits are not checked. None if invalid.
pub fn base32_decode(text: &[u8]) -> Option<Vec<u8>> {
    if !text.len().is_multiple_of(8) {
        return None;
    }
    let mut out = Vec::with_capacity(text.len() / 8 * 5);
    let (groups, _) = text.as_chunks();
    let Some((last, whole)) = groups.split_last() else { return Some(out) };
    for group in whole {
        out.extend_from_slice(&base32_group(group)?);
    }
    let pad = last.iter().rev().take_while(|&&c| c == b'=').count();
    if ![0, 1, 3, 4, 6].contains(&pad) {
        return None;
    }
    let mut last = *last;
    last[8 - pad..].fill(B32[0]);
    out.extend_from_slice(&base32_group(&last)?[..(8 - pad) * 5 / 8]);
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
