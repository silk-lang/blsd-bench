//! truncate -s [+|-]SIZE FILE... (spec/full.md section 2).
const diag = @import("../lib/diag.zig");
const fsx = @import("../lib/fsx.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var arg: ?[]const u8 = null;
    while (o.next("s:") catch return 2) |_| arg = o.arg;
    const a = arg orelse return diag.usageMsg("missing option");
    const sign: u8 = if (a.len > 0 and (a[0] == '+' or a[0] == '-')) a[0] else 0;
    const size = numconv.parseSize(a[@intFromBool(sign != 0)..]) orelse return diag.usage("invalid number: ", a);
    const ops = o.operands();
    if (ops.len < 1) return diag.usageMsg("missing operand");
    var status: u8 = 0;
    for (ops) |f| {
        const fd = fsx.open(f, .{ .ACCMODE = .WRONLY, .CREAT = true, .NONBLOCK = true }, 0o666) catch |e| {
            diag.fileError(f, e);
            status = 2;
            continue;
        };
        defer fsx.close(fd);
        const s = fsx.fstat(fd) catch |e| {
            diag.fileError(f, e);
            status = 2;
            continue;
        };
        const new = switch (sign) {
            '+' => s.size + size,
            '-' => if (s.size > size) s.size - size else 0,
            else => size,
        };
        fsx.ftruncate(fd, new) catch |e| {
            diag.fileError(f, e);
            status = 2;
        };
    }
    return status;
}
