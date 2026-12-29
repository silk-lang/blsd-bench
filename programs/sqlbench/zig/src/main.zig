//! Thin CLI over the sqlb module (spec/m2.md section 1).

const std = @import("std");
const Io = std.Io;
const sqlb = @import("sqlb");
const Pager = sqlb.pager.Pager;
const Table = sqlb.format.Table;

const usage = "usage: sqlb [--stats] load DB CUSTOMERS_CSV ORDERS_CSV | append DB TABLE CSV | query DB SCRIPT | " ++
    "get DB TABLE KEY | range DB TABLE LO HI | check DB | trace DB TRACE [LATFILE]";

fn finish(io: Io, d: *const sqlb.Diag) noreturn {
    var buf: [512]u8 = undefined;
    const line = std.fmt.bufPrint(&buf, "error: {s}\n", .{d.msg()}) catch "error: message too long\n";
    Io.File.stderr().writeStreamingAll(io, line) catch {};
    std.process.exit(d.code);
}

fn usageError(io: Io, d: *sqlb.Diag) noreturn {
    _ = d.fail(2, usage, .{}) catch {};
    finish(io, d);
}

fn parseTable(io: Io, d: *sqlb.Diag, s: []const u8) Table {
    return Table.parse(s) orelse usageError(io, d);
}

fn key(io: Io, d: *sqlb.Diag, s: []const u8) i64 {
    return sqlb.trace.parseKey(s) orelse usageError(io, d);
}

/// Unwraps a result or reports the Diag and exits.
fn ok(io: Io, d: *const sqlb.Diag, r: anytype) @typeInfo(@TypeOf(r)).error_union.payload {
    return r catch |e| switch (e) {
        error.Failed => finish(io, d),
        error.OutOfMemory => {
            Io.File.stderr().writeStreamingAll(io, "error: io: out of memory\n") catch {};
            std.process.exit(2);
        },
    };
}

/// Writes one decimal duration per line (spec/m4.md section 2.5).
fn writeLatencies(io: Io, path: []const u8, lat: []const u64, d: *sqlb.Diag) sqlb.Error!void {
    const f = Io.Dir.cwd().createFile(io, path, .{}) catch return d.fail(2, "io: cannot write {s}", .{path});
    defer f.close(io);
    var buf: [65536]u8 = undefined;
    var fw = f.writerStreaming(io, &buf);
    for (lat) |v| fw.interface.print("{d}\n", .{v}) catch return d.fail(2, "io: cannot write {s}", .{path});
    fw.interface.flush() catch return d.fail(2, "io: cannot write {s}", .{path});
}

