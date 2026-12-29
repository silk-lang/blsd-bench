//! seq [-w] [-s SEP] [FIRST [INCR]] LAST (spec/standard.md): own option scan
//! (a `-` followed by a digit is an operand).
const std = @import("std");
const diag = @import("../lib/diag.zig");
const numconv = @import("../lib/numconv.zig");
const stream = @import("../lib/stream.zig");

pub fn main(args: []const []const u8) u8 {
    var sep: []const u8 = "\n";
    var wide = false;
    var i: usize = 1;
    scan: while (i < args.len) : (i += 1) {
        const a = args[i];
        if (std.mem.eql(u8, a, "--")) {
            i += 1;
            break;
        }
        if (a.len < 2 or a[0] != '-' or std.ascii.isDigit(a[1])) break;
        var j: usize = 1;
        while (j < a.len) : (j += 1) switch (a[j]) {
            'w' => wide = true,
            's' => {
                if (j + 1 < a.len) {
                    sep = a[j + 1 ..];
                } else {
                    i += 1;
                    if (i >= args.len) return diag.usage("missing argument: ", "-s");
                    sep = args[i];
                }
                continue :scan;
            },
            else => return diag.usage("invalid option: ", &[2]u8{ '-', a[j] }),
        };
    }
    const ops = args[i..];
    if (ops.len < 1) return diag.usageMsg("missing operand");
    if (ops.len > 3) return diag.usage("extra operand: ", ops[3]);
    var vals: [3]i64 = undefined;
    for (ops, 0..) |op, k| vals[k] = numconv.parseInt(op) orelse return diag.usage("invalid number: ", op);
    const last = vals[ops.len - 1];
    const first: i64 = if (ops.len >= 2) vals[0] else 1;
    const incr: i64 = if (ops.len == 3) vals[1] else 1;
    if (incr == 0) return diag.usage("invalid argument: ", ops[1]);
    var b1: [21]u8 = undefined;
    var b2: [21]u8 = undefined;
    const width = @max(numconv.formatI64(first, &b1).len, numconv.formatI64(last, &b2).len);
    var v = first;
    var any = false;
    while ((incr > 0 and v <= last) or (incr < 0 and v >= last)) : (v += incr) {
        if (any) stream.write(sep);
        any = true;
        var buf: [21]u8 = undefined;
        const text = numconv.formatI64(v, &buf);
        if (wide) {
            const neg = v < 0;
            if (neg) stream.byte('-');
            stream.fill('0', width -| text.len);
            stream.write(text[@intFromBool(neg)..]);
        } else stream.write(text);
    }
    if (any) stream.byte('\n');
    return 0;
}
