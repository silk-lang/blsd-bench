//! toolb dispatcher (spec/m1.md 1.2): multi-call or argv[0] name.

use std::os::unix::ffi::OsStringExt;
use std::process;

mod registry;
// Libraries are shared across every selection; a subset build may leave
// some of their functions unused.
#[allow(dead_code)]
mod shared;

use shared::{diag, stream};

/// One enabled command; the table is generated from spec/commands.json.
pub struct Command {
    pub name: &'static str,
    pub help: &'static str,
    pub main: fn(&[Vec<u8>]) -> i32,
}

extern "C" {
    fn signal(sig: i32, handler: usize) -> usize;
}

fn find(name: &[u8]) -> Option<&'static Command> {
    let cmds = registry::COMMANDS;
    cmds.binary_search_by(|c| c.name.as_bytes().cmp(name)).ok().map(|i| &cmds[i])
}

fn usage() -> i32 {
    diag::plain(b"usage: toolb NAME [ARG]...");
    2
}

fn not_found(name: &[u8]) -> i32 {
    diag::set_command(name);
    diag::error(b"command not found");
    127
}

fn run(c: &Command, args: &[Vec<u8>]) -> i32 {
    diag::set_command(c.name.as_bytes());
    let status = (c.main)(args);
    stream::flush();
    status
}

fn dispatch(argv: &[Vec<u8>]) -> i32 {
    let arg0: &[u8] = argv.first().map_or(b"toolb", |a| a);
    let prog = arg0.rsplit(|&b| b == b'/').next().unwrap_or(arg0);
    if prog != b"toolb" {
        return find(prog).map_or_else(|| not_found(prog), |c| run(c, argv));
    }
    let Some(a) = argv.get(1) else { return usage() };
    match a.as_slice() {
        b"--list" => {
            if argv.len() != 2 {
                return usage();
            }
            for c in registry::COMMANDS {
                stream::out(c.name.as_bytes());
                stream::out_byte(b'\n');
            }
            stream::flush();
            0
        }
        b"--help" => {
            if argv.len() != 3 {
                return usage();
            }
            let Some(c) = find(&argv[2]) else { return not_found(&argv[2]) };
            stream::out(c.help.as_bytes());
            stream::flush();
            0
        }
        [b'-', ..] => usage(),
        name => find(name).map_or_else(|| not_found(name), |c| run(c, &argv[1..])),
    }
}

fn main() {
    // Rust ignores SIGPIPE by default; restore SIG_DFL so a broken pipe
    // terminates the process like the C port (spec/m1.md 1.4).
    unsafe {
        signal(13, 0);
    }
    let argv: Vec<Vec<u8>> = std::env::args_os().map(OsStringExt::into_vec).collect();
    process::exit(dispatch(&argv));
}
