//! crc32 [FILE]... (spec/full.md section 4): zlib's CRC-32.
const diag = @import("../lib/diag.zig");
const digest = @import("../lib/digest.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

var buf: [65536]u8 = undefined;

fn crcOf(op: []const u8) stream.SysError!u32 {
    const fd = try stream.openInput(op);
    defer stream.closeInput(fd);
    var c = digest.Crc32{};
    while (true) {
        const got = try stream.read(fd, &buf);
        if (got == 0) return c.final();
        c.update(buf[0..got]);
    }
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    if (o.next("") catch return 2) |_| unreachable;
    const ops: []const []const u8 = if (o.operands().len > 0) o.operands() else &.{"-"};
    var status: u8 = 0;
    for (ops) |op| {
        const v = crcOf(op) catch |e| {
            diag.fileError(op, e);
            status = 2;
            continue;
        };
        const digits = "0123456789abcdef";
        var hex: [8]u8 = undefined;
        for (0..8) |i| hex[i] = digits[(v >> @intCast(28 - 4 * i)) & 15];
        stream.write(&hex);
        stream.write("  ");
        stream.write(op);
        stream.byte('\n');
    }
    return status;
}
