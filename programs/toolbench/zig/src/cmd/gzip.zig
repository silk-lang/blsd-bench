//! gzip [-c] [-d] [-k] [-f] [FILE]... (spec/full.md section 8).
const std = @import("std");
const deflate = @import("../lib/deflate.zig");
const diag = @import("../lib/diag.zig");
const digest = @import("../lib/digest.zig");
const fsx = @import("../lib/fsx.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

const gpa = diag.gpa;
const prog = "gzip";

/// Creates target (0600, then the source's permission bits) holding data,
/// with the source's modification time; failures are reported.
fn writeTarget(target: []const u8, data: []const u8, s: fsx.Stat) bool {
    {
        const fd = fsx.open(target, .{ .ACCMODE = .WRONLY, .CREAT = true, .TRUNC = true }, 0o600) catch |e| {
            diag.fileError(target, e);
            return false;
        };
        defer fsx.close(fd);
        fsx.writeAll(fd, data) catch |e| {
            diag.fileError(target, e);
            return false;
        };
        fsx.fchmod(fd, s.mode & 0o7777) catch |e| {
            diag.fileError(target, e);
            return false;
        };
    }
    fsx.setTimes(target, s.mtime_exact) catch |e| {
        diag.fileError(target, e);
        return false;
    };
    return true;
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var decompress = !std.mem.eql(u8, prog, "gzip");
    var to_stdout = std.mem.eql(u8, prog, "zcat");
    var keep = false;
    var force = false;
    while (o.next("cdkf") catch return 2) |c| switch (c) {
        'c' => to_stdout = true,
        'd' => decompress = true,
        'k' => keep = true,
        'f' => force = true,
        else => unreachable,
    };
    const ops: []const []const u8 = if (o.operands().len > 0) o.operands() else &.{"-"};
    var status: u8 = 0;
    var data: std.ArrayList(u8) = .empty;
    defer data.deinit(gpa);
    var result: std.ArrayList(u8) = .empty;
    defer result.deinit(gpa);
    for (ops) |op| {
        const stdin = std.mem.eql(u8, op, "-");
        if (!stdin and decompress and !to_stdout and !std.mem.endsWith(u8, op, ".gz")) {
            diag.fileMsg(op, "unknown suffix");
            status = 2;
            continue;
        }
        data.clearRetainingCapacity();
        result.clearRetainingCapacity();
        var st: ?fsx.Stat = null;
        if (stdin) {
            stream.readAll(0, &data) catch |e| {
                diag.fileError(op, e);
                status = 2;
                continue;
            };
        } else {
            const fd = fsx.open(op, .{ .ACCMODE = .RDONLY }, 0) catch |e| {
                diag.fileError(op, e);
                status = 2;
                continue;
            };
            defer fsx.close(fd);
            st = fsx.fstat(fd) catch |e| {
                diag.fileError(op, e);
                status = 2;
                continue;
            };
            stream.readAll(fd, &data) catch |e| {
                diag.fileError(op, e);
                status = 2;
                continue;
            };
        }
        if (decompress) {
            deflate.gzipDecompress(gpa, data.items, &result, digest.crc32) catch |e| switch (e) {
                error.OutOfMemory => diag.oom(),
                error.BadData => {
                    diag.fileMsg(op, "invalid input");
                    status = 2;
                    continue;
                },
            };
        } else deflate.gzipCompress(gpa, data.items, &result, digest.crc32) catch diag.oom();
        if (stdin or to_stdout) {
            stream.write(result.items);
            continue;
        }
        const target = if (decompress) op[0 .. op.len - 3] else std.mem.concat(gpa, u8, &.{ op, ".gz" }) catch diag.oom();
        if (fsx.exists(target) and !force) {
            diag.fileMsg(target, "File exists");
            status = 2;
            continue;
        }
        if (!writeTarget(target, result.items, st.?)) {
            status = 2;
            continue;
        }
        if (!keep) fsx.unlink(op) catch |e| {
            diag.fileError(op, e);
            status = 2;
        };
    }
    return status;
}
