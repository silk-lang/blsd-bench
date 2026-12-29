//! uudecode [-o OUTFILE] [FILE] (spec/full.md section 5).
const std = @import("std");
const diag = @import("../lib/diag.zig");
const archive = @import("../lib/archive.zig");
const fsx = @import("../lib/fsx.zig");
const lines = @import("../lib/lines.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

fn dataError(op: []const u8) u8 {
    diag.fileMsg(op, "invalid input");
    return 2;
}

const Begin = struct { mode: u32, name: []const u8 };

/// `begin MODE NAME` with an octal MODE and a non-empty NAME.
fn parseBegin(line: []const u8) ?Begin {
    if (!std.mem.startsWith(u8, line, "begin ")) return null;
    var i: usize = 6;
    var mode: u32 = 0;
    while (i < line.len and line[i] >= '0' and line[i] <= '7') : (i += 1) mode = (mode * 8 + (line[i] - '0')) & 0o777;
    if (i == 6 or i >= line.len or line[i] != ' ' or i + 1 >= line.len) return null;
    return .{ .mode = mode, .name = line[i + 1 ..] };
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var target: ?[]const u8 = null;
    while (o.next("o:") catch return 2) |_| target = o.arg;
    const ops = o.operands();
    if (ops.len > 1) return diag.usage("extra operand: ", ops[1]);
    const op = if (ops.len > 0) ops[0] else "-";
    var text: std.ArrayList(u8) = .empty;
    defer text.deinit(diag.gpa);
    stream.readOperand(op, &text) catch |e| {
        diag.fileError(op, e);
        return 2;
    };
    var it = lines.Splitter.init(text.items);
    const begin = while (it.next()) |raw| {
        if (parseBegin(lines.content(raw))) |b| break b;
    } else return dataError(op);
    var out: std.ArrayList(u8) = .empty;
    defer out.deinit(diag.gpa);
    var ended = false;
    while (it.next()) |raw| {
        const line = lines.content(raw);
        if (std.mem.eql(u8, line, "end")) {
            ended = true;
            break;
        }
        if (line.len == 0) continue;
        const n: usize = (line[0] -% 32) & 63;
        const need = (n + 2) / 3 * 4;
        if (line.len - 1 < need) return dataError(op);
        var chunk: [63]u8 = undefined;
        var k: usize = 0;
        while (k < need) : (k += 4) {
            const a = (line[1 + k] -% 32) & 63;
            const b = (line[2 + k] -% 32) & 63;
            const c = (line[3 + k] -% 32) & 63;
            const d = (line[4 + k] -% 32) & 63;
            chunk[k / 4 * 3] = a << 2 | b >> 4;
            chunk[k / 4 * 3 + 1] = b << 4 | c >> 2;
            chunk[k / 4 * 3 + 2] = c << 6 | d;
        }
        out.appendSlice(diag.gpa, chunk[0..n]) catch diag.oom();
    }
    if (!ended) return dataError(op);
    if (target == null and archive.isUnsafeName(begin.name)) return dataError(op);
    if (target) |t| if (std.mem.eql(u8, t, "-")) {
        stream.write(out.items);
        return 0;
    };
    const path = target orelse begin.name;
    const fd = fsx.open(path, .{ .ACCMODE = .WRONLY, .CREAT = true, .TRUNC = true }, 0o666) catch |e| {
        diag.fileError(path, e);
        return 2;
    };
    defer fsx.close(fd);
    fsx.fchmod(fd, begin.mode) catch |e| {
        diag.fileError(path, e);
        return 2;
    };
    fsx.writeAll(fd, out.items) catch |e| {
        diag.fileError(path, e);
        return 2;
    };
    return 0;
}
