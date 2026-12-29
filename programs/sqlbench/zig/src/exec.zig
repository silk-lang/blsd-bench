//! Script execution (spec/m3.md sections 1, 5.2 and 6): access paths through
//! the write buffer, pull-based operators, writes and transactions.

const std = @import("std");
const Io = std.Io;
const root = @import("root.zig");
const format = @import("format.zig");
const btree = @import("btree.zig");
const ast = @import("parser.zig");
const plan = @import("plan.zig");
const txn_mod = @import("txn.zig");
const Pager = @import("pager.zig").Pager;
const Table = format.Table;
const AnyRow = format.AnyRow;
const Txn = txn_mod.Txn;
const Buffer = txn_mod.Buffer;
const Diag = root.Diag;
const Error = root.Error;

pub const Out = struct {
    w: *Io.Writer,
    failed: bool = false,

    pub fn put(o: *Out, b: []const u8) void {
        o.w.writeAll(b) catch {
            o.failed = true;
        };
    }
    pub fn int(o: *Out, v: i64) void {
        var tmp: [24]u8 = undefined;
        var i: usize = tmp.len;
        var m: u64 = @abs(v);
        while (true) {
            i -= 1;
            tmp[i] = '0' + @as(u8, @intCast(m % 10));
            m /= 10;
            if (m == 0) break;
        }
        if (v < 0) {
            i -= 1;
            tmp[i] = '-';
        }
        o.put(tmp[i..]);
    }
};

/// Writes one row's values separated by `,` with a final LF.
pub fn emitValues(o: *Out, vals: []const i64) void {
    for (vals, 0..) |v, i| {
        if (i > 0) o.put(",");
        o.int(v);
    }
    o.put("\n");
}

/// Primary-key lookup through the buffer (6.1). `count` adds a found row to
/// rows_visited (access paths do, constraint lookups do not).
fn lookupTx(p: *Pager, buf: ?*Buffer, t: Table, k: i64, count: bool, d: *Diag) Error!?AnyRow {
    if (buf) |b| {
        if (b.get(k)) |r| {
            if (count) p.stats.rows_visited += 1;
            return r.*;
        }
    }
    const r = try btree.lookup(p, t, k, d);
    if (r != null and count) p.stats.rows_visited += 1;
    return r;
}

/// One table's access path (5.1) merged with its write buffer (6.1). Nothing
/// is fetched before the first pull.
const Source = struct {
    p: *Pager,
    t: Table,
    d: *Diag,
    base: union(enum) {
        lookup: i64,
        scan: btree.Scan,
        range_pending: struct { lo: i64, hi: i64 },
        range: btree.Range,
        done,
    },
    /// Set only when the buffer holds rows of this table.
    buf: ?*Buffer = null,
    new: []const i64 = &.{},
    ni: usize = 0,
    pending: ?AnyRow = null,
    base_done: bool = false,

    fn init(gpa: std.mem.Allocator, p: *Pager, tp: *const plan.TablePlan, tx: ?*Txn, d: *Diag) Error!Source {
        var s: Source = .{ .p = p, .t = tp.table, .d = d, .base = .done };
        const buf: ?*Buffer = if (tx) |x| x.buf(tp.table) else null;
        switch (tp.access) {
            .lookup => |k| {
                s.base = .{ .lookup = k };
                s.buf = buf;
                return s;
            },
            .scan => s.base = .{ .scan = try btree.Scan.init(gpa, p, tp.table) },
            .range => |r| s.base = .{ .range_pending = .{ .lo = r.lo, .hi = r.hi } },
        }
        if (buf) |b| {
            if (b.rows.count() > 0) {
                s.buf = b;
                s.new = switch (tp.access) {
                    .range => |r| b.newKeysIn(r.lo, r.hi),
                    else => b.newKeysIn(std.math.minInt(i64), std.math.maxInt(i64)),
                };
            }
        }
        return s;
    }

    fn deinit(s: *Source) void {
        if (s.base == .scan) s.base.scan.deinit();
    }

    fn baseNext(s: *Source) Error!?AnyRow {
        switch (s.base) {
            .scan => |*sc| return sc.next(s.d),
            .range_pending => |r| {
                s.base = .{ .range = try btree.Range.init(s.p, s.t, r.lo, r.hi, s.d) };
                return s.base.range.next(s.d);
            },
            .range => |*r| return r.next(s.d),
            .lookup, .done => return null,
        }
    }

    fn next(s: *Source) Error!?AnyRow {
        if (s.base == .lookup) {
            const k = s.base.lookup;
            s.base = .done;
            return lookupTx(s.p, s.buf, s.t, k, true, s.d);
        }
        const buf = s.buf orelse return s.baseNext();
        if (s.pending == null and !s.base_done) {
            s.pending = try s.baseNext();
            if (s.pending == null) s.base_done = true;
        }
        const nk: ?i64 = if (s.ni < s.new.len) s.new[s.ni] else null;
        if (s.pending) |r| {
            if (nk == null or nk.? > r[0]) {
                s.pending = null;
                return if (buf.get(r[0])) |b| b.* else r;
            }
        } else if (nk == null) return null;
        s.ni += 1;
        s.p.stats.rows_visited += 1;
        return buf.get(nk.?).?.*;
    }
};

