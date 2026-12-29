//! iconv -f FROM -t TO [FILE] (spec/full.md 5)

use crate::shared::{diag, opts, stream};

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

#[derive(Clone, Copy, PartialEq)]
enum Enc {
    Utf8,
    Ascii,
    Latin1,
    Utf16(bool),
    Utf32(bool),
}

fn encoding(name: &[u8]) -> Option<Enc> {
    Some(match name.to_ascii_uppercase().as_slice() {
        b"UTF-8" | b"UTF8" => Enc::Utf8,
        b"ASCII" | b"US-ASCII" => Enc::Ascii,
        b"LATIN1" | b"ISO-8859-1" | b"ISO8859-1" => Enc::Latin1,
        b"UTF-16LE" => Enc::Utf16(false),
        b"UTF-16BE" => Enc::Utf16(true),
        b"UTF-32LE" => Enc::Utf32(false),
        b"UTF-32BE" => Enc::Utf32(true),
        _ => return None,
    })
}

fn scalar(v: u32) -> Option<u32> {
    (v < 0xD800 || (0xE000..=0x10FFFF).contains(&v)).then_some(v)
}

fn decode_utf8(d: &[u8]) -> Option<Vec<u32>> {
    let mut out = Vec::with_capacity(d.len());
    let mut i = 0;
    while i < d.len() {
        let b = d[i];
        let (len, min, init) = match b {
            0x00..=0x7F => (1, 0, u32::from(b)),
            0xC2..=0xDF => (2, 0x80, u32::from(b & 0x1F)),
            0xE0..=0xEF => (3, 0x800, u32::from(b & 0x0F)),
            0xF0..=0xF4 => (4, 0x10000, u32::from(b & 0x07)),
            _ => return None,
        };
        let tail = d.get(i + 1..i + len)?;
        let mut v = init;
        for &t in tail {
            if t & 0xC0 != 0x80 {
                return None;
            }
            v = v << 6 | u32::from(t & 0x3F);
        }
        if v < min {
            return None;
        }
        out.push(scalar(v)?);
        i += len;
    }
    Some(out)
}

fn decode(enc: Enc, d: &[u8]) -> Option<Vec<u32>> {
    match enc {
        Enc::Utf8 => decode_utf8(d),
        Enc::Ascii => d.iter().map(|&b| (b < 0x80).then_some(u32::from(b))).collect(),
        Enc::Latin1 => Some(d.iter().map(|&b| u32::from(b)).collect()),
        Enc::Utf16(be) => {
            if !d.len().is_multiple_of(2) {
                return None;
            }
            let units: Vec<u32> = d
                .chunks(2)
                .map(|p| u32::from(if be { u16::from_be_bytes([p[0], p[1]]) } else { u16::from_le_bytes([p[0], p[1]]) }))
                .collect();
            let mut out = Vec::with_capacity(units.len());
            let mut i = 0;
            while i < units.len() {
                let u = units[i];
                if (0xD800..0xDC00).contains(&u) {
                    let lo = *units.get(i + 1).filter(|&&l| (0xDC00..0xE000).contains(&l))?;
                    out.push(0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00));
                    i += 2;
                } else {
                    out.push(scalar(u)?);
                    i += 1;
                }
            }
            Some(out)
        }
        Enc::Utf32(be) => {
            if !d.len().is_multiple_of(4) {
                return None;
            }
            d.chunks(4)
                .map(|p| {
                    let a = [p[0], p[1], p[2], p[3]];
                    scalar(if be { u32::from_be_bytes(a) } else { u32::from_le_bytes(a) })
                })
                .collect()
        }
    }
}

fn encode(enc: Enc, text: &[u32]) -> Option<Vec<u8>> {
    let mut out = Vec::with_capacity(text.len());
    for &c in text {
        match enc {
            Enc::Utf8 => {
                let ch = char::from_u32(c).expect("scalar value");
                out.extend_from_slice(ch.encode_utf8(&mut [0; 4]).as_bytes());
            }
            Enc::Ascii => out.push(u8::try_from(c).ok().filter(|&b| b < 0x80)?),
            Enc::Latin1 => out.push(u8::try_from(c).ok()?),
            Enc::Utf16(be) => {
                let ch = char::from_u32(c).expect("scalar value");
                for u in ch.encode_utf16(&mut [0; 2]) {
                    out.extend_from_slice(&if be { u.to_be_bytes() } else { u.to_le_bytes() });
                }
            }
            Enc::Utf32(be) => out.extend_from_slice(&if be { c.to_be_bytes() } else { c.to_le_bytes() }),
        }
    }
    Some(out)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"f:t:")?;
    let (Some(from), Some(to)) = (p.value(b'f'), p.value(b't')) else {
        return Err(diag::usage("missing option", b""));
    };
    let from_enc = encoding(from).ok_or_else(|| opts::invalid_argument(from))?;
    let to_enc = encoding(to).ok_or_else(|| opts::invalid_argument(to))?;
    let op = p.single_input()?;
    let data = stream::read_input(op)?;
    let text = decode(from_enc, &data).ok_or_else(|| diag::data_error(op))?;
    let Some(out) = encode(to_enc, &text) else {
        diag::error(&[op, &b": cannot convert"[..]].concat());
        return Err(2);
    };
    stream::out(&out);
    Ok(0)
}
