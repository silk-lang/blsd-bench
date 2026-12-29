//! Resolution and planning (spec/m3.md sections 4 and 5).

const std = @import("std");
const root = @import("root.zig");
const format = @import("format.zig");
const ast = @import("parser.zig");
const Table = format.Table;
const Diag = root.Diag;
const Error = root.Error;
const ItemKind = ast.ItemKind;
pub const Op = ast.Op;

const customer_cols = [_][]const u8{ "id", "region" };
const order_cols = [_][]const u8{ "id", "customer_id", "day", "amount_cents", "status" };

fn columnsOf(t: Table) []const []const u8 {
    return switch (t) {
        .customers => &customer_cols,
        .orders => &order_cols,
    };
}

fn tableNamed(name: []const u8) ?Table {
    if (std.ascii.eqlIgnoreCase(name, "customers")) return .customers;
    if (std.ascii.eqlIgnoreCase(name, "orders")) return .orders;
    return null;
}

fn columnIndex(t: Table, name: []const u8) ?u8 {
    for (columnsOf(t), 0..) |c, i| {
        if (std.ascii.eqlIgnoreCase(name, c)) return @intCast(i);
    }
    return null;
}

/// A resolved column: table and column index.
pub const Col = struct {
    t: Table,
    c: u8,

    pub fn eql(a: Col, b: Col) bool {
        return a.t == b.t and a.c == b.c;
    }
};

pub const Pred = struct { col: Col, op: Op, val: i64 };

pub fn passes(row: *const format.AnyRow, filters: []const Pred) bool {
    for (filters) |p| {
        const v = row[p.col.c];
        const ok = switch (p.op) {
            .eq => v == p.val,
            .ne => v != p.val,
            .lt => v < p.val,
            .le => v <= p.val,
            .gt => v > p.val,
            .ge => v >= p.val,
        };
        if (!ok) return false;
    }
    return true;
}

pub const Access = union(enum) {
    scan,
    lookup: i64,
    range: struct { lo: i64, hi: i64 },
};

/// One table's access path and the predicates evaluated on its rows.
pub const TablePlan = struct {
    table: Table,
    access: Access,
    filters: []const Pred,
};

/// A resolved select-list item. `col` is unused for COUNT(*).
pub const Item = struct {
    kind: ItemKind,
    col: Col = undefined,
    off: usize,

    fn sameAgg(a: Item, kind: ItemKind, col: Col) bool {
        return a.kind == kind and (kind == .count or a.col.eql(col));
    }
};

/// A sort key. With aggregation, `slot` is the group column position for a
/// column key and the item index for an aggregate key.
pub const SortKey = struct {
    kind: ItemKind,
    col: Col,
    desc: bool,
    slot: usize = 0,
};

pub const SelectPlan = struct {
    driving: Table,
    joined: bool,
    drive: TablePlan,
    build: TablePlan,
    items: []Item,
    group: []Col,
    aggregating: bool,
    aggs: usize,
    sort: ?[]SortKey,
    limit: ?u64,
};

fn tableOf(sql: []const u8, s: ast.Span, d: *Diag) Error!Table {
    return tableNamed(s.text(sql)) orelse d.fail(1, "unknown_table at {d}: no such table", .{s.off});
}

fn resolveCol(sql: []const u8, c: ast.ColRef, tables: []const Table, d: *Diag) Error!Col {
    const name = c.name.text(sql);
    if (c.qual) |q| {
        const t = tableNamed(q.text(sql)) orelse return d.fail(1, "unknown_table at {d}: no such table", .{q.off});
        if (std.mem.indexOfScalar(Table, tables, t) == null)
            return d.fail(1, "unknown_table at {d}: table not in FROM", .{q.off});
        const ci = columnIndex(t, name) orelse return d.fail(1, "unknown_column at {d}: no such column", .{c.name.off});
        return .{ .t = t, .c = ci };
    }
    var hit: ?Col = null;
    for (tables) |t| {
        if (columnIndex(t, name)) |ci| {
            if (hit != null) return d.fail(1, "ambiguous_column at {d}: ambiguous column", .{c.off()});
            hit = .{ .t = t, .c = ci };
        }
    }
    return hit orelse d.fail(1, "unknown_column at {d}: no such column", .{c.off()});
}

fn isCol(sql: []const u8, c: ast.ColRef, q: []const u8, n: []const u8) bool {
    const qq = c.qual orelse return false;
    return std.ascii.eqlIgnoreCase(qq.text(sql), q) and std.ascii.eqlIgnoreCase(c.name.text(sql), n);
}

fn semantic(d: *Diag, off: usize) error{Failed} {
    return d.fail(1, "semantic at {d}: invalid query", .{off});
}

