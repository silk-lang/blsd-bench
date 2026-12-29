//! env [-i] [-u NAME]... [NAME=VALUE]... (spec/standard.md): print the
//! resulting environment, sorted; no command is run.

use std::collections::BTreeMap;
use std::os::unix::ffi::OsStringExt;

use crate::shared::opts;
use crate::shared::stream;

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"iu:")?;
    let mut env: BTreeMap<Vec<u8>, Vec<u8>> = BTreeMap::new();
    if !p.has(b'i') {
        env.extend(std::env::vars_os().map(|(k, v)| (k.into_vec(), v.into_vec())));
    }
    for (_, name) in p.values() {
        env.remove(name);
    }
    for op in p.operands(0, usize::MAX)? {
        match op.iter().position(|&b| b == b'=') {
            Some(i) if i > 0 => env.insert(op[..i].to_vec(), op[i + 1..].to_vec()),
            _ => return Err(opts::invalid_argument(op)),
        };
    }
    for (name, value) in &env {
        stream::out(&[name, &b"="[..], value].concat());
        stream::out_byte(b'\n');
    }
    Ok(0)
}
