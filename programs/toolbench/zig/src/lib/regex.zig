//! The basic regular expression subset of spec/full.md (sed): literals,
//! `.`, bracket sets, `^`/`$` anchors, `\(` `\)` groups, back-references
//! and `*` on single-byte nodes or back-references. Matching is leftmost,
//! by backtracking that tries the longest repetition first.
const std = @import("std");
const Allocator = std.mem.Allocator;

pub const Error = error{ Invalid, OutOfMemory };

const Kind = enum { lit, any, set, bol, eol, open, close, ref };

const Node = struct {
    kind: Kind,
    star: bool = false,
    /// lit: the byte; open/close/ref: the group number.
    v: u8 = 0,
    /// set: index into Regex.sets.
    set: u32 = 0,
};

pub const Regex = struct {
    nodes: []Node,
    sets: [][256]bool,
    groups: u8,

    pub fn deinit(r: *Regex, gpa: Allocator) void {
        gpa.free(r.nodes);
        gpa.free(r.sets);
    }

    /// Capture slots for search: 2 * (groups + 1) entries.
    pub fn slots(r: *const Regex) usize {
        return 2 * (@as(usize, r.groups) + 1);
    }

    /// The leftmost match starting at or after pos; caps[0..2] is the
    /// match and caps[2k..2k+2] group k. False when there is none.
    pub fn search(r: *const Regex, s: []const u8, pos: usize, caps: []?usize) bool {
        var st = pos;
        while (st <= s.len) : (st += 1) {
            @memset(caps, null);
            var m = Matcher{ .re = r, .s = s, .caps = caps };
            if (m.at(0, st)) |end| {
                caps[0] = st;
                caps[1] = end;
                return true;
            }
        }
        return false;
    }
};

const Matcher = struct {
    re: *const Regex,
    s: []const u8,
    caps: []?usize,

    fn one(m: *const Matcher, nd: Node, b: u8) bool {
        return switch (nd.kind) {
            .lit => b == nd.v,
            .any => true,
            else => m.re.sets[nd.set][b],
        };
    }

    fn group(m: *const Matcher, k: u8) []const u8 {
        const a = m.caps[2 * @as(usize, k)] orelse return "";
        const b = m.caps[2 * @as(usize, k) + 1] orelse return "";
        return if (b >= a) m.s[a..b] else "";
    }

    fn at(m: *Matcher, i: usize, pos: usize) ?usize {
        const nodes = m.re.nodes;
        if (i == nodes.len) return pos;
        const nd = nodes[i];
        const n = m.s.len;
        if (nd.star) {
            if (nd.kind == .ref) {
                const t = m.group(nd.v);
                if (t.len == 0) return m.at(i + 1, pos);
                var count: usize = 0;
                while (std.mem.startsWith(u8, m.s[pos + count * t.len ..], t)) count += 1;
                var k = count + 1;
                while (k > 0) {
                    k -= 1;
                    if (m.at(i + 1, pos + k * t.len)) |r| return r;
                }
                return null;
            }
            var e = pos;
            while (e < n and m.one(nd, m.s[e])) e += 1;
            var k = e + 1;
            while (k > pos) {
                k -= 1;
                if (m.at(i + 1, k)) |r| return r;
            }
            return null;
        }
        switch (nd.kind) {
            .lit, .any, .set => return if (pos < n and m.one(nd, m.s[pos])) m.at(i + 1, pos + 1) else null,
            .bol => return if (pos == 0) m.at(i + 1, pos) else null,
            .eol => return if (pos == n) m.at(i + 1, pos) else null,
            .open, .close => {
                const slot = 2 * @as(usize, nd.v) + @intFromBool(nd.kind == .close);
                const old = m.caps[slot];
                m.caps[slot] = pos;
                const r = m.at(i + 1, pos);
                if (r == null) m.caps[slot] = old;
                return r;
            },
            .ref => {
                const t = m.group(nd.v);
                return if (std.mem.startsWith(u8, m.s[pos..], t)) m.at(i + 1, pos + t.len) else null;
            },
        }
    }
};

const special_escapes = ".*[]\\^$/";

