const std = @import("std");

// Profiles: -Doptimize=Debug and -Doptimize=ReleaseFast. The harness passes
// -Dcpu=baseline. No float-mode overrides anywhere: the spec requires strict
// binary64 arithmetic (no FMA contraction, no reassociation).
pub fn build(b: *std.Build) void {
    const target = b.standardTargetOptions(.{});
    const optimize = b.standardOptimizeOption(.{});
    const exe = b.addExecutable(.{
        .name = "rayb",
        .root_module = b.createModule(.{
            .root_source_file = b.path("src/main.zig"),
            .target = target,
            .optimize = optimize,
        }),
    });
    b.installArtifact(exe);
}