/// A row of the pipeline: one slot per table, indexed by table id.
const JRow = [2]AnyRow;

fn val(r: *const JRow, c: plan.Col) i64 {
    return r[@backingInt(c.t)][c.c];
}

/// The rows of a SELECT before aggregation, sort and limit: the probe side
/// (or the only table) with its filters, joined with the build table.
const Rows = struct {
    drive: Source,
    filters: []const plan.Pred,
    build: ?*const std.AutoHashMapUnmanaged(i64, AnyRow),

    fn next(r: *Rows) Error!?JRow {
        while (try r.drive.next()) |row| {
            if (!plan.passes(&row, r.filters)) continue;
            var out: JRow = undefined;
            out[@backingInt(r.drive.t)] = row;
            if (r.build) |b| {
                out[@backingInt(Table.customers)] = b.get(row[1]) orelse continue;
            }
            return out;
        }
        return null;
    }
};

/// Hash map context for group keys (slices of group column values).
const KeyCtx = struct {
    pub fn hash(_: KeyCtx, k: []const i64) u64 {
        return std.hash.Wyhash.hash(0, std.mem.sliceAsBytes(k));
    }
    pub fn eql(_: KeyCtx, a: []const i64, b: []const i64) bool {
        return std.mem.eql(i64, a, b);
    }
};

const Groups = struct {
    keys: std.ArrayList([]const i64) = .empty,
    counts: std.ArrayList(u64) = .empty,
    /// items.len accumulators per group.
    accs: std.ArrayList(i64) = .empty,
};