/// Compiles rx, in which `\` + delim stands for delim itself.
pub fn compile(gpa: Allocator, rx: []const u8, delim: u8) Error!Regex {
    if (rx.len == 0) return error.Invalid;
    var nodes: std.ArrayList(Node) = .empty;
    errdefer nodes.deinit(gpa);
    var sets: std.ArrayList([256]bool) = .empty;
    errdefer sets.deinit(gpa);
    var open_stack: std.ArrayList(u8) = .empty;
    defer open_stack.deinit(gpa);
    var closed: [256]bool = @splat(false);
    var ngroups: usize = 0;
    var i: usize = 0;
    const n = rx.len;
    while (i < n) {
        const c = rx[i];
        if (c == '^' and i == 0) {
            try nodes.append(gpa, .{ .kind = .bol });
            i += 1;
            continue;
        }
        if (c == '$' and i == n - 1) {
            try nodes.append(gpa, .{ .kind = .eol });
            i += 1;
            continue;
        }
        if (c == '*') {
            if (nodes.items.len > 0) {
                const prev = &nodes.items[nodes.items.len - 1];
                if (prev.kind == .close) return error.Invalid;
                if (!prev.star and (prev.kind == .lit or prev.kind == .any or prev.kind == .set or prev.kind == .ref)) {
                    prev.star = true;
                    i += 1;
                    continue;
                }
            }
            try nodes.append(gpa, .{ .kind = .lit, .v = c });
            i += 1;
            continue;
        }
        if (c == '\\') {
            if (i + 1 >= n) return error.Invalid;
            const d = rx[i + 1];
            i += 2;
            if (d == delim) {
                try nodes.append(gpa, .{ .kind = .lit, .v = d });
            } else if (d == '(') {
                ngroups += 1;
                if (ngroups > 255) return error.Invalid;
                try open_stack.append(gpa, @intCast(ngroups));
                try nodes.append(gpa, .{ .kind = .open, .v = @intCast(ngroups) });
            } else if (d == ')') {
                const k = open_stack.pop() orelse return error.Invalid;
                closed[k] = true;
                try nodes.append(gpa, .{ .kind = .close, .v = k });
            } else if (d >= '1' and d <= '9') {
                if (!closed[d - '0']) return error.Invalid;
                try nodes.append(gpa, .{ .kind = .ref, .v = d - '0' });
            } else if (std.mem.indexOfScalar(u8, special_escapes, d) != null) {
                try nodes.append(gpa, .{ .kind = .lit, .v = d });
            } else return error.Invalid;
            continue;
        }
        if (c == '[') {
            i += 1;
            var neg = false;
            if (i < n and rx[i] == '^') {
                neg = true;
                i += 1;
            }
            var members: [256]bool = @splat(false);
            var first = true;
            while (true) {
                if (i >= n) return error.Invalid;
                var b = rx[i];
                if (b == ']' and !first) {
                    i += 1;
                    break;
                }
                first = false;
                if (b == '\\' and i + 1 < n and rx[i + 1] == delim) {
                    b = delim;
                    i += 1;
                }
                if (i + 2 < n and rx[i + 1] == '-' and rx[i + 2] != ']') {
                    var e = rx[i + 2];
                    var step: usize = 3;
                    if (e == '\\' and i + 3 < n and rx[i + 3] == delim) {
                        e = delim;
                        step = 4;
                    }
                    if (e < b) return error.Invalid;
                    for (b..@as(usize, e) + 1) |x| members[x] = true;
                    i += step;
                } else {
                    members[b] = true;
                    i += 1;
                }
            }
            var table: [256]bool = undefined;
            for (&table, members) |*t, mbr| t.* = mbr != neg;
            try sets.append(gpa, table);
            try nodes.append(gpa, .{ .kind = .set, .set = @intCast(sets.items.len - 1) });
            continue;
        }
        try nodes.append(gpa, .{ .kind = if (c == '.') .any else .lit, .v = c });
        i += 1;
    }
    if (open_stack.items.len > 0) return error.Invalid;
    return .{
        .nodes = try nodes.toOwnedSlice(gpa),
        .sets = try sets.toOwnedSlice(gpa),
        .groups = @intCast(ngroups),
    };
}
