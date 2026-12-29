//! expand [-t N] [FILE] (spec/small.md): tabs to spaces.
const diag = @import("../lib/diag.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

var buf: [65536]u8 = undefined;

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var tab_arg: ?[]const u8 = null;
    while (o.next("t:") catch return 2) |_| tab_arg = o.arg;
    var n: u64 = 8;
    if (tab_arg) |a| n = numconv.parsePositive(a) orelse return diag.usage("invalid number: ", a);
    const ops = o.operands();
    if (ops.len > 1) return diag.usage("extra operand: ", ops[1]);
    const op = if (ops.len > 0) ops[0] else "-";
    const fd = stream.openInput(op) catch |e| {
        diag.fileError(op, e);
        return 2;
    };
    defer stream.closeInput(fd);
    var col: u64 = 0;
    while (true) {
        const got = stream.read(fd, &buf) catch |e| {
            diag.fileError(op, e);
            return 2;
        };
        if (got == 0) break;
        var start: usize = 0;
        for (buf[0..got], 0..) |b, i| {
            switch (b) {
                '\t' => {
                    stream.write(buf[start..i]);
                    start = i + 1;
                    const k = n - col % n;
                    stream.spaces(k);
                    col += k;
                },
                '\n' => col = 0,
                else => col += 1,
            }
        }
        stream.write(buf[start..got]);
    }
    return 0;
}
