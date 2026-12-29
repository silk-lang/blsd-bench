//! Diagnostics (spec/m1.md section 5, spec/m2.md section 10). Zig errors carry no payload, so the
//! failing function fills a Diag and returns error.Failed.

const std = @import("std");

pub const Category = enum {
    usage,
    missing_input,
    bad_utf8,
    front_matter,
    missing_title,
    bad_value,
    template,
    bad_path,
    config,
    template_cycle,
    unclosed_fence,
    too_deep,
    output_collision,
    broken_link,
    broken_anchor,
    /// OS failure (unreadable input, unwritable output).
    io,

    pub fn name(c: Category) []const u8 {
        return switch (c) {
            .usage => "usage",
            .missing_input => "missing-input",
            .bad_utf8 => "bad-utf8",
            .front_matter => "front-matter",
            .missing_title => "missing-title",
            .bad_value => "bad-value",
            .template => "template",
            .bad_path => "bad-path",
            .config => "config",
            .template_cycle => "template-cycle",
            .unclosed_fence => "unclosed-fence",
            .too_deep => "too-deep",
            .output_collision => "output-collision",
            .broken_link => "broken-link",
            .broken_anchor => "broken-anchor",
            .io => "io",
        };
    }
};

pub const Diag = struct {
    category: Category = .usage,
    /// Relative to SRC, or an OUT/CACHE/stats path as given. Must outlive
    /// the Diag (it points into the build's arena or argv).
    path: []const u8 = "-",
    offset: usize = 0,

    pub fn fail(d: *Diag, category: Category, path: []const u8, offset: usize) error{Failed} {
        d.* = .{ .category = category, .path = path, .offset = offset };
        return error.Failed;
    }

    /// Writes `error CATEGORY PATH OFFSET` plus LF.
    pub fn line(d: *const Diag, gpa: std.mem.Allocator) error{OutOfMemory}![]u8 {
        return std.fmt.allocPrint(gpa, "error {s} {s} {d}\n", .{ d.category.name(), d.path, d.offset });
    }
};

pub const Error = error{ Failed, OutOfMemory };
