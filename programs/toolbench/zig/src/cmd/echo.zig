//! echo [-n]... [ARG]... (spec/standard.md): no escapes, no other options.
const stream = @import("../lib/stream.zig");

pub fn main(args: []const []const u8) u8 {
    var i: usize = 1;
    while (i < args.len and args[i].len == 2 and args[i][0] == '-' and args[i][1] == 'n') i += 1;
    for (args[i..], 0..) |a, k| {
        if (k > 0) stream.byte(' ');
        stream.write(a);
    }
    if (i == 1) stream.byte('\n');
    return 0;
}
