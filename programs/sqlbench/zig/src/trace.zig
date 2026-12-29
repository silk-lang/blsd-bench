//! The `trace` command (spec/m4.md section 2): a batch of lookups, ranges and
//! scripts run in one session. Output bytes are hashed, not printed.

const std = @import("std");
const Io = std.Io;
const root = @import("root.zig");
const format = @import("format.zig");
const parser = @import("parser.zig");
const exec = @import("exec.zig");
const Table = format.Table;
const Diag = root.Diag;
const Error = root.Error;

pub const fnv_offset: u64 = 0xcbf29ce484222325;
pub const fnv_prime: u64 = 0x100000001b3;

/// A writer that feeds every byte to FNV-1a 64 and counts LF bytes. Output is
/// formatted into `buffer` and hashed when the buffer fills or is flushed.
pub const Digest = struct {
    h: u64 = fnv_offset,
    rows: u64 = 0,
    writer: Io.Writer,

    pub fn init(buffer: []u8) Digest {
        return .{ .writer = .{ .buffer = buffer, .vtable = &.{ .drain = drain } } };
    }

    fn feed(g: *Digest, bytes: []const u8) void {
        var h = g.h;
        var rows = g.rows;
        for (bytes) |b| {
            h = (h ^ b) *% fnv_prime;
            rows += @intFromBool(b == '\n');
        }
        g.h = h;
        g.rows = rows;
    }

    fn drain(w: *Io.Writer, data: []const []const u8, splat: usize) Io.Writer.Error!usize {
        const g: *Digest = @alignCast(@fieldParentPtr("writer", w));
        g.feed(w.buffered());
        w.end = 0;
        var n: usize = 0;
        for (data[0 .. data.len - 1]) |s| {
            g.feed(s);
            n += s.len;
        }
        for (0..splat) |_| g.feed(data[data.len - 1]);
        return n + splat * data[data.len - 1].len;
    }
};

/// Parses `-?[0-9]+` fitting in i64.
pub fn parseKey(s: []const u8) ?i64 {
    const body = if (s.len > 0 and s[0] == '-') s[1..] else s;
    if (body.len == 0) return null;
    for (body) |c| if (c < '0' or c > '9') return null;
    return std.fmt.parseInt(i64, s, 10) catch null;
}

/// Number of operations (LF-terminated lines), or null if a non-empty trace
/// does not end in LF.
pub fn countOps(text: []const u8) ?usize {
    if (text.len > 0 and text[text.len - 1] != '\n') return null;
    return std.mem.countScalar(u8, text, '\n');
}

fn badOp(d: *Diag, n: usize) error{Failed} {
    return d.fail(2, "trace at line {d}: bad op", .{n});
}

/// Runs one `L` or `R` line.
fn access(e: *exec.Engine, line: []const u8, n: usize) Error!void {
    var f: [5][]const u8 = undefined;
    var nf: usize = 0;
    var it = std.mem.splitScalar(u8, line, ' ');
    while (it.next()) |x| {
        if (nf == f.len) return badOp(e.d, n);
        f[nf] = x;
        nf += 1;
    }
    if (nf < 3 or nf > 4 or f[0].len != 1) return badOp(e.d, n);
    const is_lookup = f[0][0] == 'L';
    if (!(is_lookup or f[0][0] == 'R') or (nf == 3) != is_lookup) return badOp(e.d, n);
    const t: Table = if (std.mem.eql(u8, f[1], "orders"))
        .orders
    else if (std.mem.eql(u8, f[1], "customers"))
        .customers
    else
        return badOp(e.d, n);
    const lo = parseKey(f[2]) orelse return badOp(e.d, n);
    if (is_lookup) return e.access(t, .{ .lookup = lo });
    const hi = parseKey(f[3]) orelse return badOp(e.d, n);
    return e.access(t, .{ .range = .{ .lo = lo, .hi = hi } });
}

/// Runs one `Q` script line in the engine's session.
fn query(e: *exec.Engine, parse_arena: *std.heap.ArenaAllocator, script: []const u8) Error!void {
    defer _ = parse_arena.reset(.retain_capacity);
    const stmts = try parser.parseScript(parse_arena.allocator(), script, e.d);
    e.sql = script;
    try e.run(stmts);
}

/// Runs every line of `text` (which ends in LF). `lat`, if given, has one
/// slot per operation and receives each one's duration. Returns batch_ns. On
/// error the Diag holds the full message (SQL errors get the line prefix).
pub fn run(io: Io, e: *exec.Engine, text: []const u8, lat: ?[]u64) Error!u64 {
    var parse_arena = std.heap.ArenaAllocator.init(e.gpa);
    defer parse_arena.deinit();
    const t0 = Io.Clock.awake.now(io);
    var prev = t0;
    var pos: usize = 0;
    var n: usize = 0;
    while (pos < text.len) {
        const end = std.mem.indexOfScalarPos(u8, text, pos, '\n').?;
        const line = text[pos..end];
        pos = end + 1;
        n += 1;
        const r = if (std.mem.startsWith(u8, line, "Q "))
            query(e, &parse_arena, line[2..])
        else
            access(e, line, n);
        r catch |err| {
            if (err == error.Failed and e.d.code == 1) {
                var tmp: [256]u8 = undefined;
                const m = std.fmt.bufPrint(&tmp, "trace at line {d}: {s}", .{ n, e.d.msg() }) catch e.d.msg();
                @memcpy(e.d.buf[0..m.len], m);
                e.d.len = m.len;
            }
            return err;
        };
        // Hash this operation's output now, so its duration includes it.
        e.o.w.flush() catch unreachable;
        if (lat) |l| {
            const now = Io.Clock.awake.now(io);
            l[n - 1] = @intCast(prev.durationTo(now).nanoseconds);
            prev = now;
        }
    }
    const t1 = if (lat != null) prev else Io.Clock.awake.now(io);
    return @intCast(t0.durationTo(t1).nanoseconds);
}
