//! pathchk [-p] PATH... (spec/full.md section 7): lexical checks.
const std = @import("std");
const diag = @import("../lib/diag.zig");
const opts = @import("../lib/opts.zig");

fn portable(c: u8) bool {
    return std.ascii.isAlphanumeric(c) or c == '.' or c == '_' or c == '-' or c == '/';
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var posix = false;
    while (o.next("p") catch return 2) |_| posix = true;
    const ops = o.operands();
    if (ops.len < 1) return diag.usageMsg("missing operand");
    const name_max: usize = if (posix) 255 else 4095;
    const comp_max: usize = if (posix) 14 else 255;
    var status: u8 = 0;
    for (ops) |p| {
        const msg: []const u8 = blk: {
            if (p.len == 0) {
                diag.say("empty file name");
                break :blk "";
            }
            if (p.len > name_max) break :blk "name too long";
            var it = std.mem.splitScalar(u8, p, '/');
            while (it.next()) |c| if (c.len > comp_max) break :blk "component too long";
            if (posix) for (p) |c| if (!portable(c)) break :blk "nonportable character";
            continue;
        };
        if (msg.len > 0) diag.fileMsg(p, msg);
        status = 1;
    }
    return status;
}
