//! SQL lexer (spec/m1.md section 4.1, spec/m3.md section 2).

const std = @import("std");
const root = @import("root.zig");
const Diag = root.Diag;
const Error = root.Error;

pub const Tok = enum {
    eof,
    ident,
    int,
    comma,
    lparen,
    rparen,
    star,
    semi,
    eq,
    ne,
    lt,
    le,
    gt,
    ge,
    minus,
    dot,
    kw_select,
    kw_from,
    kw_where,
    kw_and,
    kw_group,
    kw_by,
    kw_order,
    kw_asc,
    kw_sum,
    kw_count,
    kw_desc,
    kw_join,
    kw_on,
    kw_limit,
    kw_insert,
    kw_into,
    kw_values,
    kw_update,
    kw_set,
    kw_begin,
    kw_commit,
    kw_rollback,
    kw_explain,
};

pub const Token = struct {
    kind: Tok,
    off: usize,
    len: usize = 0,
    mag: u64 = 0,
};

const keywords = [_]struct { []const u8, Tok }{
    .{ "select", .kw_select },     .{ "from", .kw_from },       .{ "where", .kw_where },
    .{ "and", .kw_and },           .{ "group", .kw_group },     .{ "by", .kw_by },
    .{ "order", .kw_order },       .{ "asc", .kw_asc },         .{ "sum", .kw_sum },
    .{ "count", .kw_count },       .{ "desc", .kw_desc },       .{ "join", .kw_join },
    .{ "on", .kw_on },             .{ "limit", .kw_limit },     .{ "insert", .kw_insert },
    .{ "into", .kw_into },         .{ "values", .kw_values },   .{ "update", .kw_update },
    .{ "set", .kw_set },           .{ "begin", .kw_begin },     .{ "commit", .kw_commit },
    .{ "rollback", .kw_rollback }, .{ "explain", .kw_explain },
};

fn isAlpha(c: u8) bool {
    return std.ascii.isAlphabetic(c) or c == '_';
}

pub fn lex(gpa: std.mem.Allocator, sql: []const u8, d: *Diag) Error![]Token {
    var toks: std.ArrayList(Token) = .empty;
    errdefer toks.deinit(gpa);
    var i: usize = 0;
    while (true) {
        while (i < sql.len and (sql[i] == ' ' or sql[i] == '\t' or sql[i] == '\r' or sql[i] == '\n')) i += 1;
        var t: Token = .{ .kind = .eof, .off = i };
        if (i == sql.len) {
            try toks.append(gpa, t);
            return toks.toOwnedSlice(gpa);
        }
        const c = sql[i];
        if (isAlpha(c)) {
            while (i < sql.len and (isAlpha(sql[i]) or std.ascii.isDigit(sql[i]))) i += 1;
            t.kind = .ident;
            for (keywords) |kw| {
                if (std.ascii.eqlIgnoreCase(sql[t.off..i], kw[0])) t.kind = kw[1];
            }
        } else if (std.ascii.isDigit(c)) {
            var over = false;
            while (i < sql.len and std.ascii.isDigit(sql[i])) : (i += 1) {
                const dig: u64 = sql[i] - '0';
                if (t.mag > (@as(u64, std.math.maxInt(i64)) + 1 - dig) / 10) over = true;
                if (!over) t.mag = t.mag * 10 + dig;
            }
            if (over) return d.fail(1, "range at {d}: integer literal too large", .{t.off});
            t.kind = .int;
        } else {
            i += 1;
            const next: u8 = if (i < sql.len) sql[i] else 0;
            t.kind = switch (c) {
                ',' => .comma,
                '(' => .lparen,
                ')' => .rparen,
                '*' => .star,
                ';' => .semi,
                '=' => .eq,
                '-' => .minus,
                '.' => .dot,
                '!' => if (next == '=') blk: {
                    i += 1;
                    break :blk .ne;
                } else return d.fail(1, "lex at {d}: unexpected character", .{t.off}),
                '<' => if (next == '=') blk: {
                    i += 1;
                    break :blk .le;
                } else if (next == '>') blk: {
                    i += 1;
                    break :blk .ne;
                } else .lt,
                '>' => if (next == '=') blk: {
                    i += 1;
                    break :blk .ge;
                } else .gt,
                else => return d.fail(1, "lex at {d}: unexpected character", .{t.off}),
            };
        }
        t.len = i - t.off;
        try toks.append(gpa, t);
    }
}
