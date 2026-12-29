//! uuencode [FILE] NAME (spec/full.md 5)

use std::io::Read;

use crate::shared::{diag, fsx, opts, stream};

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn uu_char(v: u8) -> u8 {
    if v == 0 {
        b'`'
    } else {
        0x20 + v
    }
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"")?;
    let ops = p.operands(1, 2)?;
    let (mode, data, name) = if ops.len() == 2 && ops[0] != b"-" {
        let src = &ops[0];
        match open_and_read(src) {
            Ok((mode, data)) => (mode, data, &ops[1]),
            Err(e) => {
                diag::file_error(src, &e);
                return Err(2);
            }
        }
    } else {
        (0o644, stream::read_input(b"-")?, &ops[ops.len() - 1])
    };
    let mut out = format!("begin {mode:o} ").into_bytes();
    out.extend_from_slice(name);
    out.push(b'\n');
    for chunk in data.chunks(45) {
        out.push(0x20 + chunk.len() as u8);
        for g in chunk.chunks(3) {
            let (a, b, c) = (g[0], g.get(1).copied().unwrap_or(0), g.get(2).copied().unwrap_or(0));
            for v in [a >> 2, (a & 3) << 4 | b >> 4, (b & 15) << 2 | c >> 6, c & 63] {
                out.push(uu_char(v));
            }
        }
        out.push(b'\n');
    }
    out.extend_from_slice(b"`\nend\n");
    stream::out(&out);
    Ok(0)
}

fn open_and_read(src: &[u8]) -> std::io::Result<(u32, Vec<u8>)> {
    use std::os::unix::ffi::OsStrExt;
    let mut f = std::fs::File::open(std::ffi::OsStr::from_bytes(src))?;
    let mode = f.metadata().map(|m| fsx::mode_bits(&m) & 0o777)?;
    let mut data = Vec::new();
    f.read_to_end(&mut data)?;
    Ok((mode, data))
}
