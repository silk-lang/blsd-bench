//! printf FORMAT [ARG]... (spec/standard.md): no option parsing.
const std = @import("std");
const diag = @import("../lib/diag.zig");
const numconv = @import("../lib/numconv.zig");
const stream = @import("../lib/stream.zig");

var rest: []const []const u8 = &.{};
var next_index: usize = 0;
var status: u8 = 0;

fn nextArg() ?[]const u8 {
    if (next_index >= rest.len) return null;
    next_index += 1;
    return rest[next_index - 1];
}

fn intArg() i64 {
    const a = nextArg() orelse return 0;
    if (a.len == 0) return 0;
    return numconv.parseInt(a) orelse {
        _ = diag.usage("invalid number: ", a);
        status = 2;
        return 0;
    };
}

fn isOctal(c: u8) bool {
    return c >= '0' and c <= '7';
}

/// One pass over the format; false after an invalid directive (already reported).
fn onePass(f: []const u8) bool {
    var k: usize = 0;
    while (k < f.len) {
        const c = f[k];
        if (c == '\\') {
            if (k + 1 >= f.len) {
                stream.byte('\\');
                k += 1;
                continue;
            }
            const esc: ?u8 = switch (f[k + 1]) {
                '\\' => '\\',
                'a' => 7,
                'b' => 8,
                'f' => 12,
                'n' => '\n',
                'r' => '\r',
                't' => '\t',
                'v' => 11,
                '"' => '"',
                else => null,
            };
            if (esc) |e| {
                stream.byte(e);
                k += 2;
            } else if (isOctal(f[k + 1])) {
                var e = k + 1;
                var v: u32 = 0;
                while (e < f.len and e < k + 4 and isOctal(f[e])) : (e += 1) v = v * 8 + (f[e] - '0');
                stream.byte(@truncate(v));
                k = e;
            } else {
                stream.byte('\\');
                k += 1;
            }
            continue;
        }
        if (c != '%') {
            stream.byte(c);
            k += 1;
            continue;
        }
        const start = k;
        k += 1;
        var left = false;
        var zero = false;
        var plus = false;
        var space = false;
        while (k < f.len) : (k += 1) switch (f[k]) {
            '-' => left = true,
            '0' => zero = true,
            '+' => plus = true,
            ' ' => space = true,
            else => break,
        };
        const w0 = k;
        while (k < f.len and std.ascii.isDigit(f[k])) k += 1;
        const width_s = f[w0..k];
        var prec: ?u64 = null;
        if (k < f.len and f[k] == '.') {
            k += 1;
            const p0 = k;
            while (k < f.len and std.ascii.isDigit(f[k])) k += 1;
            const prec_s = f[p0..k];
            if (prec_s.len > 18) k = f.len;
            prec = if (prec_s.len > 0 and prec_s.len <= 18) numconv.parseCount(prec_s).? else 0;
        }
        if (k >= f.len or std.mem.indexOfScalar(u8, "sdiuxXoc%", f[k]) == null or width_s.len > 18) {
            _ = diag.usage("invalid argument: ", f[start..@min(k + 1, f.len)]);
            return false;
        }
        const conv = f[k];
        k += 1;
        const width: u64 = if (width_s.len > 0) numconv.parseCount(width_s).? else 0;
        switch (conv) {
            '%' => stream.byte('%'),
            's', 'c' => {
                const a = nextArg() orelse "";
                const body = if (conv == 'c') a[0..@min(1, a.len)] else if (prec) |p| a[0..@intCast(@min(p, a.len))] else a;
                if (!left) stream.spaces(width -| body.len);
                stream.write(body);
                if (left) stream.spaces(width -| body.len);
            },
            else => {
                const iv = intArg();
                var sign: []const u8 = "";
                var v: u64 = undefined;
                if (conv == 'd' or conv == 'i') {
                    if (iv < 0) sign = "-" else if (plus) sign = "+" else if (space) sign = " ";
                    v = @abs(iv);
                } else v = @bitCast(iv);
                var buf: [64]u8 = undefined;
                const digits = numconv.formatBase(v, switch (conv) {
                    'x', 'X' => 16,
                    'o' => 8,
                    else => 10,
                }, conv == 'X', &buf);
                const ndigits = @max(digits.len, prec orelse 0);
                const body_len = sign.len + ndigits;
                if (left) {
                    stream.write(sign);
                    stream.fill('0', ndigits - digits.len);
                    stream.write(digits);
                    stream.spaces(width -| body_len);
                } else if (zero and prec == null) {
                    stream.write(sign);
                    stream.fill('0', width -| body_len);
                    stream.write(digits);
                } else {
                    stream.spaces(width -| body_len);
                    stream.write(sign);
                    stream.fill('0', ndigits - digits.len);
                    stream.write(digits);
                }
            },
        }
    }
    return true;
}

pub fn main(args: []const []const u8) u8 {
    if (args.len < 2) return diag.usageMsg("missing operand");
    rest = args[2..];
    while (true) {
        const before = next_index;
        if (!onePass(args[1])) return 2;
        if (next_index >= rest.len or next_index == before) break;
    }
    return status;
}