fn containsCol(cols: []const Col, c: Col) bool {
    for (cols) |x| if (x.eql(c)) return true;
    return false;
}

fn indexOfCol(cols: []const Col, c: Col) usize {
    for (cols, 0..) |x, i| if (x.eql(c)) return i;
    unreachable;
}

/// Access path and filters for `table` from the WHERE predicates (5.1).
pub fn accessFor(a: std.mem.Allocator, table: Table, preds: []const Pred) Error!TablePlan {
    const min = std.math.minInt(i64);
    const max = std.math.maxInt(i64);
    var lo: i64 = min;
    var hi: i64 = max;
    var narrowed = false;
    var nf: usize = 0;
    for (preds) |p| {
        if (p.col.t != table) continue;
        nf += 1;
        if (p.col.c != 0) continue;
        const k = p.val;
        switch (p.op) {
            .eq => {
                lo = @max(lo, k);
                hi = @min(hi, k);
                narrowed = true;
            },
            .ge => {
                lo = @max(lo, k);
                narrowed = true;
            },
            .gt => {
                narrowed = true;
                if (k == max) {
                    lo = max;
                    hi = min;
                } else lo = @max(lo, k + 1);
            },
            .le => {
                hi = @min(hi, k);
                narrowed = true;
            },
            .lt => {
                narrowed = true;
                if (k == min) {
                    lo = max;
                    hi = min;
                } else hi = @min(hi, k - 1);
            },
            .ne => {},
        }
    }
    const filters = try a.alloc(Pred, nf);
    var j: usize = 0;
    for (preds) |p| {
        if (p.col.t != table) continue;
        filters[j] = p;
        j += 1;
    }
    const access: Access = if (!narrowed) .scan else if (lo == hi) .{ .lookup = lo } else .{ .range = .{ .lo = lo, .hi = hi } };
    return .{ .table = table, .access = access, .filters = filters };
}

/// Resolves (4.1) and plans (5) a SELECT. Allocations go to `a` (an arena).
pub fn planSelect(a: std.mem.Allocator, sql: []const u8, s: *const ast.Select, d: *Diag) Error!SelectPlan {
    // 1. Tables.
    const driving = try tableOf(sql, s.from, d);
    var tables_buf: [2]Table = .{ driving, undefined };
    var tables: []const Table = tables_buf[0..1];
    if (s.join) |j| {
        const jt = try tableOf(sql, j.table, d);
        if (!(driving == .orders and jt == .customers)) return semantic(d, j.table.off);
        tables_buf[1] = jt;
        tables = tables_buf[0..2];
        // 2. Join condition.
        const ok = (isCol(sql, j.a, "orders", "customer_id") and isCol(sql, j.b, "customers", "id")) or
            (isCol(sql, j.b, "orders", "customer_id") and isCol(sql, j.a, "customers", "id"));
        if (!ok) return semantic(d, j.a.off());
    }
    // 3. Column references in source order.
    const items = try a.alloc(Item, s.items.len);
    var naggs: usize = 0;
    for (s.items, items) |it, *r| {
        r.* = .{ .kind = it.kind, .off = it.off };
        if (it.kind != .count) r.col = try resolveCol(sql, it.col, tables, d);
        if (it.kind != .col) naggs += 1;
    }
    if (s.join) |j| {
        _ = try resolveCol(sql, j.a, tables, d);
        _ = try resolveCol(sql, j.b, tables, d);
    }
    const where = try a.alloc(Pred, s.where.len);
    for (s.where, where) |p, *r| r.* = .{ .col = try resolveCol(sql, p.col, tables, d), .op = p.op, .val = p.val };
    const group = try a.alloc(Col, s.group.len);
    for (s.group, group) |g, *r| r.* = try resolveCol(sql, g, tables, d);
    const order = try a.alloc(Item, s.order.len);
    for (s.order, order) |k, *r| {
        r.* = .{ .kind = k.kind, .off = k.off };
        if (k.kind != .count) r.col = try resolveCol(sql, k.col, tables, d);
    }
    // 4. Grouping.
    if (group.len > 0) {
        for (items) |it| {
            if (it.kind == .col and !containsCol(group, it.col)) return semantic(d, it.off);
        }
    } else if (naggs > 0) {
        for (items) |it| {
            if (it.kind == .col) return semantic(d, it.off);
        }
    }
    const agg_only = naggs > 0 and group.len == 0;
    // 5. Ordering.
    for (order) |k| {
        if (agg_only) return semantic(d, k.off);
        if (k.kind != .col) {
            for (items) |it| {
                if (it.sameAgg(k.kind, k.col)) break;
            } else return semantic(d, k.off);
        } else if (group.len > 0 and !containsCol(group, k.col)) return semantic(d, k.off);
    }
    // 6. LIMIT.
    if (s.limit != null and order.len == 0) return semantic(d, s.limit_off);

    const aggregating = naggs > 0 or group.len > 0;
    var plan: SelectPlan = .{
        .driving = driving,
        .joined = s.join != null,
        .drive = try accessFor(a, driving, where),
        .build = undefined,
        .items = items,
        .group = group,
        .aggregating = aggregating,
        .aggs = naggs,
        .sort = null,
        .limit = s.limit,
    };
    if (plan.joined) plan.build = try accessFor(a, .customers, where);

    if (order.len > 0) {
        const driving_id: Col = .{ .t = driving, .c = 0 };
        const k0 = order[0];
        const elide = !aggregating and k0.kind == .col and k0.col.eql(driving_id) and !s.order[0].desc;
        if (!elide) {
            var keys: std.ArrayList(SortKey) = .empty;
            var explicit_cols: std.ArrayList(Col) = .empty;
            for (order, s.order) |k, src| {
                var key: SortKey = .{ .kind = k.kind, .col = k.col, .desc = src.desc };
                if (k.kind == .count) key.col = driving_id;
                if (k.kind == .col) try explicit_cols.append(a, k.col);
                if (aggregating) {
                    if (k.kind == .col) {
                        key.slot = indexOfCol(group, k.col);
                    } else {
                        for (items, 0..) |it, i| {
                            if (it.sameAgg(k.kind, k.col)) {
                                key.slot = i;
                                break;
                            }
                        }
                    }
                }
                try keys.append(a, key);
            }
            if (aggregating) {
                for (group, 0..) |g, gi| {
                    if (!containsCol(explicit_cols.items, g))
                        try keys.append(a, .{ .kind = .col, .col = g, .desc = false, .slot = gi });
                }
            } else if (!containsCol(explicit_cols.items, driving_id)) {
                try keys.append(a, .{ .kind = .col, .col = driving_id, .desc = false });
            }
            plan.sort = keys.items;
        }
    }
    return plan;
}