pub fn main(init: std.process.Init) !void {
    const gpa = init.gpa;
    const io = init.io;
    const all = try init.minimal.args.toSlice(init.arena.allocator());
    var d: sqlb.Diag = .{};
    var out_buf: [65536]u8 = undefined;
    var out_file = Io.File.stdout().writerStreaming(io, &out_buf);
    const w = &out_file.interface;

    var args = all[1..];
    const stats = args.len > 0 and std.mem.eql(u8, args[0], "--stats");
    if (stats) args = args[1..];
    if (args.len == 0) usageError(io, &d);
    const cmd = args[0];

    var pager: Pager = undefined;
    var o: sqlb.exec.Out = .{ .w = w };
    if (std.mem.eql(u8, cmd, "load") and args.len == 4) {
        pager = ok(io, &d, Pager.create(gpa, io, args[1], &d));
        ok(io, &d, sqlb.csv.insertCsv(gpa, io, &pager, .customers, args[2], &d));
        ok(io, &d, sqlb.csv.insertCsv(gpa, io, &pager, .orders, args[3], &d));
        ok(io, &d, pager.flush(&d));
    } else if (std.mem.eql(u8, cmd, "append") and args.len == 4) {
        const t = parseTable(io, &d, args[2]);
        pager = ok(io, &d, Pager.open(gpa, io, args[1], true, &d));
        ok(io, &d, sqlb.csv.insertCsv(gpa, io, &pager, t, args[3], &d));
        ok(io, &d, pager.flush(&d));
    } else if (std.mem.eql(u8, cmd, "query") and args.len == 3) {
        var arena = std.heap.ArenaAllocator.init(gpa);
        defer arena.deinit();
        const sql = args[2];
        const stmts = ok(io, &d, sqlb.parser.parseScript(arena.allocator(), sql, &d));
        pager = ok(io, &d, Pager.open(gpa, io, args[1], true, &d));
        var stmt_arena = std.heap.ArenaAllocator.init(gpa);
        defer stmt_arena.deinit();
        var eng: sqlb.exec.Engine = .{ .gpa = gpa, .arena = &stmt_arena, .sql = sql, .p = &pager, .o = &o, .d = &d };
        defer eng.deinit();
        eng.run(stmts) catch |e| {
            w.flush() catch {};
            _ = ok(io, &d, @as(sqlb.Error!void, e));
        };
    } else if (std.mem.eql(u8, cmd, "trace") and (args.len == 3 or args.len == 4)) {
        const text = Io.Dir.cwd().readFileAlloc(io, args[2], gpa, .unlimited) catch |e| switch (e) {
            error.OutOfMemory => return error.OutOfMemory,
            else => {
                d.fail(2, "io: cannot read {s}", .{args[2]}) catch {};
                finish(io, &d);
            },
        };
        defer gpa.free(text);
        const nops = sqlb.trace.countOps(text) orelse {
            d.fail(2, "trace at line 1: bad op", .{}) catch {};
            finish(io, &d);
        };
        pager = ok(io, &d, Pager.open(gpa, io, args[1], true, &d));
        const lat: ?[]u64 = if (args.len == 4) try gpa.alloc(u64, nops) else null;
        defer if (lat) |l| gpa.free(l);
        var dig_buf: [4096]u8 = undefined;
        var dig = sqlb.trace.Digest.init(&dig_buf);
        var to: sqlb.exec.Out = .{ .w = &dig.writer };
        var stmt_arena = std.heap.ArenaAllocator.init(gpa);
        defer stmt_arena.deinit();
        var eng: sqlb.exec.Engine = .{ .gpa = gpa, .arena = &stmt_arena, .sql = "", .p = &pager, .o = &to, .d = &d };
        defer eng.deinit();
        const ns = ok(io, &d, sqlb.trace.run(io, &eng, text, lat));
        if (lat) |l| ok(io, &d, writeLatencies(io, args[3], l, &d));
        w.print("digest {x:0>16} rows {d} ops {d}\n", .{ dig.h, dig.rows, nops }) catch {
            o.failed = true;
        };
        var nb: [64]u8 = undefined;
        Io.File.stderr().writeStreamingAll(io, std.fmt.bufPrint(&nb, "batch_ns {d}\n", .{ns}) catch unreachable) catch {};
    } else if (std.mem.eql(u8, cmd, "get") and args.len == 4) {
        const t = parseTable(io, &d, args[2]);
        const k = key(io, &d, args[3]);
        pager = ok(io, &d, Pager.open(gpa, io, args[1], false, &d));
        if (ok(io, &d, sqlb.btree.lookup(&pager, t, k, &d))) |r| {
            pager.stats.rows_visited += 1;
            sqlb.exec.emitValues(&o, r[0..t.cols()]);
        }
    } else if (std.mem.eql(u8, cmd, "range") and args.len == 5) {
        const t = parseTable(io, &d, args[2]);
        const lo = key(io, &d, args[3]);
        const hi = key(io, &d, args[4]);
        pager = ok(io, &d, Pager.open(gpa, io, args[1], false, &d));
        var it = ok(io, &d, sqlb.btree.Range.init(&pager, t, lo, hi, &d));
        while (ok(io, &d, it.next(&d))) |r| sqlb.exec.emitValues(&o, r[0..t.cols()]);
    } else if (std.mem.eql(u8, cmd, "check") and args.len == 2) {
        const r = ok(io, &d, sqlb.check.check(gpa, io, args[1], &d));
        w.print("ok customers={d} orders={d} pages={d}\n", .{ r.customers, r.orders, r.pages }) catch {
            o.failed = true;
        };
        w.flush() catch {
            o.failed = true;
        };
        if (o.failed) ok(io, &d, @as(sqlb.Error!void, d.fail(2, "io: cannot write stdout", .{})));
        return;
    } else {
        usageError(io, &d);
    }
    defer pager.close();

    w.flush() catch {
        o.failed = true;
    };
    if (o.failed) ok(io, &d, @as(sqlb.Error!void, d.fail(2, "io: cannot write stdout", .{})));
    if (stats) {
        var buf: [256]u8 = undefined;
        Io.File.stderr().writeStreamingAll(io, pager.stats.print(&buf)) catch {};
    }
}
