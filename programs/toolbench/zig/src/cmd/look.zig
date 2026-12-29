//! look [-f] STRING FILE (spec/full.md section 7).
const std = @import("std");
const diag = @import("../lib/diag.zig");
const lines = @import("../lib/lines.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var fold = false;
    while (o.next("f") catch return 2) |_| fold = true;
    const ops = o.operands();
    if (ops.len < 2) return diag.usageMsg("missing operand");
    if (ops.len > 2) return diag.usage("extra operand: ", ops[2]);
    const prefix = ops[0];
    var data: std.ArrayList(u8) = .empty;
    defer data.deinit(diag.gpa);
    stream.readOperand(ops[1], &data) catch |e| {
        diag.fileError(ops[1], e);
        return 2;
    };
    var found = false;
    var it = lines.Splitter.init(data.items);
    while (it.next()) |raw| {
        const line = lines.content(raw);
        if (line.len < prefix.len) continue;
        const head = line[0..prefix.len];
        if (if (fold) std.ascii.eqlIgnoreCase(head, prefix) else std.mem.eql(u8, head, prefix)) {
            stream.write(line);
            stream.byte('\n');
            found = true;
        }
    }
    return if (found) 0 else 1;
}
