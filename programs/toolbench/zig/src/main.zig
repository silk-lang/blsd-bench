//! toolb dispatcher (spec/m1.md 1.2): multi-call or argv[0] name.
const std = @import("std");
const posix = std.posix;
const Command = @import("command.zig").Command;
const commands = @import("registry.zig").commands;
const diag = @import("lib/diag.zig");
const stream = @import("lib/stream.zig");

fn find(name: []const u8) ?*const Command {
    var lo: usize = 0;
    var hi: usize = commands.len;
    while (lo < hi) {
        const mid = lo + (hi - lo) / 2;
        switch (std.mem.order(u8, name, commands[mid].name)) {
            .eq => return &commands[mid],
            .lt => hi = mid,
            .gt => lo = mid + 1,
        }
    }
    return null;
}

fn usage() u8 {
    diag.plain("usage: toolb NAME [ARG]...");
    return 2;
}

fn notFound(name: []const u8) u8 {
    diag.setCommand(name);
    diag.say("command not found");
    return 127;
}

fn run(c: *const Command, args: []const []const u8) u8 {
    diag.setCommand(c.name);
    const status = c.main(args);
    stream.flush();
    return status;
}

// Init.Minimal: no std.Io.Threaded is created, so std never installs its
// SIGPIPE handler; the default disposition is restored explicitly anyway.
pub fn main(init: std.process.Init.Minimal) u8 {
    const dfl: posix.Sigaction = .{ .handler = .{ .handler = posix.SIG.DFL }, .mask = posix.sigemptyset(), .flags = 0 };
    posix.sigaction(.PIPE, &dfl, null);

    diag.environ = init.environ.block.slice;
    const vec = init.args.vector;
    const argv = diag.gpa.alloc([]const u8, vec.len) catch diag.oom();
    for (vec, argv) |p, *a| a.* = std.mem.span(p);

    const arg0: []const u8 = if (argv.len > 0) argv[0] else "toolb";
    const prog = if (std.mem.lastIndexOfScalar(u8, arg0, '/')) |i| arg0[i + 1 ..] else arg0;
    if (!std.mem.eql(u8, prog, "toolb")) {
        const c = find(prog) orelse return notFound(prog);
        return run(c, argv);
    }
    if (argv.len < 2) return usage();
    const a = argv[1];
    if (std.mem.eql(u8, a, "--list")) {
        if (argv.len != 2) return usage();
        for (&commands) |*c| {
            stream.write(c.name);
            stream.byte('\n');
        }
        stream.flush();
        return 0;
    }
    if (std.mem.eql(u8, a, "--help")) {
        if (argv.len != 3) return usage();
        const c = find(argv[2]) orelse return notFound(argv[2]);
        stream.write(c.help);
        stream.flush();
        return 0;
    }
    if (a.len > 0 and a[0] == '-') return usage();
    const c = find(a) orelse return notFound(a);
    return run(c, argv[1..]);
}
