//! Count parsing and decimal formatting (spec/m1.md 1.5).

/// A count: 1 to 18 ASCII digits, else null.
pub fn parseCount(s: []const u8) ?u64 {
    if (s.len == 0 or s.len > 18) return null;
    var v: u64 = 0;
    for (s) |c| {
        if (c < '0' or c > '9') return null;
        v = v * 10 + (c - '0');
    }
    return v;
}

/// An integer: an optional '-' and 1 to 18 ASCII digits, else null.
pub fn parseInt(s: []const u8) ?i64 {
    const neg = s.len > 0 and s[0] == '-';
    const v = parseCount(if (neg) s[1..] else s) orelse return null;
    const i: i64 = @intCast(v);
    return if (neg) -i else i;
}

/// A count that must be at least 1 (0 is as invalid as a malformed count).
pub fn parsePositive(s: []const u8) ?u64 {
    const v = parseCount(s) orelse return null;
    return if (v == 0) null else v;
}

/// A size (spec/full.md section 1): a count optionally followed by `K`,
/// `M` or `G` (powers of 1024); the value must be below 2^63.
pub fn parseSize(s: []const u8) ?u64 {
    var mult: u64 = 1;
    var body = s;
    if (s.len > 0) {
        mult = switch (s[s.len - 1]) {
            'K' => 1 << 10,
            'M' => 1 << 20,
            'G' => 1 << 30,
            else => 1,
        };
        if (mult != 1) body = s[0 .. s.len - 1];
    }
    const v = parseCount(body) orelse return null;
    const r = @as(u128, v) * mult;
    return if (r >= 1 << 63) null else @intCast(r);
}

/// Decimal digits of v, stored at the end of buf.
pub fn formatU64(v: u64, buf: *[20]u8) []const u8 {
    var i: usize = buf.len;
    var x = v;
    while (true) {
        i -= 1;
        buf[i] = @intCast('0' + x % 10);
        x /= 10;
        if (x == 0) break;
    }
    return buf[i..];
}

/// Decimal text of a signed value, stored at the end of buf.
pub fn formatI64(v: i64, buf: *[21]u8) []const u8 {
    const digits = formatU64(@abs(v), buf[1..]);
    if (v >= 0) return digits;
    const start = buf.len - digits.len - 1;
    buf[start] = '-';
    return buf[start..];
}

/// Digits of v in base 2..16 (lowercase unless upper), stored at the end of buf.
pub fn formatBase(v: u64, base: u8, upper: bool, buf: *[64]u8) []const u8 {
    const digits = if (upper) "0123456789ABCDEF" else "0123456789abcdef";
    var i: usize = buf.len;
    var x = v;
    while (true) {
        i -= 1;
        buf[i] = digits[@intCast(x % base)];
        x /= base;
        if (x == 0) break;
    }
    return buf[i..];
}
