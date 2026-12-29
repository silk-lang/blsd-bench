//! od [-A RADIX] [-t TYPE] [FILE] (spec/standard.md): octal and other dumps.

use std::fmt::Write;

use crate::shared::opts;
use crate::shared::stream;

#[derive(Clone, Copy)]
enum Radix {
    Octal,
    Decimal,
    Hex,
    None,
}

#[derive(Clone, Copy)]
enum Type {
    O1,
    X1,
    U1,
    D1,
    C,
    O2,
    X2,
    U2,
}

fn address(radix: Radix, offset: u64, out: &mut String) {
    let _ = match radix {
        Radix::Octal => write!(out, "{offset:07o}"),
        Radix::Decimal => write!(out, "{offset:07}"),
        Radix::Hex => write!(out, "{offset:06x}"),
        Radix::None => Ok(()),
    };
}

fn field(t: Type, v: u16, out: &mut String) {
    let _ = match t {
        Type::O1 => write!(out, " {v:03o}"),
        Type::O2 => write!(out, " {v:06o}"),
        Type::X1 => write!(out, " {v:02x}"),
        Type::X2 => write!(out, " {v:04x}"),
        Type::U1 => write!(out, " {v:3}"),
        Type::U2 => write!(out, " {v:5}"),
        Type::D1 => write!(out, " {:4}", v as u8 as i8),
        Type::C => match v as u8 {
            0 => write!(out, "  \\0"),
            7 => write!(out, "  \\a"),
            8 => write!(out, "  \\b"),
            9 => write!(out, "  \\t"),
            10 => write!(out, "  \\n"),
            11 => write!(out, "  \\v"),
            12 => write!(out, "  \\f"),
            13 => write!(out, "  \\r"),
            b @ 0x20..=0x7e => write!(out, "   {}", b as char),
            b => write!(out, " {b:03o}"),
        },
    };
}

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"A:t:")?;
    let radix = match p.value(b'A').unwrap_or(b"o") {
        b"o" => Radix::Octal,
        b"d" => Radix::Decimal,
        b"x" => Radix::Hex,
        b"n" => Radix::None,
        v => return Err(opts::invalid_argument(v)),
    };
    let t = match p.value(b't').unwrap_or(b"o2") {
        b"o1" => Type::O1,
        b"x1" => Type::X1,
        b"u1" => Type::U1,
        b"d1" => Type::D1,
        b"c" => Type::C,
        b"o2" => Type::O2,
        b"x2" => Type::X2,
        b"u2" => Type::U2,
        v => return Err(opts::invalid_argument(v)),
    };
    let wide = matches!(t, Type::O2 | Type::X2 | Type::U2);
    let op = p.single_input()?;
    let mut input = stream::open_input(op)?;
    let mut text = String::new();
    let mut render = |offset: u64, bytes: &[u8]| {
        text.clear();
        address(radix, offset, &mut text);
        if wide {
            for pair in bytes.chunks(2) {
                field(t, u16::from_le_bytes([pair[0], pair.get(1).copied().unwrap_or(0)]), &mut text);
            }
        } else {
            bytes.iter().for_each(|&b| field(t, u16::from(b), &mut text));
        }
        text.push('\n');
        stream::out(text.as_bytes());
    };
    let mut dump = stream::Dump::default();
    stream::each_chunk(&mut input, op, |chunk| dump.feed(chunk, &mut render))?;
    let total = dump.finish(&mut render);
    if !matches!(radix, Radix::None) {
        let mut end = String::new();
        address(radix, total, &mut end);
        end.push('\n');
        stream::out(end.as_bytes());
    }
    Ok(0)
}
