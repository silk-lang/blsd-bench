//! stat [-L] [-c FORMAT] PATH... (spec/standard.md)
const diag = @import("../lib/diag.zig");
const fsx = @import("../lib/fsx.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var follow = false;
    var format: []const u8 = "%n %F %a %s";
    while (o.next("Lc:") catch return 2) |c| switch (c) {
        'L' => follow = true,
        'c' => format = o.arg,
        else => unreachable,
    };
    const ops = o.operands();
    if (ops.len < 1) return diag.usageMsg("missing operand");
    var status: u8 = 0;
    for (ops) |op| {
        const s = (if (follow) fsx.stat(op) else fsx.lstat(op)) catch |e| {
            diag.fileError(op, e);
            status = 2;
            continue;
        };
        var i: usize = 0;
        while (i < format.len) : (i += 1) {
            const c = format[i];
            if (c != '%' or i + 1 == format.len) {
                stream.byte(c);
                continue;
            }
            i += 1;
            switch (format[i]) {
                'n' => stream.write(op),
                'F' => stream.write(s.typeName()),
                's' => stream.writeU64(s.size),
                'a' => {
                    var buf: [64]u8 = undefined;
                    stream.write(numconv.formatBase(s.mode & 0o7777, 8, false, &buf));
                },
                'A' => stream.write(&s.modeString()),
                'Y' => {
                    var buf: [21]u8 = undefined;
                    stream.write(numconv.formatI64(s.mtime, &buf));
                },
                'h' => stream.writeU64(s.nlink),
                '%' => stream.byte('%'),
                else => |d| {
                    stream.byte('%');
                    stream.byte(d);
                },
            }
        }
        stream.byte('\n');
    }
    return status;
}
