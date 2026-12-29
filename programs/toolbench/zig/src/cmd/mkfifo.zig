//! mkfifo [-m MODE] NAME... (spec/full.md section 2).
const diag = @import("../lib/diag.zig");
const fsx = @import("../lib/fsx.zig");
const opts = @import("../lib/opts.zig");

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var mode: ?fsx.Mode = null;
    while (o.next("m:") catch return 2) |_| {
        mode = fsx.parseMode(o.arg) orelse return diag.usage("invalid argument: ", o.arg);
    }
    const ops = o.operands();
    if (ops.len < 1) return diag.usageMsg("missing operand");
    var status: u8 = 0;
    for (ops) |n| {
        fsx.mkfifo(n, 0o666) catch |e| {
            diag.fileError(n, e);
            status = 2;
            continue;
        };
        if (mode) |m| fsx.chmod(n, m.apply(0o666, false)) catch |e| {
            diag.fileError(n, e);
            status = 2;
        };
    }
    return status;
}
