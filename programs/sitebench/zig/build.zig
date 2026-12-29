const std = @import("std");

// Profiles: -Doptimize=Debug (dev) and -Doptimize=ReleaseFast (opt). The
// harness passes -Dcpu=baseline through standardTargetOptions. No libc, no
// dependencies. `zig build test` runs the unit tests (never timed).
pub fn build(b: *std.Build) void {
    const target = b.standardTargetOptions(.{});
    const optimize = b.standardOptimizeOption(.{});

    const lib = b.addModule("siteb", .{
        .root_source_file = b.path("src/root.zig"),
        .target = target,
        .optimize = optimize,
    });

    const exe = b.addExecutable(.{
        .name = "siteb",
        .root_module = b.createModule(.{
            .root_source_file = b.path("src/main.zig"),
            .target = target,
            .optimize = optimize,
            .imports = &.{.{ .name = "siteb", .module = lib }},
        }),
    });
    b.installArtifact(exe);

    const tests = b.addTest(.{ .root_module = lib });
    const run_tests = b.addRunArtifact(tests);
    b.step("test", "Run unit tests").dependOn(&run_tests.step);
}
