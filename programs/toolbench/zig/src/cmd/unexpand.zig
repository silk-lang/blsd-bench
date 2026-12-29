//! unexpand [-a] [-t N] [FILE] (spec/small.md): blanks to tabs.
const diag = @import("../lib/diag.zig");
const lines = @import("../lib/lines.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

fn isBlank(b: u8) bool {
    return b == ' ' or b == '\t';
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var all_runs = false;
    var tab_arg: ?[]const u8 = null;
    while (o.next("at:") catch return 2) |c| switch (c) {
        'a' => all_runs = true,
        't' => tab_arg = o.arg,
        else => unreachable,
    };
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
    var r = lines.Reader.init(fd);
    defer r.deinit();
    while (r.next() catch |e| {
        diag.fileError(op, e);
        return 2;
    }) |line| {
        var col: u64 = 0;
        var i: usize = 0;
        while (i < line.len) {
            if (!isBlank(line[i]) or (i > 0 and !all_runs)) {
                // Copy up to the next blank run (or the whole rest without -a).
                var j = i + 1;
                while (j < line.len and !(all_runs and isBlank(line[j]))) j += 1;
                stream.write(line[i..j]);
                col += j - i;
                i = j;
                continue;
            }
            const c0 = col;
            var j = i;
            while (j < line.len and isBlank(line[j])) : (j += 1) {
                col = if (line[j] == '\t') col + (n - col % n) else col + 1;
            }
            const stops = col / n - c0 / n;
            if (stops == 0 or (j - i == 1 and line[i] == ' ')) {
                stream.write(line[i..j]);
            } else {
                var k: u64 = 0;
                while (k < stops) : (k += 1) stream.byte('\t');
                stream.spaces(col - col / n * n);
            }
            i = j;
        }
    }
    return 0;
}
