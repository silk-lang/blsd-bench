//! grep [-Fvcn] PATTERN [FILE] (spec/m1.md): literal substring search.
const std = @import("std");
const diag = @import("../lib/diag.zig");
const lines = @import("../lib/lines.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var invert = false;
    var count = false;
    var number = false;
    while (o.next("Fvcn") catch return 2) |c| switch (c) {
        'v' => invert = true,
        'c' => count = true,
        'n' => number = true,
        else => {},
    };
    const ops = o.operands();
    if (ops.len < 1) return diag.usageMsg("missing operand");
    if (ops.len > 2) return diag.usage("extra operand: ", ops[2]);
    const pat = ops[0];
    const op = if (ops.len > 1) ops[1] else "-";
    const fd = stream.openInput(op) catch |e| {
        diag.fileError(op, e);
        return 2;
    };
    defer stream.closeInput(fd);
    var r = lines.Reader.init(fd);
    defer r.deinit();
    var lineno: u64 = 0;
    var selected: u64 = 0;
    while (r.next() catch |e| {
        diag.fileError(op, e);
        return 2;
    }) |line| {
        lineno += 1;
        const body = if (line[line.len - 1] == '\n') line[0 .. line.len - 1] else line;
        if ((std.mem.indexOf(u8, body, pat) != null) == invert) continue;
        selected += 1;
        if (count) continue;
        if (number) {
            stream.writeU64(lineno);
            stream.byte(':');
        }
        stream.write(body);
        stream.byte('\n');
    }
    if (count) {
        stream.writeU64(selected);
        stream.byte('\n');
    }
    return if (selected > 0) 0 else 1;
}
