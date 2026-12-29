//! uuencode [FILE] NAME (spec/full.md section 5).
const std = @import("std");
const diag = @import("../lib/diag.zig");
const fsx = @import("../lib/fsx.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

fn ch(v: u8) u8 {
    return if (v == 0) '`' else 0x20 + v;
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    if (o.next("") catch return 2) |_| unreachable;
    const ops = o.operands();
    if (ops.len < 1) return diag.usageMsg("missing operand");
    if (ops.len > 2) return diag.usage("extra operand: ", ops[2]);
    var data: std.ArrayList(u8) = .empty;
    defer data.deinit(diag.gpa);
    var mode: u32 = 0o644;
    const name = ops[ops.len - 1];
    if (ops.len == 2 and !std.mem.eql(u8, ops[0], "-")) {
        const src = ops[0];
        const fd = fsx.open(src, .{ .ACCMODE = .RDONLY }, 0) catch |e| {
            diag.fileError(src, e);
            return 2;
        };
        defer fsx.close(fd);
        const s = fsx.fstat(fd) catch |e| {
            diag.fileError(src, e);
            return 2;
        };
        mode = s.mode & 0o777;
        stream.readAll(fd, &data) catch |e| {
            diag.fileError(src, e);
            return 2;
        };
    } else {
        stream.readAll(0, &data) catch |e| {
            diag.fileError("-", e);
            return 2;
        };
    }
    var mb: [64]u8 = undefined;
    stream.write("begin ");
    stream.write(std.fmt.bufPrint(&mb, "{o}", .{mode}) catch unreachable);
    stream.byte(' ');
    stream.write(name);
    stream.byte('\n');
    const d = data.items;
    var i: usize = 0;
    while (i < d.len) : (i += 45) {
        const chunk = d[i..@min(i + 45, d.len)];
        stream.byte(@intCast(0x20 + chunk.len));
        var k: usize = 0;
        while (k < chunk.len) : (k += 3) {
            const a = chunk[k];
            const b = if (k + 1 < chunk.len) chunk[k + 1] else 0;
            const c = if (k + 2 < chunk.len) chunk[k + 2] else 0;
            stream.byte(ch(a >> 2));
            stream.byte(ch(((a & 3) << 4) | (b >> 4)));
            stream.byte(ch(((b & 15) << 2) | (c >> 6)));
            stream.byte(ch(c & 63));
        }
        stream.byte('\n');
    }
    stream.write("`\nend\n");
    return 0;
}
