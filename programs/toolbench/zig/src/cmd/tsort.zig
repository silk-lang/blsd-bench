//! tsort [FILE] (spec/full.md section 7): topological sort, ties broken by
//! first appearance.
const std = @import("std");
const diag = @import("../lib/diag.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

fn isSpace(c: u8) bool {
    return std.mem.indexOfScalar(u8, " \t\n\x0b\x0c\r", c) != null;
}

const Tok = struct { text: []const u8, pos: u32 };

fn tokLess(_: void, a: Tok, b: Tok) bool {
    return switch (std.mem.order(u8, a.text, b.text)) {
        .lt => true,
        .gt => false,
        .eq => a.pos < b.pos,
    };
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    if (o.next("") catch return 2) |_| unreachable;
    const ops = o.operands();
    if (ops.len > 1) return diag.usage("extra operand: ", ops[1]);
    const op = if (ops.len > 0) ops[0] else "-";
    const gpa = diag.gpa;
    var data: std.ArrayList(u8) = .empty;
    defer data.deinit(gpa);
    stream.readOperand(op, &data) catch |e| {
        diag.fileError(op, e);
        return 2;
    };
    var toks: std.ArrayList(Tok) = .empty;
    defer toks.deinit(gpa);
    const d = data.items;
    var i: usize = 0;
    while (i < d.len) {
        while (i < d.len and isSpace(d[i])) i += 1;
        const start = i;
        while (i < d.len and !isSpace(d[i])) i += 1;
        if (i > start) toks.append(gpa, .{ .text = d[start..i], .pos = @intCast(toks.items.len) }) catch diag.oom();
    }
    if (toks.items.len % 2 != 0) {
        diag.fileMsg(op, "invalid input");
        return 2;
    }
    // Node numbers in order of first appearance, via a sorted copy.
    const nt = toks.items.len;
    const sorted = gpa.dupe(Tok, toks.items) catch diag.oom();
    defer gpa.free(sorted);
    std.sort.pdq(Tok, sorted, {}, tokLess);
    const node_of = gpa.alloc(u32, nt) catch diag.oom();
    defer gpa.free(node_of);
    // First, each token position gets the position of its first occurrence.
    var k: usize = 0;
    while (k < nt) {
        var e = k;
        while (e < nt and std.mem.eql(u8, sorted[e].text, sorted[k].text)) e += 1;
        for (sorted[k..e]) |t| node_of[t.pos] = sorted[k].pos;
        k = e;
    }
    // Then first-occurrence positions are renumbered 0, 1, ... in order.
    const number = gpa.alloc(u32, nt) catch diag.oom();
    defer gpa.free(number);
    var names: std.ArrayList([]const u8) = .empty;
    defer names.deinit(gpa);
    for (toks.items, 0..) |t, p| {
        if (node_of[p] == p) {
            number[p] = @intCast(names.items.len);
            names.append(gpa, t.text) catch diag.oom();
        }
        node_of[p] = number[node_of[p]];
    }
    const n = names.items.len;
    // Edges, deduplicated.
    var edges: std.ArrayList([2]u32) = .empty;
    defer edges.deinit(gpa);
    var p: usize = 0;
    while (p < nt) : (p += 2) {
        const a = node_of[p];
        const b = node_of[p + 1];
        if (a != b) edges.append(gpa, .{ a, b }) catch diag.oom();
    }
    std.sort.pdq([2]u32, edges.items, {}, struct {
        fn f(_: void, x: [2]u32, y: [2]u32) bool {
            return x[0] < y[0] or (x[0] == y[0] and x[1] < y[1]);
        }
    }.f);
    var m: usize = 0;
    for (edges.items) |e| {
        if (m > 0 and edges.items[m - 1][0] == e[0] and edges.items[m - 1][1] == e[1]) continue;
        edges.items[m] = e;
        m += 1;
    }
    edges.items.len = m;
    const first = gpa.alloc(u32, n + 1) catch diag.oom();
    defer gpa.free(first);
    @memset(first, 0);
    const indeg = gpa.alloc(u32, n) catch diag.oom();
    defer gpa.free(indeg);
    @memset(indeg, 0);
    for (edges.items) |e| {
        first[e[0] + 1] += 1;
        indeg[e[1]] += 1;
    }
    for (1..n + 1) |x| first[x] += first[x - 1];
    const printed = gpa.alloc(bool, n) catch diag.oom();
    defer gpa.free(printed);
    @memset(printed, false);
    // Ready nodes in a min-heap of node numbers.
    var heap: std.ArrayList(u32) = .empty;
    defer heap.deinit(gpa);
    for (0..n) |x| if (indeg[x] == 0) heapPush(&heap, @intCast(x));
    var scan: usize = 0;
    var done: usize = 0;
    var status: u8 = 0;
    while (done < n) {
        var v: u32 = undefined;
        if (heap.items.len > 0) {
            v = heapPop(&heap);
            if (printed[v]) continue;
        } else {
            while (printed[scan]) scan += 1;
            v = @intCast(scan);
            diag.fileMsg(op, "input contains a loop");
            status = 1;
        }
        printed[v] = true;
        done += 1;
        stream.write(names.items[v]);
        stream.byte('\n');
        for (edges.items[first[v]..first[v + 1]]) |e| {
            indeg[e[1]] -= 1;
            if (indeg[e[1]] == 0 and !printed[e[1]]) heapPush(&heap, e[1]);
        }
    }
    return status;
}

fn heapPush(h: *std.ArrayList(u32), v: u32) void {
    h.append(diag.gpa, v) catch diag.oom();
    var i = h.items.len - 1;
    while (i > 0) {
        const parent = (i - 1) / 2;
        if (h.items[parent] <= h.items[i]) break;
        std.mem.swap(u32, &h.items[parent], &h.items[i]);
        i = parent;
    }
}

fn heapPop(h: *std.ArrayList(u32)) u32 {
    const top = h.items[0];
    const last = h.pop().?;
    if (h.items.len == 0) return top;
    h.items[0] = last;
    var i: usize = 0;
    while (true) {
        const l = 2 * i + 1;
        if (l >= h.items.len) break;
        var c = l;
        if (l + 1 < h.items.len and h.items[l + 1] < h.items[l]) c = l + 1;
        if (h.items[i] <= h.items[c]) break;
        std.mem.swap(u32, &h.items[i], &h.items[c]);
        i = c;
    }
    return top;
}
