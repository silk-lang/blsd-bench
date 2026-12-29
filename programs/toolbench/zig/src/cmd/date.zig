//! date [-u] [-d @EPOCH] [+FORMAT] (spec/standard.md): always UTC.
const std = @import("std");
const linux = std.os.linux;
const civil = @import("../lib/civil.zig");
const diag = @import("../lib/diag.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

const min_epoch: i64 = -62135596800; // 0001-01-01T00:00:00Z
const max_epoch: i64 = 253402300799; // 9999-12-31T23:59:59Z

fn pad(v: i64, width: u64, c: u8) void {
    var buf: [21]u8 = undefined;
    const text = numconv.formatI64(v, &buf);
    stream.fill(c, width -| text.len);
    stream.write(text);
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var epoch_arg: ?[]const u8 = null;
    while (o.next("ud:") catch return 2) |c| {
        if (c == 'd') epoch_arg = o.arg;
    }
    const ops = o.operands();
    if (ops.len > 1) return diag.usage("extra operand: ", ops[1]);
    if (ops.len == 1 and (ops[0].len == 0 or ops[0][0] != '+')) return diag.usage("invalid argument: ", ops[0]);
    const format = if (ops.len == 1) ops[0][1..] else "%a %b %e %H:%M:%S UTC %Y";
    var t: i64 = undefined;
    if (epoch_arg) |v| {
        const e = if (v.len > 0 and v[0] == '@') numconv.parseInt(v[1..]) else null;
        if (e == null or e.? < min_epoch or e.? > max_epoch) return diag.usage("invalid argument: ", v);
        t = e.?;
    } else {
        var ts: linux.timespec = undefined;
        _ = linux.clock_gettime(.REALTIME, &ts);
        t = ts.sec;
    }
    const days = @divFloor(t, 86400);
    const secs = @mod(t, 86400);
    const date = civil.fromDays(days);
    const wd = civil.weekday(days);
    const yday = days - civil.toDays(date.year, 1, 1) + 1;
    var i: usize = 0;
    while (i < format.len) : (i += 1) {
        const c = format[i];
        if (c != '%' or i + 1 == format.len) {
            stream.byte(c);
            continue;
        }
        i += 1;
        const d = format[i];
        // Composite directives expand to their parts.
        const parts: []const u8 = switch (d) {
            'F' => "Y-m-d",
            'T' => "H:M:S",
            'D' => "m/d/y",
            else => &.{d},
        };
        for (parts) |p| switch (p) {
            'Y' => pad(date.year, 4, '0'),
            'y' => pad(@mod(date.year, 100), 2, '0'),
            'm' => pad(date.month, 2, '0'),
            'd' => pad(date.day, 2, '0'),
            'H' => pad(@divTrunc(secs, 3600), 2, '0'),
            'M' => pad(@mod(@divTrunc(secs, 60), 60), 2, '0'),
            'S' => pad(@mod(secs, 60), 2, '0'),
            'e' => pad(date.day, 2, ' '),
            'j' => pad(yday, 3, '0'),
            'a' => stream.write(civil.day_names[wd][0..3]),
            'A' => stream.write(civil.day_names[wd]),
            'b' => stream.write(civil.month_names[date.month - 1][0..3]),
            'B' => stream.write(civil.month_names[date.month - 1]),
            'u' => pad(if (wd == 0) 7 else wd, 1, '0'),
            'w' => pad(wd, 1, '0'),
            's' => pad(t, 1, '0'),
            'Z' => stream.write("UTC"),
            'n' => stream.byte('\n'),
            't' => stream.byte('\t'),
            '%' => stream.byte('%'),
            '-', '/', ':' => stream.byte(p),
            else => {
                stream.byte('%');
                stream.byte(p);
            },
        };
    }
    stream.byte('\n');
    return 0;
}
