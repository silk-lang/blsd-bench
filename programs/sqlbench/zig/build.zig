const std = @import("std");

// Profiles: -Doptimize=Debug (development) and -Doptimize=ReleaseFast
// (optimized). The runner passes -Dcpu=baseline so the CPU target matches the
// other paths instead of Zig's default native tuning.
pub fn build(b: *std.Build) void {
    const target = b.standardTargetOptions(.{});
    const optimize = b.standardOptimizeOption(.{});

    const lib = b.addModule("sqlb", .{
        .root_source_file = b.path("src/root.zig"),
        .target = target,
        .optimize = optimize,
    });

    const exe = b.addExecutable(.{
        .name = "sqlb",
        .root_module = b.createModule(.{
            .root_source_file = b.path("src/main.zig"),
            .target = target,
            .optimize = optimize,
            .imports = &.{.{ .name = "sqlb", .module = lib }},
        }),
    });
    b.installArtifact(exe);
}
