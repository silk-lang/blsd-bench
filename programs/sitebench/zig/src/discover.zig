//! Input discovery and file reading (spec/m1.md section 2, spec/m2.md section 2). Symbolic links
//! are never followed: entries are classified by the directory entry type,
//! with an lstat only when the file system does not report one.

const std = @import("std");
const Io = std.Io;
const diag = @import("diag.zig");
const Diag = diag.Diag;
const Error = diag.Error;

/// Returns the paths (relative to the site root, e.g. `content/a/b.md`) of
/// every regular `.md` file under `root/content`, sorted as unsigned bytes.
/// Paths are allocated with `gpa`.
pub fn pages(gpa: std.mem.Allocator, io: Io, root: Io.Dir, d: *Diag) Error![][]const u8 {
    var out: std.ArrayList([]const u8) = .empty;
    errdefer out.deinit(gpa);
    var dir = root.openDir(io, "content", .{ .iterate = true }) catch return d.fail(.io, "content", 0);
    defer dir.close(io);
    try walk(gpa, io, dir, "content", &out, d);
    std.mem.sort([]const u8, out.items, {}, lessThan);
    return out.toOwnedSlice(gpa);
}

fn lessThan(_: void, a: []const u8, b: []const u8) bool {
    return std.mem.lessThan(u8, a, b);
}

fn walk(gpa: std.mem.Allocator, io: Io, dir: Io.Dir, rel: []const u8, out: *std.ArrayList([]const u8), d: *Diag) Error!void {
    var it = dir.iterate();
    while (it.next(io) catch return d.fail(.io, rel, 0)) |e| {
        var kind = e.kind;
        if (kind == .unknown) {
            const st = dir.statFile(io, e.name, .{ .follow_symlinks = false }) catch
                return d.fail(.io, rel, 0);
            kind = st.kind;
        }
        switch (kind) {
            .directory => {
                const child = try std.mem.concat(gpa, u8, &.{ rel, "/", e.name });
                var sub = dir.openDir(io, e.name, .{ .iterate = true, .follow_symlinks = false }) catch
                    return d.fail(.io, child, 0);
                defer sub.close(io);
                try walk(gpa, io, sub, child, out, d);
            },
            .file => if (std.mem.endsWith(u8, e.name, ".md")) {
                try out.append(gpa, try std.mem.concat(gpa, u8, &.{ rel, "/", e.name }));
            },
            else => {}, // symlinks, devices, fifos, sockets
        }
    }
}

/// File names `*.html` of the regular files directly in `root/templates`
/// (symlinks and other entries ignored), sorted as unsigned bytes.
pub fn templates(gpa: std.mem.Allocator, io: Io, root: Io.Dir, d: *Diag) Error![][]const u8 {
    var out: std.ArrayList([]const u8) = .empty;
    errdefer out.deinit(gpa);
    var dir = root.openDir(io, "templates", .{ .iterate = true }) catch return d.fail(.io, "templates", 0);
    defer dir.close(io);
    var it = dir.iterate();
    while (it.next(io) catch return d.fail(.io, "templates", 0)) |e| {
        var kind = e.kind;
        if (kind == .unknown) {
            const st = dir.statFile(io, e.name, .{ .follow_symlinks = false }) catch
                return d.fail(.io, "templates", 0);
            kind = st.kind;
        }
        if (kind == .file and std.mem.endsWith(u8, e.name, ".html"))
            try out.append(gpa, try gpa.dupe(u8, e.name));
    }
    std.mem.sort([]const u8, out.items, {}, lessThan);
    return out.toOwnedSlice(gpa);
}

/// The kind of `rel` without following a final symlink, or null when it
/// does not exist (or cannot be examined).
pub fn kindOf(io: Io, root: Io.Dir, rel: []const u8) ?Io.File.Kind {
    const st = root.statFile(io, rel, .{ .follow_symlinks = false }) catch return null;
    return st.kind;
}

/// Reads the whole file at `rel` (relative to `root`). An OS failure is an
/// `io` diagnostic naming `rel`.
pub fn readFile(gpa: std.mem.Allocator, io: Io, root: Io.Dir, rel: []const u8, d: *Diag) Error![]u8 {
    return root.readFileAlloc(io, rel, gpa, .unlimited) catch |e| switch (e) {
        error.OutOfMemory => error.OutOfMemory,
        else => d.fail(.io, rel, 0),
    };
}
