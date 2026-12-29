//! hexdump [-C] [FILE] (spec/standard.md)
const std = @import("std");
const diag = @import("../lib/diag.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

fn hex(v: u64, width: u64) void {
    var buf: [64]u8 = undefined;
    const digits = numconv.formatBase(v, 16, false, &buf);
    stream.fill('0', width -| digits.len);
    stream.write(digits);
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var canonical = false;
    while (o.next("C") catch return 2) |_| canonical = true;
    const ops = o.operands();
    if (ops.len > 1) return diag.usage("extra operand: ", ops[1]);
    const op = if (ops.len > 0) ops[0] else "-";
    var data: std.ArrayList(u8) = .empty;
    stream.readOperand(op, &data) catch |e| {
        diag.fileError(op, e);
        return 2;
    };
    const d = data.items;
    const addr_width: u64 = if (canonical) 8 else 7;
    var prev: ?[]const u8 = null;
    var starred = false;
    var off: usize = 0;
    while (off < d.len) : (off += 16) {
        const chunk = d[off..@min(off + 16, d.len)];
        if (chunk.len == 16 and prev != null and std.mem.eql(u8, chunk, prev.?)) {
            if (!starred) stream.write("*\n");
            starred = true;
            continue;
        }
        starred = false;
        prev = chunk;
        hex(off, addr_width);
        if (canonical) {
            stream.write("  ");
            var cols: u64 = 0;
            for (chunk, 0..) |b, i| {
                hex(b, 2);
                stream.byte(' ');
                cols += 3;
                if (i == 7) {
                    stream.byte(' ');
                    cols += 1;
                }
            }
            stream.spaces(49 -| cols);
            stream.write(" |");
            for (chunk) |b| stream.byte(if (b >= 0x20 and b <= 0x7e) b else '.');
            stream.byte('|');
        } else {
            var i: usize = 0;
            while (i < chunk.len) : (i += 2) {
                const hi: u64 = if (i + 1 < chunk.len) chunk[i + 1] else 0;
                stream.byte(' ');
                hex(chunk[i] | hi << 8, 4);
            }
        }
        stream.byte('\n');
    }
    hex(d.len, addr_width);
    stream.byte('\n');
    return 0;
}
