//! sed [-n] SCRIPT [FILE] (spec/full.md section 7): p d q = and s with
//! line-number, `$` and regular-expression addresses.
const std = @import("std");
const diag = @import("../lib/diag.zig");
const lines = @import("../lib/lines.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const regex = @import("../lib/regex.zig");
const stream = @import("../lib/stream.zig");

const gpa = diag.gpa;

const Addr = union(enum) { num: u64, last, re: regex.Regex };

/// A replacement part: literal bytes, or a group (0 is the whole match).
const Part = union(enum) { lit: []const u8, group: u8 };

const Subst = struct { re: regex.Regex, repl: []Part, global: bool, print: bool, nth: u64 };

const Cmd = struct {
    a1: ?Addr = null,
    a2: ?Addr = null,
    neg: bool = false,
    active: bool = false,
    op: u8 = 0,
    subst: ?Subst = null,
};

const Invalid = error{Invalid};

const Parser = struct {
    s: []const u8,
    i: usize = 0,

    fn blanks(p: *Parser) void {
        while (p.i < p.s.len and (p.s[p.i] == ' ' or p.s[p.i] == '\t')) p.i += 1;
    }

    /// The text up to the next unescaped d (which is consumed).
    fn delimited(p: *Parser, d: u8) Invalid![]const u8 {
        const start = p.i;
        var j = p.i;
        while (true) {
            if (j >= p.s.len or p.s[j] == '\n') return error.Invalid;
            if (p.s[j] == '\\') {
                if (j + 1 >= p.s.len or p.s[j + 1] == '\n') return error.Invalid;
                j += 2;
                continue;
            }
            if (p.s[j] == d) {
                p.i = j + 1;
                return p.s[start..j];
            }
            j += 1;
        }
    }

    fn compile(body: []const u8, d: u8) Invalid!regex.Regex {
        return regex.compile(gpa, body, d) catch |e| switch (e) {
            error.OutOfMemory => diag.oom(),
            error.Invalid => error.Invalid,
        };
    }

    fn addr(p: *Parser) Invalid!?Addr {
        const s = p.s;
        if (p.i < s.len and s[p.i] >= '0' and s[p.i] <= '9') {
            var j = p.i;
            while (j < s.len and s[j] >= '0' and s[j] <= '9') j += 1;
            const v = numconv.parseCount(s[p.i..j]) orelse return error.Invalid;
            p.i = j;
            return .{ .num = v };
        }
        if (p.i < s.len and s[p.i] == '$') {
            p.i += 1;
            return .last;
        }
        if (p.i < s.len and s[p.i] == '/') {
            p.i += 1;
            const body = try p.delimited('/');
            return .{ .re = try compile(body, '/') };
        }
        return null;
    }
};

fn parseRepl(r: []const u8, d: u8, ngroups: u8) Invalid![]Part {
    var parts: std.ArrayList(Part) = .empty;
    var lit: std.ArrayList(u8) = .empty;
    var i: usize = 0;
    while (i < r.len) {
        const c = r[i];
        if (c == '\\') {
            const e = r[i + 1];
            i += 2;
            if (e == d) {
                lit.append(gpa, e) catch diag.oom();
            } else if (e == 'n') {
                lit.append(gpa, '\n') catch diag.oom();
            } else if (e == '&' or e == '\\') {
                lit.append(gpa, e) catch diag.oom();
            } else if (e >= '1' and e <= '9') {
                if (e - '0' > ngroups) return error.Invalid;
                parts.append(gpa, .{ .lit = lit.toOwnedSlice(gpa) catch diag.oom() }) catch diag.oom();
                parts.append(gpa, .{ .group = e - '0' }) catch diag.oom();
            } else return error.Invalid;
            continue;
        }
        if (c == '&') {
            parts.append(gpa, .{ .lit = lit.toOwnedSlice(gpa) catch diag.oom() }) catch diag.oom();
            parts.append(gpa, .{ .group = 0 }) catch diag.oom();
        } else lit.append(gpa, c) catch diag.oom();
        i += 1;
    }
    parts.append(gpa, .{ .lit = lit.toOwnedSlice(gpa) catch diag.oom() }) catch diag.oom();
    return parts.toOwnedSlice(gpa) catch diag.oom();
}

fn parseScript(script: []const u8) Invalid![]Cmd {
    var cmds: std.ArrayList(Cmd) = .empty;
    var p = Parser{ .s = script };
    const s = script;
    const n = s.len;
    while (true) {
        p.blanks();
        if (p.i >= n) break;
        if (s[p.i] == ';' or s[p.i] == '\n') {
            p.i += 1;
            continue;
        }
        var c = Cmd{};
        c.a1 = try p.addr();
        if (c.a1 != null and p.i < n and s[p.i] == ',') {
            p.i += 1;
            c.a2 = (try p.addr()) orelse return error.Invalid;
        }
        p.blanks();
        if (p.i < n and s[p.i] == '!') {
            c.neg = true;
            p.i += 1;
            p.blanks();
        }
        if (p.i >= n) return error.Invalid;
        const k = s[p.i];
        p.i += 1;
        switch (k) {
            'p', 'd', 'q', '=' => c.op = k,
            's' => {
                if (p.i >= n or s[p.i] == '\\' or s[p.i] == '\n') return error.Invalid;
                const d = s[p.i];
                p.i += 1;
                const body = try p.delimited(d);
                const rbody = try p.delimited(d);
                const re = try Parser.compile(body, d);
                const repl = try parseRepl(rbody, d, re.groups);
                var sub = Subst{ .re = re, .repl = repl, .global = false, .print = false, .nth = 0 };
                while (p.i < n and std.mem.indexOfScalar(u8, " \t;\n", s[p.i]) == null) {
                    const f = s[p.i];
                    if (f == 'g' and !sub.global) {
                        sub.global = true;
                        p.i += 1;
                    } else if (f == 'p' and !sub.print) {
                        sub.print = true;
                        p.i += 1;
                    } else if (f >= '0' and f <= '9' and sub.nth == 0) {
                        var j = p.i;
                        while (j < n and s[j] >= '0' and s[j] <= '9') j += 1;
                        const v = numconv.parseCount(s[p.i..j]) orelse return error.Invalid;
                        if (v == 0) return error.Invalid;
                        sub.nth = v;
                        p.i = j;
                    } else return error.Invalid;
                }
                if (sub.nth == 0) sub.nth = 1;
                c.op = 's';
                c.subst = sub;
            },
            else => return error.Invalid,
        }
        p.blanks();
        if (p.i < n and s[p.i] != ';' and s[p.i] != '\n') return error.Invalid;
        cmds.append(gpa, c) catch diag.oom();
    }
    return cmds.toOwnedSlice(gpa) catch diag.oom();
}

var owed = false;

fn emit(b: []const u8) void {
    if (owed) {
        stream.byte('\n');
        owed = false;
    }
    stream.write(b);
}

fn emitPs(ps: []const u8, has_nl: bool) void {
    emit(ps);
    if (has_nl) stream.byte('\n') else owed = true;
}

var caps_buf: std.ArrayList(?usize) = .empty;

fn caps(re: *const regex.Regex) []?usize {
    caps_buf.resize(gpa, re.slots()) catch diag.oom();
    return caps_buf.items;
}

/// Applies s to ps; the result is in out when it returns true.
fn substitute(ps: []const u8, sub: *const Subst, out: *std.ArrayList(u8)) bool {
    out.clearRetainingCapacity();
    var copied: usize = 0;
    var pos: usize = 0;
    var count: u64 = 0;
    var did = false;
    const cp = caps(&sub.re);
    while (pos <= ps.len) {
        if (!sub.re.search(ps, pos, cp)) break;
        const s0 = cp[0].?;
        const e0 = cp[1].?;
        count += 1;
        if (count == sub.nth or (sub.global and count > sub.nth)) {
            out.appendSlice(gpa, ps[copied..s0]) catch diag.oom();
            for (sub.repl) |part| switch (part) {
                .lit => |l| out.appendSlice(gpa, l) catch diag.oom(),
                .group => |g| {
                    const a = cp[2 * @as(usize, g)];
                    const b = cp[2 * @as(usize, g) + 1];
                    if (a != null and b != null and b.? >= a.?) out.appendSlice(gpa, ps[a.?..b.?]) catch diag.oom();
                },
            };
            copied = e0;
            did = true;
            if (!sub.global) break;
        }
        pos = if (e0 == s0) e0 + 1 else e0;
    }
    if (!did) return false;
    out.appendSlice(gpa, ps[copied..]) catch diag.oom();
    return true;
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var quiet = false;
    while (o.next("n") catch return 2) |_| quiet = true;
    const ops = o.operands();
    if (ops.len < 1) return diag.usageMsg("missing operand");
    if (ops.len > 2) return diag.usage("extra operand: ", ops[2]);
    const cmds = parseScript(ops[0]) catch return diag.usageMsg("invalid script");
    const op = if (ops.len > 1) ops[1] else "-";
    var data: std.ArrayList(u8) = .empty;
    defer data.deinit(gpa);
    stream.readOperand(op, &data) catch |e| {
        diag.fileError(op, e);
        return 2;
    };
    var ps: std.ArrayList(u8) = .empty;
    var tmp: std.ArrayList(u8) = .empty;
    var it = lines.Splitter.init(data.items);
    var lineno: u64 = 0;
    var numbuf: [20]u8 = undefined;
    while (it.next()) |raw| {
        lineno += 1;
        const last = it.pos >= data.items.len;
        const has_nl = raw.len > 0 and raw[raw.len - 1] == '\n';
        ps.clearRetainingCapacity();
        ps.appendSlice(gpa, lines.content(raw)) catch diag.oom();
        var stop = false;
        var deleted = false;
        for (cmds) |*c| {
            var sel: bool = undefined;
            if (c.a1 == null) {
                sel = true;
            } else if (c.a2 == null) {
                sel = match(&c.a1.?, ps.items, lineno, last, false);
            } else if (c.active) {
                sel = true;
                if (match(&c.a2.?, ps.items, lineno, last, true)) c.active = false;
            } else if (match(&c.a1.?, ps.items, lineno, last, false)) {
                sel = true;
                c.active = switch (c.a2.?) {
                    .num => |v| !(v <= lineno),
                    else => true,
                };
            } else sel = false;
            if (c.neg) sel = !sel;
            if (!sel) continue;
            switch (c.op) {
                'p' => emitPs(ps.items, has_nl),
                '=' => {
                    emit(numconv.formatU64(lineno, &numbuf));
                    stream.byte('\n');
                },
                'd' => {
                    deleted = true;
                    break;
                },
                'q' => {
                    stop = true;
                    break;
                },
                else => {
                    const sub = &c.subst.?;
                    if (substitute(ps.items, sub, &tmp)) {
                        std.mem.swap(std.ArrayList(u8), &ps, &tmp);
                        if (sub.print) emitPs(ps.items, has_nl);
                    }
                },
            }
        }
        if (!deleted and !quiet) emitPs(ps.items, has_nl);
        if (stop) break;
    }
    return 0;
}

fn match(a: *const Addr, ps: []const u8, lineno: u64, last: bool, ending: bool) bool {
    return switch (a.*) {
        .num => |v| if (ending) lineno >= v else lineno == v,
        .last => last,
        .re => |*re| re.search(ps, 0, caps(re)),
    };
}