fn writeAccess(w: *std.Io.Writer, tp: *const TablePlan) std.Io.Writer.Error!void {
    switch (tp.access) {
        .scan => try w.writeAll("scan"),
        .lookup => |k| try w.print("lookup {d}", .{k}),
        .range => |r| try w.print("range {d} {d}", .{ r.lo, r.hi }),
    }
    if (tp.filters.len > 0) try w.print(" filter {d}", .{tp.filters.len});
    try w.writeAll("\n");
}

/// The EXPLAIN text (5).
pub fn explain(w: *std.Io.Writer, p: *const SelectPlan) std.Io.Writer.Error!void {
    if (p.joined) {
        try w.writeAll("build customers ");
        try writeAccess(w, &p.build);
        try w.writeAll("probe orders ");
        try writeAccess(w, &p.drive);
    } else {
        try w.print("from {s} ", .{p.driving.name()});
        try writeAccess(w, &p.drive);
    }
    if (p.aggregating) try w.print("aggregate keys={d} aggs={d}\n", .{ p.group.len, p.aggs });
    if (p.sort) |keys| try w.print("sort keys={d}\n", .{keys.len});
    if (p.limit) |n| try w.print("limit {d}\n", .{n});
    try w.print("output columns={d}\n", .{p.items.len});
}

pub const SetCol = struct { c: u8, val: i64 };

pub const UpdatePlan = struct {
    table: Table,
    sets: []SetCol,
    target: TablePlan,
};

/// Resolves (4.2) and plans (6.3) an UPDATE.
pub fn planUpdate(a: std.mem.Allocator, sql: []const u8, u: *const ast.Update, d: *Diag) Error!UpdatePlan {
    const table = try tableOf(sql, u.table, d);
    const sets = try a.alloc(SetCol, u.sets.len);
    for (u.sets, sets, 0..) |sc, *r, i| {
        const ci = columnIndex(table, sc.name.text(sql)) orelse
            return d.fail(1, "unknown_column at {d}: no such column", .{sc.name.off});
        if (ci == 0) return semantic(d, sc.name.off);
        for (sets[0..i]) |prev| {
            if (prev.c == ci) return semantic(d, sc.name.off);
        }
        r.* = .{ .c = ci, .val = sc.val };
    }
    const where = try a.alloc(Pred, u.where.len);
    const tables = [_]Table{table};
    for (u.where, where) |p, *r| r.* = .{ .col = try resolveCol(sql, p.col, &tables, d), .op = p.op, .val = p.val };
    return .{ .table = table, .sets = sets, .target = try accessFor(a, table, where) };
}

pub fn insertTable(sql: []const u8, ins: *const ast.Insert, d: *Diag) Error!Table {
    return tableOf(sql, ins.table, d);
}
