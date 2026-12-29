//! pwd (spec/full.md section 2): the physical current directory.
const std = @import("std");
const diag = @import("../lib/diag.zig");
const fsx = @import("../lib/fsx.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    if (o.next("") catch return 2) |_| unreachable;
    const ops = o.operands();
    if (ops.len > 0) return diag.usage("extra operand: ", ops[0]);
    var cwd: std.ArrayList(u8) = .empty;
    defer cwd.deinit(diag.gpa);
    fsx.getcwd(&cwd) catch |e| {
        diag.say(diag.reason(e));
        return 2;
    };
    stream.write(cwd.items);
    stream.byte('\n');
    return 0;
}
