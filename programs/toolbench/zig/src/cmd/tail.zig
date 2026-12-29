//! tail [-n COUNT] [FILE] (spec/m1.md): a ring of the last COUNT lines.
const std = @import("std");
const diag = @import("../lib/diag.zig");
const lines = @import("../lib/lines.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

const Slot = std.ArrayList(u8);

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var count: u64 = 10;
    while (o.next("n:") catch return 2) |_| {
        count = numconv.parseCount(o.arg) orelse return diag.usage("invalid number: ", o.arg);
    }
    const ops = o.operands();
    if (ops.len > 1) return diag.usage("extra operand: ", ops[1]);
    const op = if (ops.len > 0) ops[0] else "-";
    const fd = stream.openInput(op) catch |e| {
        diag.fileError(op, e);
        return 2;
    };
    defer stream.closeInput(fd);
    if (count == 0) return 0;
    const gpa = diag.gpa;
    // The ring grows up to COUNT slots, so memory follows the input, not COUNT.
    var ring: std.ArrayList(Slot) = .empty;
    defer {
        for (ring.items) |*s| s.deinit(gpa);
        ring.deinit(gpa);
    }
    var next: usize = 0;
    var r = lines.Reader.init(fd);
    defer r.deinit();
    while (r.next() catch |e| {
        diag.fileError(op, e);
        return 2;
    }) |line| {
        if (ring.items.len < count) {
            next = ring.items.len;
            ring.append(gpa, .empty) catch diag.oom();
        } else {
            next = (next + 1) % ring.items.len;
        }
        const s = &ring.items[next];
        s.clearRetainingCapacity();
        s.appendSlice(gpa, line) catch diag.oom();
    }
    // Oldest retained line follows `next` once the ring is full.
    const used = ring.items.len;
    const start = if (used == count) (next + 1) % used else 0;
    for (0..used) |i| stream.write(ring.items[(start + i) % used].items);
    return 0;
}
