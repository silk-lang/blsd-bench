//! imgb, the Zig port of Imagebench (spec/m1.md, spec/m2.md, spec/m3.md).
//! Dispatch happens outside the pixel loops, once per run.

const std = @import("std");
const Io = std.Io;
const view = @import("view.zig");
const pam = @import("pam.zig");
const cli = @import("cli.zig");
const kernels = @import("kernels.zig");
const vector = @import("vector.zig");

const View = view.View;
const MutView = view.MutView;
const AxisTap = view.AxisTap;
const Failure = pam.Failure;
const Options = cli.Options;
const alloc = pam.allocator;

// ---------------------------------------------------------------- buffers

const guard_in: u8 = 0x5A;
const guard_out: u8 = 0xA5;
const guard_tail: usize = 64;

const Buf = struct {
    base: []u8,
    view: MutView,
    off: usize,
    name: []const u8,
    fill: u8,
};

var bufs: [8]Buf = undefined;
var nbufs: usize = 0;

/// A view with the run's layout, from a 64-byte boundary: contiguous normally; with --test-layout,
/// the first pixel `off` bytes after a 64-byte boundary, `pad` extra bytes
/// per row and a 64-byte tail, every non-pixel byte set to the guard value.
fn allocView(io: Io, o: *const Options, w: u32, h: u32, name: []const u8, fill: u8) Failure!MutView {
    const stride: usize = @as(usize, w) * 4 + (if (o.layout) o.lpad else 0);
    const off: usize = if (o.layout) o.loff else 0;
    const len: usize = off + stride * h + (if (o.layout) guard_tail else 0);
    const p = alloc.alignedAlloc(u8, .@"64", @max(len, 1)) catch return pam.failMemory(io);
    if (o.layout) @memset(p, fill);
    const v: MutView = .{ .data = p[off .. off + stride * h], .width = w, .height = h, .stride = stride };
    if (o.layout) {
        bufs[nbufs] = .{ .base = p[0..len], .view = v, .off = off, .name = name, .fill = fill };
        nbufs += 1;
    }
    return v;
}

fn checkGuards(io: Io) Failure!void {
    for (bufs[0..nbufs]) |*b| {
        const rowb: usize = @as(usize, b.view.width) * 4;
        const end = b.off + b.view.stride * b.view.height;
        for (b.base, 0..) |byte, k| {
            const pixel = k >= b.off and k < end and (k - b.off) % b.view.stride < rowb;
            if (!pixel and byte != b.fill) {
                pam.eprint(io, "imgb: error: guard: {s} byte {d} changed\n", .{ b.name, k });
                return error.Guard;
            }
        }
    }
}

/// Copies v into a new contiguous buffer when it is not contiguous.
fn contiguous(io: Io, v: View) Failure!View {
    const rowb: usize = @as(usize, v.width) * 4;
    if (v.stride == rowb) return v;
    const p = alloc.alloc(u8, @max(rowb * v.height, 1)) catch return pam.failMemory(io);
    for (0..v.height) |y| @memcpy(p[rowb * y ..][0..rowb], v.row(y));
    return .{ .data = p, .width = v.width, .height = v.height, .stride = rowb };
}

// ---------------------------------------------------------------- run

