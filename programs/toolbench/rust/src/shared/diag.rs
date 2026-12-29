//! Diagnostics (spec/m1.md 1.4). Every line is "toolb: " + text + LF,
//! written to stderr with a single write.

use std::io::{self, ErrorKind, Write};
use std::sync::Mutex;

static COMMAND: Mutex<Vec<u8>> = Mutex::new(Vec::new());

pub fn set_command(name: &[u8]) {
    let mut c = COMMAND.lock().unwrap_or_else(|e| e.into_inner());
    c.clear();
    c.extend_from_slice(name);
}

fn emit(parts: &[&[u8]]) {
    let mut line = b"toolb: ".to_vec();
    for p in parts {
        line.extend_from_slice(p);
    }
    line.push(b'\n');
    let _ = io::stderr().write_all(&line);
}

/// "toolb: " + text
pub fn plain(text: &[u8]) {
    emit(&[text]);
}

/// "toolb: CMD: " + text
pub fn error(text: &[u8]) {
    let cmd = COMMAND.lock().unwrap_or_else(|e| e.into_inner());
    emit(&[&cmd, b": ", text]);
}

/// "toolb: CMD: " + what + arg; returns the usage exit status 2.
pub fn usage(what: &str, arg: &[u8]) -> i32 {
    let cmd = COMMAND.lock().unwrap_or_else(|e| e.into_inner());
    emit(&[&cmd, b": ", what.as_bytes(), arg]);
    2
}

/// "toolb: CMD: OPERAND: REASON".
pub fn file_error(operand: &[u8], err: &io::Error) {
    let cmd = COMMAND.lock().unwrap_or_else(|e| e.into_inner());
    emit(&[&cmd, b": ", operand, b": ", reason(err).as_bytes()]);
}

/// A data error: "toolb: CMD: OPERAND: invalid input"; returns 2.
pub fn data_error(operand: &[u8]) -> i32 {
    let cmd = COMMAND.lock().unwrap_or_else(|e| e.into_inner());
    emit(&[&cmd, b": ", operand, b": invalid input"]);
    2
}

/// The fixed REASON text for an I/O error.
pub fn reason(err: &io::Error) -> &'static str {
    match err.kind() {
        ErrorKind::NotFound => "No such file or directory",
        ErrorKind::NotADirectory => "Not a directory",
        ErrorKind::IsADirectory => "Is a directory",
        ErrorKind::PermissionDenied => "Permission denied",
        ErrorKind::AlreadyExists => "File exists",
        ErrorKind::DirectoryNotEmpty => "Directory not empty",
        _ => "Input/output error",
    }
}
