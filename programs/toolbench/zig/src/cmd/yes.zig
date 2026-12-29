//! yes [STRING]... (spec/standard.md): forever, until SIGPIPE or a write error.
const std = @import("std");
const diag = @import("../lib/diag.zig");
const stream = @import("../lib/stream.zig");

pub fn main(args: []const []const u8) u8 {
    const gpa = diag.gpa;
    var line: std.ArrayList(u8) = .empty;
    if (args.len < 2) line.appendSlice(gpa, "y") catch diag.oom();
    for (args[1..], 0..) |a, k| {
        if (k > 0) line.append(gpa, ' ') catch diag.oom();
        line.appendSlice(gpa, a) catch diag.oom();
    }
    line.append(gpa, '\n') catch diag.oom();
    var chunk: std.ArrayList(u8) = .empty;
    const copies = @max(1, 8192 / line.items.len);
    for (0..copies) |_| chunk.appendSlice(gpa, line.items) catch diag.oom();
    while (true) stream.write(chunk.items);
}