fn run(io: Io, args: []const []const u8) Failure!void {
    const o = (try cli.parse(io, args)) orelse return;
    const op = @tagName(o.cmd);
    var kernel: []const u8 = "scalar";
    if (o.vector) {
        kernel = vector.kernelName(op) orelse {
            pam.eprint(io, "imgb: error: unsupported: --impl vector for {s}\n", .{op});
            return error.Unsupported;
        };
    }
    var in: [2]pam.Image = undefined;
    for (0..o.ninputs) |i| in[i] = try pam.read(io, o.inputs[i]);
    var src = in[0].view;
    var src2: View = src;
    if (o.cmd == .composite) {
        const b = in[0].view;
        const f = in[1].view;
        if (b.width != f.width or b.height != f.height) {
            var buf: [96]u8 = undefined;
            const msg = std.fmt.bufPrint(&buf, "size {d}x{d} does not match background {d}x{d}", .{ f.width, f.height, b.width, b.height }) catch unreachable;
            return pam.failInput(io, o.inputs[1], msg);
        }
        for (0..b.height) |y| {
            const r = b.row(y);
            for (0..b.width) |x| {
                if (r[4 * x + 3] != 255) {
                    var buf: [64]u8 = undefined;
                    const msg = std.fmt.bufPrint(&buf, "background not opaque at {d},{d}", .{ x, y }) catch unreachable;
                    return pam.failInput(io, o.inputs[0], msg);
                }
            }
        }
        src2 = f;
    }
    // Inputs are copied into their own 64-byte aligned views (guarded with
    // --test-layout) before the timer (spec/m2.md).
    {
        const vs = [2]*View{ &src, &src2 };
        const names = [2][]const u8{ "input", "input2" };
        for (0..o.ninputs) |i| {
            const nv = try allocView(io, &o, vs[i].width, vs[i].height, names[i], guard_in);
            for (0..nv.height) |y| @memcpy(nv.row(y), vs[i].row(y));
            vs[i].* = nv.view();
        }
    }
    // Allocate every output and temporary before the timer.
    var ow = src.width;
    var oh = src.height;
    if (o.cmd == .resize or o.cmd == .pipeline) {
        ow = o.dw;
        oh = o.dh;
    } else if (o.cmd == .transpose) {
        ow = src.height;
        oh = src.width;
    }
    const npix: usize = @as(usize, ow) * oh;
    var dst: ?MutView = null;
    var a: ?MutView = null;
    var b: ?MutView = null;
    var tmp: []u16 = &.{};
    var xt: []AxisTap = &.{};
    var yt: []AxisTap = &.{};
    var counts: [256]u32 = undefined;
    if (o.cmd != .histogram) dst = try allocView(io, &o, ow, oh, "output", guard_out);
    if (o.cmd == .blur or o.cmd == .pipeline)
        tmp = alloc.alignedAlloc(u16, .@"64", npix * 4) catch return pam.failMemory(io);
    if (o.cmd == .resize or o.cmd == .pipeline) {
        xt = alloc.alloc(AxisTap, ow) catch return pam.failMemory(io);
        yt = alloc.alloc(AxisTap, oh) catch return pam.failMemory(io);
    }
    if (o.cmd == .pipeline) {
        a = try allocView(io, &o, ow, oh, "intermediate-a", guard_out);
        b = try allocView(io, &o, ow, oh, "intermediate-b", guard_out);
    }
    // Pre-touch every buffer the passes write (spec/m2.md): faults stay
    // outside the timer. With --test-layout the guard fill already did it.
    if (!o.layout) {
        for ([_]?MutView{ dst, a, b }) |mv| {
            if (mv) |v| @memset(v.data[0 .. npix * 4], 0xA5);
        }
    }
    @memset(tmp, 0xA5A5);
    @memset(xt, .{ .i0 = 0, .i1 = 0, .w0 = 0, .w1 = 0 });
    @memset(yt, .{ .i0 = 0, .i1 = 0, .w0 = 0, .w1 = 0 });
    @memset(&counts, 0xA5A5A5A5);

    const vec = o.vector;
    const t0 = pam.monotonicNs(io);
    switch (o.cmd) {
        .gray => if (vec) vector.gray(src, dst.?) else kernels.gray(src, dst.?),
        .composite => if (vec) vector.composite(src, src2, dst.?) else kernels.composite(src, src2, dst.?),
        .blur => if (vec) vector.blur(src, tmp, dst.?) else kernels.blur(src, tmp, dst.?),
        .histogram => kernels.histogram(src, &counts),
        .copy => kernels.copy(src, dst.?),
        .transpose => kernels.transpose(src, dst.?),
        .resize => {
            kernels.resizeTable(src.width, ow, xt);
            kernels.resizeTable(src.height, oh, yt);
            kernels.resize(src, xt, yt, dst.?);
        },
        .pipeline => {
            kernels.resizeTable(src.width, ow, xt);
            kernels.resizeTable(src.height, oh, yt);
            kernels.resize(src, xt, yt, a.?);
            if (vec) {
                vector.blur(a.?.view(), tmp, b.?);
                vector.gray(b.?.view(), dst.?);
            } else {
                kernels.blur(a.?.view(), tmp, b.?);
                kernels.gray(b.?.view(), dst.?);
            }
        },
    }
    const t1 = pam.monotonicNs(io);
    if (o.layout) try checkGuards(io);
    const pixels: u64 = @as(u64, ow) * oh;
    const out = o.out.?;
    if (o.cmd == .histogram) {
        var text: [256 * 24]u8 = undefined;
        var n: usize = 0;
        for (counts, 0..) |c, i| n += (std.fmt.bufPrint(text[n..], "{d} {d}\n", .{ i, c }) catch unreachable).len;
        try pam.writeAll(io, out, text[0..n], "");
    } else {
        const w = try contiguous(io, dst.?.view());
        try pam.write(io, out, w);
    }
    if (o.timings) pam.eprint(io, "timings op={s} impl={s} kernel={s} pixels={d} process_ns={d}\n", .{
        op, if (o.vector) "vector" else "portable", kernel, pixels, t1 - t0,
    });
}

pub fn main(init: std.process.Init) u8 {
    const io = init.io;
    const all = init.minimal.args.toSlice(init.arena.allocator()) catch
        return pam.exitCode(pam.failMemory(io));
    const args: []const []const u8 = @ptrCast(all[@min(all.len, 1)..]);
    run(io, args) catch |e| return pam.exitCode(e);
    return 0;
}
