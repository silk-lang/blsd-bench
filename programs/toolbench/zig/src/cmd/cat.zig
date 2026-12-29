//! cat [FILE]... (spec/m1.md)
const diag = @import("../lib/diag.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

var buf: [65536]u8 = undefined;

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    if (o.next("") catch return 2) |_| unreachable;
    const ops: []const []const u8 = if (o.operands().len > 0) o.operands() else &.{"-"};
    var status: u8 = 0;
    for (ops) |op| {
        const fd = stream.openInput(op) catch |e| {
            diag.fileError(op, e);
            status = 2;
            continue;
        };
        defer stream.closeInput(fd);
        while (true) {
            const got = stream.read(fd, &buf) catch |e| {
                diag.fileError(op, e);
                status = 2;
                break;
            };
            if (got == 0) break;
            stream.write(buf[0..got]);
        }
    }
    return status;
}
