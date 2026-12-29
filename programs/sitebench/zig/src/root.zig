//! Zig implementation of sitebench (spec/m2.md). The `siteb` CLI in
//! main.zig is a thin wrapper over `site.build`.

pub const diag = @import("diag.zig");
pub const text = @import("text.zig");
pub const escape = @import("escape.zig");
pub const config = @import("config.zig");
pub const frontmatter = @import("frontmatter.zig");
pub const blocks = @import("blocks.zig");
pub const @"inline" = @import("inline.zig");
pub const slug = @import("slug.zig");
pub const page = @import("page.zig");
pub const links = @import("links.zig");
pub const render = @import("render.zig");
pub const template = @import("template.zig");
pub const globals = @import("globals.zig");
pub const discover = @import("discover.zig");
pub const stats = @import("stats.zig");
pub const facts = @import("facts.zig");
pub const cache = @import("cache.zig");
pub const site = @import("site.zig");

pub const Diag = diag.Diag;
pub const Error = diag.Error;

test {
    @import("std").testing.refAllDecls(@This());
}
