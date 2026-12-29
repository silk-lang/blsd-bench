//! factor [NUMBER]... (spec/full.md section 6): prime factors.
const std = @import("std");
const diag = @import("../lib/diag.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

fn mulmod(a: u64, b: u64, m: u64) u64 {
    return @intCast(@as(u128, a) * b % m);
}

fn powmod(b0: u64, e0: u64, m: u64) u64 {
    var r: u64 = 1;
    var b = b0 % m;
    var e = e0;
    while (e > 0) : (e >>= 1) {
        if (e & 1 != 0) r = mulmod(r, b, m);
        b = mulmod(b, b, m);
    }
    return r;
}

const witnesses = [_]u64{ 2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37 };

/// Deterministic Miller-Rabin for 64-bit n.
fn isPrime(n: u64) bool {
    if (n < 2) return false;
    for (witnesses) |p| if (n % p == 0) return n == p;
    var d = n - 1;
    var r: u32 = 0;
    while (d % 2 == 0) : (r += 1) d /= 2;
    for (witnesses) |a| {
        var x = powmod(a, d, n);
        if (x == 1 or x == n - 1) continue;
        var k: u32 = 1;
        while (k < r) : (k += 1) {
            x = mulmod(x, x, n);
            if (x == n - 1) break;
        } else return false;
    }
    return true;
}

fn gcd(a0: u64, b0: u64) u64 {
    var a = a0;
    var b = b0;
    while (b != 0) {
        const t = a % b;
        a = b;
        b = t;
    }
    return a;
}

/// A non-trivial factor of the odd composite n (Pollard's rho).
fn rho(n: u64) u64 {
    var c: u64 = 1;
    while (true) : (c += 1) {
        var x: u64 = 2;
        var y: u64 = 2;
        var d: u64 = 1;
        while (d == 1) {
            x = (mulmod(x, x, n) + c) % n;
            y = (mulmod(y, y, n) + c) % n;
            y = (mulmod(y, y, n) + c) % n;
            d = gcd(if (x > y) x - y else y - x, n);
        }
        if (d != n) return d;
    }
}

fn factorize(n0: u64, out: *std.ArrayList(u64)) void {
    const gpa = diag.gpa;
    var n = n0;
    if (n < 2) return;
    var p: u64 = 2;
    while (p < 1000) : (p += 1) {
        while (n % p == 0 and n >= p) {
            out.append(gpa, p) catch diag.oom();
            n /= p;
        }
    }
    var stack: std.ArrayList(u64) = .empty;
    defer stack.deinit(gpa);
    if (n > 1) stack.append(gpa, n) catch diag.oom();
    while (stack.pop()) |m| {
        if (isPrime(m)) {
            out.append(gpa, m) catch diag.oom();
            continue;
        }
        const d = rho(m);
        stack.append(gpa, d) catch diag.oom();
        stack.append(gpa, m / d) catch diag.oom();
    }
    std.sort.pdq(u64, out.items, {}, std.sort.asc(u64));
}

fn isSpace(c: u8) bool {
    return std.mem.indexOfScalar(u8, " \t\n\x0b\x0c\r", c) != null;
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    if (o.next("") catch return 2) |_| unreachable;
    var words: std.ArrayList([]const u8) = .empty;
    defer words.deinit(diag.gpa);
    var input: std.ArrayList(u8) = .empty;
    defer input.deinit(diag.gpa);
    if (o.operands().len > 0) {
        words.appendSlice(diag.gpa, o.operands()) catch diag.oom();
    } else {
        stream.readOperand("-", &input) catch |e| {
            diag.fileError("-", e);
            return 2;
        };
        var i: usize = 0;
        const d = input.items;
        while (i < d.len) {
            while (i < d.len and isSpace(d[i])) i += 1;
            const start = i;
            while (i < d.len and !isSpace(d[i])) i += 1;
            if (i > start) words.append(diag.gpa, d[start..i]) catch diag.oom();
        }
    }
    var status: u8 = 0;
    var fs: std.ArrayList(u64) = .empty;
    defer fs.deinit(diag.gpa);
    for (words.items) |w| {
        const n = numconv.parseCount(w) orelse {
            _ = diag.usage("invalid number: ", w);
            status = 2;
            continue;
        };
        fs.clearRetainingCapacity();
        factorize(n, &fs);
        stream.writeU64(n);
        stream.byte(':');
        for (fs.items) |f| {
            stream.byte(' ');
            stream.writeU64(f);
        }
        stream.byte('\n');
    }
    return status;
}
