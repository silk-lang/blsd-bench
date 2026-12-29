//! tty [-s] (spec/full.md section 3).
const std = @import("std");
const linux = std.os.linux;
const diag = @import("../lib/diag.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var silent = false;
    while (o.next("s") catch return 2) |_| silent = true;
    const ops = o.operands();
    if (ops.len > 0) return diag.usage("extra operand: ", ops[0]);
    var term: linux.termios = undefined;
    if (linux.errno(linux.tcgetattr(0, &term)) != .SUCCESS) {
        if (!silent) stream.write("not a tty\n");
        return 1;
    }
    if (!silent) {
        var buf: [4096]u8 = undefined;
        const rc = linux.readlink("/proc/self/fd/0", &buf, buf.len);
        if (linux.errno(rc) != .SUCCESS) {
            diag.say("Input/output error");
            return 2;
        }
        stream.write(buf[0..rc]);
        stream.byte('\n');
    }
    return 0;
}
