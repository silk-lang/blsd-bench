//! cksum [FILE]... (spec/small.md): POSIX CRC and byte count.
const diag = @import("../lib/diag.zig");
const digest = @import("../lib/digest.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

var buf: [65536]u8 = undefined;

fn sum(op: []const u8) stream.SysError!digest.Cksum {
    const fd = try stream.openInput(op);
    defer stream.closeInput(fd);
    var ck = digest.Cksum{};
    while (true) {
        const got = try stream.read(fd, &buf);
        if (got == 0) return ck;
        ck.update(buf[0..got]);
    }
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    if (o.next("") catch return 2) |_| unreachable;
    const named = o.operands().len > 0;
    const ops: []const []const u8 = if (named) o.operands() else &.{"-"};
    var status: u8 = 0;
    for (ops) |op| {
        const ck = sum(op) catch |e| {
            diag.fileError(op, e);
            status = 2;
            continue;
        };
        stream.writeU64(ck.final());
        stream.byte(' ');
        stream.writeU64(ck.len);
        if (named) {
            stream.byte(' ');
            stream.write(op);
        }
        stream.byte('\n');
    }
    return status;
}
