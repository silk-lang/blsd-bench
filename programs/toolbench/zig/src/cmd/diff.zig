//! diff [-u] FILE1 FILE2 (spec/standard.md): LCS edit script, normal or unified output.
const std = @import("std");
const diag = @import("../lib/diag.zig");
const lines = @import("../lib/lines.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

const Kind = enum(u8) { keep, del, ins };
/// One step of the edit script at FILE1 line i and FILE2 line j (0-based).
const Op = struct { kind: Kind, i: usize, j: usize };
const Block = struct { k0: usize, k1: usize };

const max_cells = 25_000_000;

fn splitLines(data: []const u8) [][]const u8 {
    var out: std.ArrayList([]const u8) = .empty;
    var it = lines.Splitter.init(data);
    while (it.next()) |l| out.append(diag.gpa, l) catch diag.oom();
    return out.items;
}

/// Line ids: equal lines (terminator included) share an id.
fn intern(map: *std.StringHashMap(u32), ls: []const []const u8) []u32 {
    const ids = diag.gpa.alloc(u32, ls.len) catch diag.oom();
    for (ls, ids) |l, *id| {
        const r = map.getOrPut(l) catch diag.oom();
        if (!r.found_existing) r.value_ptr.* = @intCast(map.count() - 1);
        id.* = r.value_ptr.*;
    }
    return ids;
}

fn editScript(a: []const u32, b: []const u32) ?[]Op {
    const gpa = diag.gpa;
    const n = a.len;
    const m = b.len;
    var p: usize = 0;
    while (p < n and p < m and a[p] == b[p]) p += 1;
    var s: usize = 0;
    while (s < n - p and s < m - p and a[n - 1 - s] == b[m - 1 - s]) s += 1;
    const A = a[p .. n - s];
    const B = b[p .. m - s];
    const na = A.len;
    const nb = B.len;
    if (@as(u128, na) * nb > max_cells) return null;
    var ops: std.ArrayList(Op) = .empty;
    ops.ensureTotalCapacity(gpa, n + m) catch diag.oom();
    for (0..p) |k| ops.appendAssumeCapacity(.{ .kind = .keep, .i = k, .j = k });
    // L[i][j] = LCS length of A[i..] and B[j..], rows of nb + 1 cells.
    const w = nb + 1;
    const L = gpa.alloc(u32, (na + 1) * w) catch diag.oom();
    defer gpa.free(L);
    @memset(L[na * w ..], 0);
    var i: usize = na;
    while (i > 0) {
        i -= 1;
        const row = L[i * w ..][0..w];
        const nxt = L[(i + 1) * w ..][0..w];
        row[nb] = 0;
        const ai = A[i];
        var j: usize = nb;
        while (j > 0) {
            j -= 1;
            row[j] = if (ai == B[j]) nxt[j + 1] + 1 else @max(nxt[j], row[j + 1]);
        }
    }
    i = 0;
    var j: usize = 0;
    while (i < na and j < nb) {
        if (A[i] == B[j]) {
            ops.appendAssumeCapacity(.{ .kind = .keep, .i = p + i, .j = p + j });
            i += 1;
            j += 1;
        } else if (L[(i + 1) * w + j] >= L[i * w + j + 1]) {
            ops.appendAssumeCapacity(.{ .kind = .del, .i = p + i, .j = p + j });
            i += 1;
        } else {
            ops.appendAssumeCapacity(.{ .kind = .ins, .i = p + i, .j = p + j });
            j += 1;
        }
    }
    while (i < na) : (i += 1) ops.appendAssumeCapacity(.{ .kind = .del, .i = p + i, .j = p + j });
    while (j < nb) : (j += 1) ops.appendAssumeCapacity(.{ .kind = .ins, .i = p + i, .j = p + j });
    for (0..s) |k| ops.appendAssumeCapacity(.{ .kind = .keep, .i = n - s + k, .j = m - s + k });
    return ops.items;
}

fn putLine(mark: []const u8, line: []const u8) void {
    stream.write(mark);
    stream.write(line);
    if (line.len == 0 or line[line.len - 1] != '\n') stream.write("\n\\ No newline at end of file\n");
}

/// `first` or `first,last` (1-based).
fn putRange(first: usize, last: usize) void {
    stream.writeU64(first);
    if (first != last) {
        stream.byte(',');
        stream.writeU64(last);
    }
}

fn normal(ops: []const Op, blocks: []const Block, a: []const []const u8, b: []const []const u8) void {
    for (blocks) |blk| {
        var d0: ?usize = null;
        var d1: usize = 0;
        var in0: ?usize = null;
        var in1: usize = 0;
        for (ops[blk.k0..blk.k1]) |op| switch (op.kind) {
            .del => {
                if (d0 == null) d0 = op.i;
                d1 = op.i;
            },
            .ins => {
                if (in0 == null) in0 = op.j;
                in1 = op.j;
            },
            .keep => unreachable,
        };
        if (d0) |x| {
            putRange(x + 1, d1 + 1);
            if (in0) |y| {
                stream.byte('c');
                putRange(y + 1, in1 + 1);
            } else {
                stream.byte('d');
                stream.writeU64(ops[blk.k0].j);
            }
        } else {
            stream.writeU64(ops[blk.k0].i);
            stream.byte('a');
            putRange(in0.? + 1, in1 + 1);
        }
        stream.byte('\n');
        for (ops[blk.k0..blk.k1]) |op| if (op.kind == .del) putLine("< ", a[op.i]);
        if (d0 != null and in0 != null) stream.write("---\n");
        for (ops[blk.k0..blk.k1]) |op| if (op.kind == .ins) putLine("> ", b[op.j]);
    }
}

fn hunkRange(start: usize, count: usize) void {
    stream.writeU64(start);
    if (count != 1) {
        stream.byte(',');
        stream.writeU64(count);
    }
}

fn unified(ops: []const Op, blocks: []const Block, a: []const []const u8, b: []const []const u8) void {
    var h: usize = 0;
    while (h < blocks.len) {
        var e = h + 1;
        while (e < blocks.len and blocks[e].k0 - blocks[e - 1].k1 <= 6) e += 1;
        const h0 = blocks[h].k0 -| 3;
        const h1 = @min(ops.len, blocks[e - 1].k1 + 3);
        var c1: usize = 0;
        var c2: usize = 0;
        for (ops[h0..h1]) |op| {
            if (op.kind != .ins) c1 += 1;
            if (op.kind != .del) c2 += 1;
        }
        stream.write("@@ -");
        hunkRange(ops[h0].i + @intFromBool(c1 > 0), c1);
        stream.write(" +");
        hunkRange(ops[h0].j + @intFromBool(c2 > 0), c2);
        stream.write(" @@\n");
        var k = h0;
        while (k < h1) {
            if (ops[k].kind == .keep) {
                putLine(" ", a[ops[k].i]);
                k += 1;
                continue;
            }
            var q = k;
            while (q < h1 and ops[q].kind != .keep) q += 1;
            for (ops[k..q]) |op| if (op.kind == .del) putLine("-", a[op.i]);
            for (ops[k..q]) |op| if (op.kind == .ins) putLine("+", b[op.j]);
            k = q;
        }
        h = e;
    }
}

pub fn main(args: []const []const u8) u8 {
    const gpa = diag.gpa;
    var o = opts.Parser.init(args);
    var uni = false;
    while (o.next("u") catch return 2) |_| uni = true;
    const ops_ = o.operands();
    if (ops_.len < 2) return diag.usageMsg("missing operand");
    if (ops_.len > 2) return diag.usage("extra operand: ", ops_[2]);
    var data: [2]std.ArrayList(u8) = .{ .empty, .empty };
    for (ops_, &data) |op, *d| stream.readOperand(op, d) catch |e| {
        diag.fileError(op, e);
        return 2;
    };
    const a = splitLines(data[0].items);
    const b = splitLines(data[1].items);
    var map = std.StringHashMap(u32).init(gpa);
    const ia = intern(&map, a);
    const ib = intern(&map, b);
    const ops = editScript(ia, ib) orelse {
        diag.say("input too large");
        return 2;
    };
    var blocks: std.ArrayList(Block) = .empty;
    var k: usize = 0;
    while (k < ops.len) {
        if (ops[k].kind == .keep) {
            k += 1;
            continue;
        }
        const k0 = k;
        while (k < ops.len and ops[k].kind != .keep) k += 1;
        blocks.append(gpa, .{ .k0 = k0, .k1 = k }) catch diag.oom();
    }
    if (blocks.items.len == 0) return 0;
    if (uni) {
        stream.write("--- ");
        stream.write(ops_[0]);
        stream.write("\n+++ ");
        stream.write(ops_[1]);
        stream.byte('\n');
        unified(ops, blocks.items, a, b);
    } else {
        normal(ops, blocks.items, a, b);
    }
    return 1;
}
