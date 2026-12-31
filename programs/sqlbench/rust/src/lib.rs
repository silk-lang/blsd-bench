//! Rust implementation of sqlbench (spec/m2.md, spec/m3.md and spec/m4.md).

pub mod btree;
pub mod check;
pub mod csv;
pub mod exec;
pub mod format;
pub mod hash;
pub mod lexer;
pub mod pager;
pub mod parser;
pub mod plan;
pub mod trace;

use std::fmt;

/// A failure with the spec's exit code: 1 for query errors, 2 otherwise.
#[derive(Debug)]
pub struct Error {
    pub code: i32,
    pub msg: String,
}

impl fmt::Display for Error {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(&self.msg)
    }
}

pub fn fail(code: i32, msg: String) -> Error {
    Error { code, msg }
}

pub type Result<T> = std::result::Result<T, Error>;
