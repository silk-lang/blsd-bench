//! shuf [-n COUNT] [-s SEED] [-i LO-HI | FILE] (spec/full.md): Fisher–Yates
//! with SplitMix64.

use std::borrow::Cow;
use std::time::{SystemTime, UNIX_EPOCH};

use crate::shared::lines;
use crate::shared::numconv;
use crate::shared::opts;
use crate::shared::stream;

struct SplitMix64(u64);

impl SplitMix64 {
    fn next(&mut self) -> u64 {
        self.0 = self.0.wrapping_add(0x9E37_79B9_7F4A_7C15);
        let mut z = self.0;
        z = (z ^ (z >> 30)).wrapping_mul(0xBF58_476D_1CE4_E5B9);
        z = (z ^ (z >> 27)).wrapping_mul(0x94D0_49BB_1331_11EB);
        z ^ (z >> 31)
    }
}

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"n:s:i:")?;
    let count = p.value(b'n').map(|v| numconv::parse_count(v).ok_or_else(|| opts::invalid_number(v))).transpose()?;
    let seed = match p.value(b's') {
        Some(v) => numconv::parse_count(v).ok_or_else(|| opts::invalid_number(v))?,
        None => SystemTime::now().duration_since(UNIX_EPOCH).map_or(0, |d| d.as_nanos() as u64),
    };
    let data;
    let mut items: Vec<Cow<[u8]>> = match p.value(b'i') {
        Some(range) => {
            let ops = p.operands(0, 0)?;
            debug_assert!(ops.is_empty());
            let bounds = range.iter().position(|&b| b == b'-').and_then(|d| {
                let (lo, hi) = (numconv::parse_count(&range[..d])?, numconv::parse_count(&range[d + 1..])?);
                (lo <= hi).then_some((lo, hi))
            });
            let (lo, hi) = bounds.ok_or_else(|| opts::invalid_argument(range))?;
            (lo..=hi).map(|v| v.to_string().into_bytes().into()).collect()
        }
        None => {
            data = stream::read_input(p.single_input()?)?;
            lines::split(&data).map(|l| lines::content(l).into()).collect()
        }
    };
    let mut rng = SplitMix64(seed);
    for i in (1..items.len()).rev() {
        let j = (rng.next() % (i as u64 + 1)) as usize;
        items.swap(i, j);
    }
    let shown = count.map_or(items.len(), |c| items.len().min(usize::try_from(c).unwrap_or(usize::MAX)));
    for item in &items[..shown] {
        stream::out(item);
        stream::out_byte(b'\n');
    }
    Ok(0)
}
