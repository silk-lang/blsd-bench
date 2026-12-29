//! cal [MONTH YEAR] (spec/standard.md)
const std = @import("std");
const linux = std.os.linux;
const civil = @import("../lib/civil.zig");
const diag = @import("../lib/diag.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

fn bounded(s: []const u8, hi: u64) ?u64 {
    const v = numconv.parseCount(s) orelse return null;
    return if (v >= 1 and v <= hi) v else null;
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    if (o.next("") catch return 2) |_| unreachable;
    const ops = o.operands();
    if (ops.len == 1) return diag.usageMsg("missing operand");
    if (ops.len > 2) return diag.usage("extra operand: ", ops[2]);
    var month: u8 = undefined;
    var year: i64 = undefined;
    if (ops.len == 2) {
        month = @intCast(bounded(ops[0], 12) orelse return diag.usage("invalid argument: ", ops[0]));
        year = @intCast(bounded(ops[1], 9999) orelse return diag.usage("invalid argument: ", ops[1]));
    } else {
        var ts: linux.timespec = undefined;
        _ = linux.clock_gettime(.REALTIME, &ts);
        const today = civil.fromDays(@divFloor(@as(i64, ts.sec), 86400));
        month = today.month;
        year = today.year;
    }
    var ybuf: [21]u8 = undefined;
    const ytext = numconv.formatI64(year, &ybuf);
    const name = civil.month_names[month - 1];
    stream.spaces((20 - (name.len + 1 + ytext.len)) / 2);
    stream.write(name);
    stream.byte(' ');
    stream.write(ytext);
    stream.write("\nSu Mo Tu We Th Fr Sa\n");
    const start = civil.weekday(civil.toDays(year, month, 1));
    const ndays = civil.monthDays(year, month);
    var col: u8 = 0;
    var day: u8 = 1;
    var blanks: u8 = start;
    while (day <= ndays) {
        if (col > 0) stream.byte(' ');
        if (blanks > 0) {
            stream.write("  ");
            blanks -= 1;
        } else {
            if (day < 10) stream.byte(' ');
            stream.writeU64(day);
            day += 1;
        }
        col += 1;
        if (col == 7 or day > ndays) {
            stream.byte('\n');
            col = 0;
        }
    }
    return 0;
}
