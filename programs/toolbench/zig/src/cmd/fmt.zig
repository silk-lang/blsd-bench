//! fmt [-w WIDTH] [FILE] (spec/standard.md): greedy paragraph filling.
const std = @import("std");
const diag = @import("../lib/diag.zig");
const lines = @import("../lib/lines.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

fn isBlank(b: u8) bool {
    return b == ' ' or b == '\t';
}

fn blankOnly(s: []const u8) bool {
    for (s) |b| if (!isBlank(b)) return false;
    return true;
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var width_arg: ?[]const u8 = null;
    while (o.next("w:") catch return 2) |_| width_arg = o.arg;
    var width: u64 = 75;
    if (width_arg) |a| width = numconv.parsePositive(a) orelse return diag.usage("invalid number: ", a);
    const ops = o.operands();
    if (ops.len > 1) return diag.usage("extra operand: ", ops[1]);
    const op = if (ops.len > 0) ops[0] else "-";
    var data: std.ArrayList(u8) = .empty;
    stream.readOperand(op, &data) catch |e| {
        diag.fileError(op, e);
        return 2;
    };
    var it = lines.Splitter.init(data.items);
    var next = it.next();
    var indent: []const u8 = "";
    var cur_len: u64 = 0; // length of the output line in progress, 0 if none
    while (next) |l| : (next = it.next()) {
        const line = lines.content(l);
        if (blankOnly(line)) {
            if (cur_len > 0) stream.byte('\n');
            cur_len = 0;
            stream.byte('\n');
            continue;
        }
        if (cur_len == 0) {
            var k: usize = 0;
            while (isBlank(line[k])) k += 1;
            indent = line[0..k];
        }
        var i: usize = 0;
        while (true) {
            while (i < line.len and isBlank(line[i])) i += 1;
            if (i >= line.len) break;
            const j = i;
            while (i < line.len and !isBlank(line[i])) i += 1;
            const word = line[j..i];
            if (cur_len > 0 and cur_len + 1 + word.len <= width) {
                stream.byte(' ');
                cur_len += 1 + word.len;
            } else {
                if (cur_len > 0) stream.byte('\n');
                stream.write(indent);
                cur_len = indent.len + word.len;
            }
            stream.write(word);
        }
    }
    if (cur_len > 0) stream.byte('\n');
    return 0;
}
