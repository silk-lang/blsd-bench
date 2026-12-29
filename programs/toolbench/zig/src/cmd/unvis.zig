//! unvis [FILE] (spec/full.md section 5): inverts vis.
const std = @import("std");
const diag = @import("../lib/diag.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

fn isOctal(c: u8) bool {
    return c >= '0' and c <= '7';
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    if (o.next("") catch return 2) |_| unreachable;
    const ops = o.operands();
    if (ops.len > 1) return diag.usage("extra operand: ", ops[1]);
    const op = if (ops.len > 0) ops[0] else "-";
    var data: std.ArrayList(u8) = .empty;
    defer data.deinit(diag.gpa);
    stream.readOperand(op, &data) catch |e| {
        diag.fileError(op, e);
        return 2;
    };
    const d = data.items;
    var out: std.ArrayList(u8) = .empty;
    defer out.deinit(diag.gpa);
    var i: usize = 0;
    while (i < d.len) {
        if (d[i] != '\\') {
            out.append(diag.gpa, d[i]) catch diag.oom();
            i += 1;
            continue;
        }
        if (i + 1 >= d.len) return dataError(op);
        const c = d[i + 1];
        const simple: ?u8 = switch (c) {
            'a' => 0x07,
            'b' => 0x08,
            'f' => 0x0c,
            'v' => 0x0b,
            'r' => 0x0d,
            '\\' => '\\',
            else => null,
        };
        if (simple) |v| {
            out.append(diag.gpa, v) catch diag.oom();
            i += 2;
            continue;
        }
        if (i + 3 < d.len and isOctal(d[i + 1]) and isOctal(d[i + 2]) and isOctal(d[i + 3]) and d[i + 1] <= '3') {
            out.append(diag.gpa, (d[i + 1] - '0') << 6 | (d[i + 2] - '0') << 3 | (d[i + 3] - '0')) catch diag.oom();
            i += 4;
            continue;
        }
        return dataError(op);
    }
    stream.write(out.items);
    return 0;
}

fn dataError(op: []const u8) u8 {
    diag.fileMsg(op, "invalid input");
    return 2;
}
