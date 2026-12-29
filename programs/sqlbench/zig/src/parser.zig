//! SQL script parser (spec/m3.md section 3). Produces an AST whose names are
//! spans into the script; resolution happens per statement (plan.zig).

const std = @import("std");
const root = @import("root.zig");
const lexer = @import("lexer.zig");
const Tok = lexer.Tok;
const Token = lexer.Token;
const Diag = root.Diag;
const Error = root.Error;

/// A name in the script.
pub const Span = struct {
    off: usize,
    len: usize,

    pub fn text(s: Span, sql: []const u8) []const u8 {
        return sql[s.off..][0..s.len];
    }
};

pub const ColRef = struct {
    qual: ?Span,
    name: Span,
    /// Offset of the first byte (the qualifier when there is one).
    pub fn off(c: ColRef) usize {
        return if (c.qual) |q| q.off else c.name.off;
    }
};

pub const ItemKind = enum { col, sum, count };
pub const Op = enum { eq, ne, lt, le, gt, ge };

/// A select-list item or an ORDER BY key. `col` is unused for COUNT(*).
pub const Item = struct {
    kind: ItemKind,
    col: ColRef = undefined,
    off: usize,
    desc: bool = false,
};

pub const Pred = struct { col: ColRef, op: Op, val: i64 };

pub const Join = struct { table: Span, a: ColRef, b: ColRef };

pub const Select = struct {
    off: usize,
    explain: bool,
    items: []Item,
    from: Span,
    join: ?Join,
    where: []Pred,
    group: []ColRef,
    order: []Item,
    limit: ?u64,
    limit_off: usize,
};

pub const Tuple = struct { off: usize, vals: []i64 };
pub const Insert = struct { off: usize, table: Span, tuples: []Tuple };
pub const Set = struct { name: Span, val: i64 };
pub const Update = struct { off: usize, table: Span, sets: []Set, where: []Pred };

pub const Stmt = union(enum) {
    select: Select,
    insert: Insert,
    update: Update,
    begin: usize,
    commit: usize,
    rollback: usize,
};

