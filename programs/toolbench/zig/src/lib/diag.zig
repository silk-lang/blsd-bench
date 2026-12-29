//! Diagnostics (spec/m1.md 1.4). Every line is "toolb: " + text + LF,
//! written to stderr with a single write(2). Also owns the errno-to-REASON
//! mapping and the process-wide allocator.
const std = @import("std");
const linux = std.os.linux;

pub const gpa = std.heap.smp_allocator;

var command: []const u8 = "toolb";

/// The process environment (NAME=VALUE entries), set by the dispatcher.
pub var environ: []const ?[*:0]const u8 = &.{};

pub fn setCommand(name: []const u8) void {
    command = name;
}

pub fn commandName() []const u8 {
    return command;
}

/// System failures, one per fixed REASON text.
pub const SysError = error{ NoEnt, NotDir, IsDir, Access, Exist, NotEmpty, Io };

pub fn fromErrno(e: linux.E) SysError {
    return switch (e) {
        .NOENT => error.NoEnt,
        .NOTDIR => error.NotDir,
        .ISDIR => error.IsDir,
        .ACCES, .PERM => error.Access,
        .EXIST => error.Exist,
        .NOTEMPTY => error.NotEmpty,
        else => error.Io,
    };
}

pub fn reason(err: SysError) []const u8 {
    return switch (err) {
        error.NoEnt => "No such file or directory",
        error.NotDir => "Not a directory",
        error.IsDir => "Is a directory",
        error.Access => "Permission denied",
        error.Exist => "File exists",
        error.NotEmpty => "Directory not empty",
        error.Io => "Input/output error",
    };
}

/// write(2) until done, retrying EINTR; returns .SUCCESS or the failing errno.
pub fn writeAll(fd: linux.fd_t, bytes: []const u8) linux.E {
    var off: usize = 0;
    while (off < bytes.len) {
        const rc = linux.write(fd, bytes.ptr + off, bytes.len - off);
        switch (linux.errno(rc)) {
            .SUCCESS => off += rc,
            .INTR => {},
            else => |e| return e,
        }
    }
    return .SUCCESS;
}

fn emit(parts: []const []const u8) void {
    var total: usize = 1;
    for (parts) |p| total += p.len;
    var stack: [512]u8 = undefined;
    const line = if (total <= stack.len) stack[0..total] else gpa.alloc(u8, total) catch return;
    defer if (line.ptr != &stack) gpa.free(line);
    var n: usize = 0;
    for (parts) |p| {
        @memcpy(line[n..][0..p.len], p);
        n += p.len;
    }
    line[n] = '\n';
    _ = writeAll(2, line);
}

/// "toolb: " + text
pub fn plain(text: []const u8) void {
    emit(&.{ "toolb: ", text });
}

/// "toolb: CMD: " + text
pub fn say(text: []const u8) void {
    emit(&.{ "toolb: ", command, ": ", text });
}

/// "toolb: CMD: " + the concatenation of parts (at most 8).
pub fn sayParts(parts: []const []const u8) void {
    var all: [11][]const u8 = undefined;
    all[0..3].* = .{ "toolb: ", command, ": " };
    @memcpy(all[3..][0..parts.len], parts);
    emit(all[0 .. 3 + parts.len]);
}

/// "toolb: CMD: " + what + arg; returns 2.
pub fn usage(what: []const u8, arg: []const u8) u8 {
    emit(&.{ "toolb: ", command, ": ", what, arg });
    return 2;
}

pub fn usageMsg(msg: []const u8) u8 {
    return usage(msg, "");
}

/// "toolb: CMD: OPERAND: TEXT"
pub fn fileMsg(operand: []const u8, text: []const u8) void {
    emit(&.{ "toolb: ", command, ": ", operand, ": ", text });
}

/// "toolb: CMD: OPERAND: REASON"
pub fn fileError(operand: []const u8, err: SysError) void {
    fileMsg(operand, reason(err));
}

pub fn oom() noreturn {
    say("out of memory");
    std.process.exit(2);
}
