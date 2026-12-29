//! touch [-c] [-d @EPOCH] FILE... (spec/full.md section 2).
const diag = @import("../lib/diag.zig");
const fsx = @import("../lib/fsx.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var no_create = false;
    var t: ?fsx.Time = null;
    while (o.next("cd:") catch return 2) |c| switch (c) {
        'c' => no_create = true,
        'd' => {
            const a = o.arg;
            const v = if (a.len > 0 and a[0] == '@') numconv.parseInt(a[1..]) else null;
            t = .{ .sec = v orelse return diag.usage("invalid number: ", a), .nsec = 0 };
        },
        else => unreachable,
    };
    const ops = o.operands();
    if (ops.len < 1) return diag.usageMsg("missing operand");
    var status: u8 = 0;
    for (ops) |f| {
        fsx.setTimes(f, t) catch |e| {
            if (e != error.NoEnt) {
                diag.fileError(f, e);
                status = 2;
                continue;
            }
            if (no_create) continue;
            const fd = fsx.open(f, .{ .ACCMODE = .WRONLY, .CREAT = true, .NONBLOCK = true }, 0o666) catch |e2| {
                diag.fileError(f, e2);
                status = 2;
                continue;
            };
            fsx.close(fd);
            fsx.setTimes(f, t) catch |e2| {
                diag.fileError(f, e2);
                status = 2;
            };
        };
    }
    return status;
}
