//! Zig implementation of sqlbench (spec/m1.md, spec/m2.md, spec/m3.md, spec/format.md).

pub const btree = @import("btree.zig");
pub const check = @import("check.zig");
pub const csv = @import("csv.zig");
pub const exec = @import("exec.zig");
pub const format = @import("format.zig");
pub const lexer = @import("lexer.zig");
pub const pager = @import("pager.zig");
pub const parser = @import("parser.zig");
pub const plan = @import("plan.zig");
pub const trace = @import("trace.zig");
pub const txn = @import("txn.zig");

const std = @import("std");

/// Zig errors carry no payload, so the failing function fills a Diag with the
/// spec's exit code (1 query, 2 other) and message, then returns error.Failed.
pub const Diag = struct {
    code: u8 = 0,
    buf: [256]u8 = undefined,
    len: usize = 0,

    pub fn fail(d: *Diag, code: u8, comptime fmt: []const u8, args: anytype) error{Failed} {
        d.code = code;
        const s = std.fmt.bufPrint(&d.buf, fmt, args) catch d.buf[0..];
        d.len = s.len;
        return error.Failed;
    }

    pub fn msg(d: *const Diag) []const u8 {
        return d.buf[0..d.len];
    }
};

pub const Error = error{ Failed, OutOfMemory };