pub const Engine = struct {
    gpa: std.mem.Allocator,
    /// Per-statement allocations (plans, group keys); reset after each one.
    arena: *std.heap.ArenaAllocator,
    sql: []const u8,
    p: *Pager,
    o: *Out,
    d: *Diag,
    /// The explicit transaction (BEGIN ... COMMIT), if any.
    txn: ?*Txn = null,
    txn_store: Txn = .{},

    pub fn deinit(e: *Engine) void {
        e.txn_store.deinit(e.gpa);
    }

    pub fn run(e: *Engine, stmts: []const ast.Stmt) Error!void {
        for (stmts) |*st| {
            defer _ = e.arena.reset(.retain_capacity);
            try e.runOne(st);
            if (e.o.failed) return e.d.fail(2, "io: cannot write stdout", .{});
        }
    }

    fn txnError(e: *Engine, off: usize) error{Failed} {
        return e.d.fail(1, "txn at {d}: invalid transaction statement", .{off});
    }

    fn runOne(e: *Engine, st: *const ast.Stmt) Error!void {
        const a = e.arena.allocator();
        switch (st.*) {
            .begin => |off| {
                if (e.txn != null) return e.txnError(off);
                e.txn_store = .{};
                e.txn = &e.txn_store;
            },
            .commit => |off| {
                const t = e.txn orelse return e.txnError(off);
                e.txn = null;
                try e.commit(t);
                t.deinit(e.gpa);
                e.txn_store = .{};
            },
            .rollback => |off| {
                const t = e.txn orelse return e.txnError(off);
                e.txn = null;
                t.deinit(e.gpa);
                e.txn_store = .{};
            },
            .select => |*s| {
                const sp = try plan.planSelect(a, e.sql, s, e.d);
                if (s.explain) {
                    plan.explain(e.o.w, &sp) catch {
                        e.o.failed = true;
                    };
                } else try e.select(&sp);
            },
            .insert, .update => {
                var auto: Txn = .{};
                defer auto.deinit(e.gpa);
                const t = e.txn orelse &auto;
                switch (st.*) {
                    .insert => |*ins| try e.insert(ins, t),
                    .update => |*u| try e.update(u, t),
                    else => unreachable,
                }
                if (e.txn == null) try e.commit(t);
            },
        }
    }

    /// Emits the rows of one access path (lookup or range) through the open
    /// transaction's write buffer, as the trace `L` and `R` operations do.
    pub fn access(e: *Engine, t: Table, acc: plan.Access) Error!void {
        const tp: plan.TablePlan = .{ .table = t, .access = acc, .filters = &.{} };
        var src = try Source.init(e.gpa, e.p, &tp, e.txn, e.d);
        defer src.deinit();
        while (try src.next()) |r| emitValues(e.o, r[0..t.cols()]);
    }

    // ------------------------------------------------------------ writes

    fn constraint(e: *Engine, off: usize) error{Failed} {
        return e.d.fail(1, "constraint at {d}: constraint violated", .{off});
    }

    fn insert(e: *Engine, ins: *const ast.Insert, t: *Txn) Error!void {
        const table = try plan.insertTable(e.sql, ins, e.d);
        for (ins.tuples) |tp| {
            if (tp.vals.len != table.cols()) return e.d.fail(1, "semantic at {d}: wrong number of values", .{tp.off});
        }
        const buf = t.buf(table);
        for (ins.tuples) |tp| {
            var row: AnyRow = @splat(0);
            @memcpy(row[0..tp.vals.len], tp.vals);
            if (row[0] < 1) return e.constraint(tp.off);
            if (table == .orders and try lookupTx(e.p, t.buf(.customers), .customers, row[1], false, e.d) == null)
                return e.constraint(tp.off);
            if (try lookupTx(e.p, buf, table, row[0], false, e.d) != null) return e.constraint(tp.off);
            try buf.put(e.gpa, row, true);
        }
    }

    fn update(e: *Engine, u: *const ast.Update, t: *Txn) Error!void {
        const up = try plan.planUpdate(e.arena.allocator(), e.sql, u, e.d);
        var rows: std.ArrayList(AnyRow) = .empty;
        defer rows.deinit(e.gpa);
        {
            var src = try Source.init(e.gpa, e.p, &up.target, t, e.d);
            defer src.deinit();
            while (try src.next()) |r| {
                if (plan.passes(&r, up.target.filters)) try rows.append(e.gpa, r);
            }
        }
        const buf = t.buf(up.table);
        for (rows.items) |r| {
            var new = r;
            for (up.sets) |sc| new[sc.c] = sc.val;
            if (up.table == .orders and new[1] != r[1] and
                try lookupTx(e.p, t.buf(.customers), .customers, new[1], false, e.d) == null)
                return e.constraint(u.off);
            try buf.put(e.gpa, new, false);
        }
    }

    /// Applies a transaction (6.4): customers then orders, ascending keys,
    /// then the milestone 2 flush. An empty buffer flushes nothing.
    fn commit(e: *Engine, t: *Txn) Error!void {
        if (t.empty()) return;
        var keys: std.ArrayList(i64) = .empty;
        defer keys.deinit(e.gpa);
        for (format.tables) |table| {
            const buf = t.buf(table);
            keys.clearRetainingCapacity();
            try keys.ensureTotalCapacity(e.gpa, buf.rows.count());
            var it = buf.rows.keyIterator();
            while (it.next()) |k| keys.appendAssumeCapacity(k.*);
            std.mem.sortUnstable(i64, keys.items, {}, std.sort.asc(i64));
            for (keys.items) |k| {
                const ent = buf.rows.getPtr(k).?;
                if (ent.new) {
                    btree.insert(e.p, table, ent.row[0..table.cols()], e.d) catch |err| switch (err) {
                        error.Duplicate => return e.d.fail(2, "format: duplicate key at commit", .{}),
                        else => |x| return x,
                    };
                } else {
                    try btree.updateInPlace(e.p, table, ent.row[0..table.cols()], e.d);
                }
            }
        }
        try e.p.flush(e.d);
    }

    // ------------------------------------------------------------ SELECT

    fn emitRow(e: *Engine, sp: *const plan.SelectPlan, r: *const JRow) void {
        for (sp.items, 0..) |it, i| {
            if (i > 0) e.o.put(",");
            e.o.int(val(r, it.col));
        }
        e.o.put("\n");
    }

    fn select(e: *Engine, sp: *const plan.SelectPlan) Error!void {
        if (sp.limit == 0) return;
        var build: std.AutoHashMapUnmanaged(i64, AnyRow) = .empty;
        defer build.deinit(e.gpa);
        if (sp.joined) {
            var src = try Source.init(e.gpa, e.p, &sp.build, e.txn, e.d);
            defer src.deinit();
            while (try src.next()) |r| {
                if (plan.passes(&r, sp.build.filters)) try build.put(e.gpa, r[0], r);
            }
        }
        var rows: Rows = .{
            .drive = try Source.init(e.gpa, e.p, &sp.drive, e.txn, e.d),
            .filters = sp.drive.filters,
            .build = if (sp.joined) &build else null,
        };
        defer rows.drive.deinit();

        if (sp.aggregating) return e.aggregate(sp, &rows);
        if (sp.sort) |keys| {
            var buf: std.ArrayList(JRow) = .empty;
            defer buf.deinit(e.gpa);
            while (try rows.next()) |r| try buf.append(e.gpa, r);
            std.mem.sortUnstable(JRow, buf.items, keys, struct {
                fn lt(ks: []const plan.SortKey, a: JRow, b: JRow) bool {
                    for (ks) |k| {
                        const x = val(&a, k.col);
                        const y = val(&b, k.col);
                        if (x != y) return if (k.desc) x > y else x < y;
                    }
                    return false;
                }
            }.lt);
            var out = buf.items;
            if (sp.limit) |n| out = out[0..@min(out.len, n)];
            for (out) |*r| e.emitRow(sp, r);
            return;
        }
        var n: u64 = 0;
        while (try rows.next()) |r| {
            e.emitRow(sp, &r);
            n += 1;
            if (sp.limit) |lim| {
                if (n >= lim) return;
            }
        }
    }

    fn aggregate(e: *Engine, sp: *const plan.SelectPlan, rows: *Rows) Error!void {
        const gpa = e.gpa;
        const a = e.arena.allocator();
        const ni = sp.items.len;
        var g: Groups = .{};
        defer {
            g.keys.deinit(gpa);
            g.counts.deinit(gpa);
            g.accs.deinit(gpa);
        }
        var index: std.HashMapUnmanaged([]const i64, u32, KeyCtx, std.hash_map.default_max_load_percentage) = .empty;
        defer index.deinit(gpa);
        const scratch = try a.alloc(i64, sp.group.len);
        if (sp.group.len == 0) {
            try g.keys.append(gpa, &.{});
            try g.counts.append(gpa, 0);
            try g.accs.appendNTimes(gpa, 0, ni);
        }
        while (try rows.next()) |r| {
            var gi: usize = 0;
            if (sp.group.len > 0) {
                for (sp.group, scratch) |c, *v| v.* = val(&r, c);
                const gop = try index.getOrPut(gpa, scratch);
                if (!gop.found_existing) {
                    gop.key_ptr.* = try a.dupe(i64, scratch);
                    gop.value_ptr.* = @intCast(g.keys.items.len);
                    try g.keys.append(gpa, gop.key_ptr.*);
                    try g.counts.append(gpa, 0);
                    try g.accs.appendNTimes(gpa, 0, ni);
                }
                gi = gop.value_ptr.*;
            }
            g.counts.items[gi] += 1;
            const acc = g.accs.items[gi * ni ..][0..ni];
            for (sp.items, acc) |it, *x| switch (it.kind) {
                .sum => {
                    const s = @addWithOverflow(x.*, val(&r, it.col));
                    if (s[1] != 0) return e.d.fail(1, "overflow at {d}: integer overflow in SUM", .{it.off});
                    x.* = s[0];
                },
                .count => x.* += 1,
                .col => {},
            };
        }

        const order = try a.alloc(u32, g.keys.items.len);
        for (order, 0..) |*x, i| x.* = @intCast(i);
        if (sp.sort) |keys| {
            const Ctx = struct {
                keys: []const plan.SortKey,
                g: *const Groups,
                ni: usize,

                fn value(c: @This(), k: plan.SortKey, gi: u32) i64 {
                    return if (k.kind == .col) c.g.keys.items[gi][k.slot] else c.g.accs.items[gi * c.ni + k.slot];
                }
                fn lt(c: @This(), x: u32, y: u32) bool {
                    for (c.keys) |k| {
                        const vx = c.value(k, x);
                        const vy = c.value(k, y);
                        if (vx != vy) return if (k.desc) vx > vy else vx < vy;
                    }
                    return false;
                }
            };
            std.mem.sortUnstable(u32, order, Ctx{ .keys = keys, .g = &g, .ni = ni }, Ctx.lt);
        }
        var out = order;
        if (sp.limit) |n| out = out[0..@min(out.len, n)];
        for (out) |gi| {
            const key = g.keys.items[gi];
            const acc = g.accs.items[gi * ni ..][0..ni];
            for (sp.items, 0..) |it, i| {
                if (i > 0) e.o.put(",");
                switch (it.kind) {
                    .col => {
                        for (sp.group, 0..) |c, j| {
                            if (c.eql(it.col)) {
                                e.o.int(key[j]);
                                break;
                            }
                        }
                    },
                    .sum => if (g.counts.items[gi] == 0) e.o.put("NULL") else e.o.int(acc[i]),
                    .count => e.o.int(acc[i]),
                }
            }
            e.o.put("\n");
        }
    }
};
