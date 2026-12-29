//! primes START STOP (spec/full.md section 6): a segmented sieve, or
//! deterministic Miller-Rabin tests for very large bounds.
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

const segment = 1 << 18;

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    if (o.next("") catch return 2) |_| unreachable;
    const ops = o.operands();
    if (ops.len < 2) return diag.usageMsg("missing operand");
    if (ops.len > 2) return diag.usage("extra operand: ", ops[2]);
    var lo = numconv.parseCount(ops[0]) orelse return diag.usage("invalid number: ", ops[0]);
    const hi = numconv.parseCount(ops[1]) orelse return diag.usage("invalid number: ", ops[1]);
    lo = @max(lo, 2);
    if (hi < lo) return 0;
    const root = std.math.sqrt(hi);
    if (root > 4_000_000) {
        var n = lo;
        while (n <= hi) : (n += 1) if (isPrime(n)) {
            stream.writeU64(n);
            stream.byte('\n');
        };
        return 0;
    }
    const gpa = diag.gpa;
    // Base primes up to root.
    const base = gpa.alloc(bool, root + 1) catch diag.oom();
    defer gpa.free(base);
    @memset(base, true);
    var plist: std.ArrayList(u64) = .empty;
    defer plist.deinit(gpa);
    var i: u64 = 2;
    while (i <= root) : (i += 1) {
        if (!base[i]) continue;
        plist.append(gpa, i) catch diag.oom();
        var j = i * i;
        while (j <= root) : (j += i) base[j] = false;
    }
    var seg: [segment]bool = undefined;
    var start = lo;
    while (true) {
        const end = @min(hi, start + segment - 1);
        const len = end - start + 1;
        @memset(seg[0..len], true);
        for (plist.items) |p| {
            if (p * p > end) break;
            var m = @max(p * p, (start + p - 1) / p * p);
            while (m <= end) : (m += p) seg[m - start] = false;
        }
        for (seg[0..len], 0..) |ok, k| if (ok) {
            stream.writeU64(start + k);
            stream.byte('\n');
        };
        if (end == hi) break;
        start = end + 1;
    }
    return 0;
}
