//! Binary-to-text codecs (RFC 4648 base64 and base32, hexadecimal). Encoders write into a caller-sized buffer;
//! decoders validate their whole input first and return null when it is
//! malformed. A decoder's dst may be its src (decoding runs front to back
//! and never overtakes the input).

pub const base64_alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

const invalid: u8 = 0xff;

const base64_values = blk: {
    var t: [256]u8 = @splat(invalid);
    for (base64_alphabet, 0..) |c, i| t[c] = i;
    break :blk t;
};

pub fn base64EncodedLen(n: usize) usize {
    return (n + 2) / 3 * 4;
}

/// RFC 4648 standard alphabet with '=' padding; dst holds base64EncodedLen(src.len).
pub fn base64Encode(dst: []u8, src: []const u8) []u8 {
    var o: usize = 0;
    var i: usize = 0;
    while (i + 3 <= src.len) : (i += 3) {
        const v = @as(u32, src[i]) << 16 | @as(u32, src[i + 1]) << 8 | src[i + 2];
        dst[o..][0..4].* = .{ base64_alphabet[v >> 18], base64_alphabet[v >> 12 & 63], base64_alphabet[v >> 6 & 63], base64_alphabet[v & 63] };
        o += 4;
    }
    const rest = src.len - i;
    if (rest > 0) {
        const v = @as(u32, src[i]) << 16 | (if (rest == 2) @as(u32, src[i + 1]) << 8 else 0);
        dst[o..][0..4].* = .{ base64_alphabet[v >> 18], base64_alphabet[v >> 12 & 63], if (rest == 2) base64_alphabet[v >> 6 & 63] else '=', '=' };
        o += 4;
    }
    return dst[0..o];
}

/// src: groups of 4 alphabet characters, '=' only as the last one or two
/// characters; trailing bits are not checked. dst holds src.len / 4 * 3.
pub fn base64Decode(dst: []u8, src: []const u8) ?[]u8 {
    if (src.len % 4 != 0) return null;
    var pad: usize = 0;
    while (pad < 2 and pad < src.len and src[src.len - 1 - pad] == '=') pad += 1;
    const body = src[0 .. src.len - pad];
    for (body) |c| if (base64_values[c] == invalid) return null;
    var o: usize = 0;
    var i: usize = 0;
    while (i < src.len) : (i += 4) {
        var v: u32 = 0;
        var k: usize = 0;
        while (k < 4) : (k += 1) {
            const c = src[i + k];
            v = v << 6 | (if (c == '=') 0 else base64_values[c]);
        }
        const n: usize = if (i + 4 == src.len) 3 - pad else 3;
        const bytes = [3]u8{ @truncate(v >> 16), @truncate(v >> 8), @truncate(v) };
        @memcpy(dst[o..][0..n], bytes[0..n]);
        o += n;
    }
    return dst[0..o];
}

pub const base32_alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";

const base32_values = blk: {
    var t: [256]u8 = @splat(invalid);
    for (base32_alphabet, 0..) |c, i| t[c] = i;
    break :blk t;
};

pub fn base32EncodedLen(n: usize) usize {
    return (n + 4) / 5 * 8;
}

/// Groups of 8 characters, the last padded with '='; dst holds base32EncodedLen(src.len).
pub fn base32Encode(dst: []u8, src: []const u8) []u8 {
    var o: usize = 0;
    var i: usize = 0;
    while (i < src.len) : (i += 5) {
        const n = @min(5, src.len - i);
        var bits: u64 = 0;
        for (0..5) |k| bits = bits << 8 | (if (k < n) src[i + k] else 0);
        const used: usize = switch (n) {
            1 => 2,
            2 => 4,
            3 => 5,
            4 => 7,
            else => 8,
        };
        for (0..8) |k| dst[o + k] = if (k < used) base32_alphabet[@intCast(bits >> @intCast(35 - 5 * k) & 31)] else '=';
        o += 8;
    }
    return dst[0..o];
}

/// src: groups of 8 alphabet characters; only the final group may end in
/// 1, 3, 4 or 6 '='; trailing bits are not checked. dst holds src.len / 8 * 5.
pub fn base32Decode(dst: []u8, src: []const u8) ?[]u8 {
    if (src.len % 8 != 0) return null;
    var g: usize = 0;
    while (g < src.len) : (g += 8) {
        const group = src[g .. g + 8];
        var body_len: usize = 8;
        while (body_len > 0 and group[body_len - 1] == '=') body_len -= 1;
        const pad = 8 - body_len;
        if (pad != 0 and g + 8 != src.len) return null;
        if (pad == 2 or pad == 5 or pad > 6) return null;
        for (group[0..body_len]) |c| if (base32_values[c] == invalid) return null;
    }
    var o: usize = 0;
    g = 0;
    while (g < src.len) : (g += 8) {
        const group = src[g .. g + 8];
        var bits: u64 = 0;
        var body_len: usize = 0;
        while (body_len < 8 and group[body_len] != '=') : (body_len += 1) bits = bits << 5 | base32_values[group[body_len]];
        const nbits = 5 * body_len;
        const nbytes = nbits / 8;
        bits >>= @intCast(nbits - 8 * nbytes);
        var k: usize = nbytes;
        while (k > 0) {
            k -= 1;
            dst[o + k] = @truncate(bits);
            bits >>= 8;
        }
        o += nbytes;
    }
    return dst[0..o];
}

const hex_digits = "0123456789abcdef";

/// Lowercase hexadecimal; dst holds 2 * src.len.
pub fn hexEncode(dst: []u8, src: []const u8) []u8 {
    for (src, 0..) |b, i| {
        dst[2 * i] = hex_digits[b >> 4];
        dst[2 * i + 1] = hex_digits[b & 15];
    }
    return dst[0 .. 2 * src.len];
}

fn hexValue(c: u8) ?u8 {
    return switch (c) {
        '0'...'9' => c - '0',
        'a'...'f' => c - 'a' + 10,
        'A'...'F' => c - 'A' + 10,
        else => null,
    };
}

/// An even number of hex digits of either case; dst holds src.len / 2.
pub fn hexDecode(dst: []u8, src: []const u8) ?[]u8 {
    if (src.len % 2 != 0) return null;
    for (src) |c| _ = hexValue(c) orelse return null;
    var i: usize = 0;
    while (i < src.len) : (i += 2) dst[i / 2] = hexValue(src[i]).? << 4 | hexValue(src[i + 1]).?;
    return dst[0 .. src.len / 2];
}
