//! tee [-a] [FILE]... (spec/small.md)
const diag = @import("../lib/diag.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

var buf: [65536]u8 = undefined;

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var append = false;
    while (o.next("a") catch return 2) |_| append = true;
    const ops = o.operands();
    const fds = diag.gpa.alloc(stream.Fd, ops.len) catch diag.oom();
    var n: usize = 0;
    var status: u8 = 0;
    for (ops) |op| {
        fds[n] = stream.openOutput(op, append) catch |e| {
            diag.fileError(op, e);
            status = 2;
            continue;
        };
        n += 1;
    }
    defer for (fds[0..n]) |fd| stream.closeInput(fd);
    while (true) {
        const got = stream.read(0, &buf) catch |e| {
            diag.fileError("-", e);
            return 2;
        };
        if (got == 0) break;
        stream.write(buf[0..got]);
        stream.flush();
        // A failing FILE does not stop the copy to stdout and the others.
        for (fds[0..n]) |fd| stream.writeFd(fd, buf[0..got]) catch {};
    }
    return status;
}
