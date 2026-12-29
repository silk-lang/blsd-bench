const std = @import("std");

// Profiles: -Doptimize=Debug (dev) and -Doptimize=ReleaseFast (opt). The
// harness passes -Dcpu=baseline through standardTargetOptions. No libc, no
// dependencies.
pub fn build(b: *std.Build) void {
    const target = b.standardTargetOptions(.{});
    const optimize = b.standardOptimizeOption(.{});

    const exe = b.addExecutable(.{
        .name = "imgb",
        .root_module = b.createModule(.{
            .root_source_file = b.path("src/main.zig"),
            .target = target,
            .optimize = optimize,
        }),
    });
    b.installArtifact(exe);
}