const Parser = struct {
    a: std.mem.Allocator,
    toks: []Token,
    pos: usize = 0,
    d: *Diag,

    fn peek(p: *Parser) Token {
        return p.toks[p.pos];
    }
    fn unexpected(p: *Parser) error{Failed} {
        return p.d.fail(1, "syntax at {d}: unexpected token", .{p.peek().off});
    }
    fn expect(p: *Parser, k: Tok) Error!Token {
        const t = p.peek();
        if (t.kind != k) return p.unexpected();
        p.pos += 1;
        return t;
    }
    fn eat(p: *Parser, k: Tok) bool {
        if (p.peek().kind != k) return false;
        p.pos += 1;
        return true;
    }
    fn span(p: *Parser) Error!Span {
        const t = try p.expect(.ident);
        return .{ .off = t.off, .len = t.len };
    }

    fn colref(p: *Parser) Error!ColRef {
        const a = try p.span();
        if (p.eat(.dot)) return .{ .qual = a, .name = try p.span() };
        return .{ .qual = null, .name = a };
    }

    fn lit(p: *Parser) Error!i64 {
        const neg = p.eat(.minus);
        const t = try p.expect(.int);
        if (!neg and t.mag > std.math.maxInt(i64))
            return p.d.fail(1, "range at {d}: integer literal too large", .{t.off});
        return if (neg) @bitCast(0 -% t.mag) else @intCast(t.mag);
    }

    fn aggOrCol(p: *Parser) Error!Item {
        const t = p.peek();
        switch (t.kind) {
            .kw_sum => {
                p.pos += 1;
                _ = try p.expect(.lparen);
                const c = try p.colref();
                _ = try p.expect(.rparen);
                return .{ .kind = .sum, .col = c, .off = t.off };
            },
            .kw_count => {
                p.pos += 1;
                _ = try p.expect(.lparen);
                _ = try p.expect(.star);
                _ = try p.expect(.rparen);
                return .{ .kind = .count, .off = t.off };
            },
            .ident => {
                const c = try p.colref();
                return .{ .kind = .col, .col = c, .off = c.off() };
            },
            else => return p.unexpected(),
        }
    }

    fn preds(p: *Parser) Error![]Pred {
        var out: std.ArrayList(Pred) = .empty;
        while (true) {
            const c = try p.colref();
            const op: Op = switch (p.peek().kind) {
                .eq => .eq,
                .ne => .ne,
                .lt => .lt,
                .le => .le,
                .gt => .gt,
                .ge => .ge,
                else => return p.unexpected(),
            };
            p.pos += 1;
            try out.append(p.a, .{ .col = c, .op = op, .val = try p.lit() });
            if (!p.eat(.kw_and)) return out.items;
        }
    }

    fn select(p: *Parser, off: usize, explain: bool) Error!Select {
        var items: std.ArrayList(Item) = .empty;
        while (true) {
            try items.append(p.a, try p.aggOrCol());
            if (!p.eat(.comma)) break;
        }
        _ = try p.expect(.kw_from);
        var s: Select = .{
            .off = off,
            .explain = explain,
            .items = items.items,
            .from = try p.span(),
            .join = null,
            .where = &.{},
            .group = &.{},
            .order = &.{},
            .limit = null,
            .limit_off = 0,
        };
        if (p.eat(.kw_join)) {
            const jt = try p.span();
            _ = try p.expect(.kw_on);
            const a = try p.colref();
            _ = try p.expect(.eq);
            s.join = .{ .table = jt, .a = a, .b = try p.colref() };
        }
        if (p.eat(.kw_where)) s.where = try p.preds();
        if (p.eat(.kw_group)) {
            _ = try p.expect(.kw_by);
            var g: std.ArrayList(ColRef) = .empty;
            while (true) {
                try g.append(p.a, try p.colref());
                if (!p.eat(.comma)) break;
            }
            s.group = g.items;
        }
        if (p.eat(.kw_order)) {
            _ = try p.expect(.kw_by);
            var o: std.ArrayList(Item) = .empty;
            while (true) {
                var k = try p.aggOrCol();
                if (p.eat(.kw_desc)) k.desc = true else _ = p.eat(.kw_asc);
                try o.append(p.a, k);
                if (!p.eat(.comma)) break;
            }
            s.order = o.items;
        }
        if (p.peek().kind == .kw_limit) {
            s.limit_off = p.peek().off;
            p.pos += 1;
            const t = try p.expect(.int);
            if (t.mag > std.math.maxInt(i64))
                return p.d.fail(1, "range at {d}: integer literal too large", .{t.off});
            s.limit = t.mag;
        }
        return s;
    }

    fn stmt(p: *Parser) Error!Stmt {
        const t = p.peek();
        switch (t.kind) {
            .kw_select => {
                p.pos += 1;
                return .{ .select = try p.select(t.off, false) };
            },
            .kw_explain => {
                p.pos += 1;
                const s0 = try p.expect(.kw_select);
                return .{ .select = try p.select(s0.off, true) };
            },
            .kw_insert => {
                p.pos += 1;
                _ = try p.expect(.kw_into);
                const tab = try p.span();
                _ = try p.expect(.kw_values);
                var tuples: std.ArrayList(Tuple) = .empty;
                while (true) {
                    const lp = try p.expect(.lparen);
                    var vals: std.ArrayList(i64) = .empty;
                    try vals.append(p.a, try p.lit());
                    while (p.eat(.comma)) try vals.append(p.a, try p.lit());
                    _ = try p.expect(.rparen);
                    try tuples.append(p.a, .{ .off = lp.off, .vals = vals.items });
                    if (!p.eat(.comma)) break;
                }
                return .{ .insert = .{ .off = t.off, .table = tab, .tuples = tuples.items } };
            },
            .kw_update => {
                p.pos += 1;
                const tab = try p.span();
                _ = try p.expect(.kw_set);
                var sets: std.ArrayList(Set) = .empty;
                while (true) {
                    const c = try p.span();
                    _ = try p.expect(.eq);
                    try sets.append(p.a, .{ .name = c, .val = try p.lit() });
                    if (!p.eat(.comma)) break;
                }
                const where: []Pred = if (p.eat(.kw_where)) try p.preds() else &.{};
                return .{ .update = .{ .off = t.off, .table = tab, .sets = sets.items, .where = where } };
            },
            .kw_begin => {
                p.pos += 1;
                return .{ .begin = t.off };
            },
            .kw_commit => {
                p.pos += 1;
                return .{ .commit = t.off };
            },
            .kw_rollback => {
                p.pos += 1;
                return .{ .rollback = t.off };
            },
            else => return p.unexpected(),
        }
    }
};

/// Lexes and parses a whole script. Everything is allocated in `arena`.
pub fn parseScript(arena: std.mem.Allocator, sql: []const u8, d: *Diag) Error![]Stmt {
    const toks = try lexer.lex(arena, sql, d);
    var p: Parser = .{ .a = arena, .toks = toks, .d = d };
    var out: std.ArrayList(Stmt) = .empty;
    try out.append(arena, try p.stmt());
    while (p.eat(.semi)) {
        if (p.peek().kind == .eof) break;
        try out.append(arena, try p.stmt());
    }
    _ = try p.expect(.eof);
    return out.items;
}
