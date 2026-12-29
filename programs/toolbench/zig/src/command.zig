//! One enabled command. The table (src/registry.zig) is generated from
//! spec/commands.json by runner/gen.py, sorted by name.

/// args[0] is the command name; returns the exit status.
pub const MainFn = *const fn (args: []const []const u8) u8;

pub const Command = struct {
    name: []const u8,
    help: []const u8,
    main: MainFn,
};
