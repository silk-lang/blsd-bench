//! Templates (spec/m2.md section 8): every template is parsed once into a
//! node tree, then the non-partial templates are type-checked against
//! their scope, and finally rendered per page (and once for `nav`).

const std = @import("std");
const text = @import("text.zig");
const escape = @import("escape.zig");
const diag = @import("diag.zig");
const Diag = diag.Diag;
const Error = diag.Error;

/// Every field name any scope defines; other identifiers are `unknown`
/// (a `template` error when checked).
pub const Field = enum {
    site_title,
    base_url,
    root,
    url,
    title,
    weight,
    body,
    toc,
    tags,
    name,
    pages,
    depth,
    unknown,
};

/// A name used by a tag, with the offset of the tag's `{{`.
pub const Ref = struct {
    field: Field,
    off: usize,
};

pub const Node = union(enum) {
    /// Literal bytes, pointing into the template source.
    literal: []const u8,
    variable: Ref,
    cond: struct { ref: Ref, then: []Node, other: []Node },
    each: struct { ref: Ref, body: []Node },
    /// `target` is the index of the named template in the Set, filled in
    /// by checking (only checked partials are ever rendered).
    partial: struct { name: []const u8, off: usize, target: u32 = undefined },
};

pub const Template = struct {
    /// File stem, e.g. `page` or `_tags`.
    name: []const u8,
    /// `templates/NAME.html`, relative to SRC.
    path: []const u8,
    nodes: []Node,

    pub fn isPartial(t: Template) bool {
        return t.name.len > 0 and t.name[0] == '_';
    }
};

fn isIdent(s: []const u8) bool {
    if (s.len == 0) return false;
    switch (s[0]) {
        'a'...'z', '_' => {},
        else => return false,
    }
    for (s[1..]) |c| switch (c) {
        'a'...'z', '0'...'9', '_' => {},
        else => return false,
    };
    return true;
}

fn ref(name: []const u8, off: usize) Ref {
    return .{ .field = std.meta.stringToEnum(Field, name) orelse .unknown, .off = off };
}

const Frame = struct {
    is_if: bool,
    off: usize,
    ref: Ref,
    then: std.ArrayList(Node) = .empty,
    other: std.ArrayList(Node) = .empty,
    in_else: bool = false,

    fn list(f: *Frame) *std.ArrayList(Node) {
        return if (f.in_else) &f.other else &f.then;
    }
};

/// Parses template source `data` (already valid UTF-8). Slices point into
/// `data`; node lists are allocated with `gpa` (an arena).
pub fn parse(gpa: std.mem.Allocator, data: []const u8, path: []const u8, d: *Diag) Error![]Node {
    var root: std.ArrayList(Node) = .empty;
    var stack: std.ArrayList(Frame) = .empty;
    var pos: usize = 0;
    while (std.mem.indexOfPos(u8, data, pos, "{{")) |i| {
        const k = std.mem.indexOfPos(u8, data, i + 2, "}}") orelse return d.fail(.template, path, i);
        const s = std.mem.trim(u8, data[i + 2 .. k], " ");
        const cur = if (stack.items.len > 0) stack.items[stack.items.len - 1].list() else &root;
        if (pos < i) try cur.append(gpa, .{ .literal = data[pos..i] });
        if (std.mem.eql(u8, s, "else")) {
            if (stack.items.len == 0) return d.fail(.template, path, i);
            const top = &stack.items[stack.items.len - 1];
            if (!top.is_if or top.in_else) return d.fail(.template, path, i);
            top.in_else = true;
        } else if (std.mem.eql(u8, s, "/if") or std.mem.eql(u8, s, "/each")) {
            const want_if = s[1] == 'i';
            if (stack.items.len == 0 or stack.items[stack.items.len - 1].is_if != want_if)
                return d.fail(.template, path, i);
            var f = stack.pop().?;
            const node: Node = if (f.is_if)
                .{ .cond = .{ .ref = f.ref, .then = try f.then.toOwnedSlice(gpa), .other = try f.other.toOwnedSlice(gpa) } }
            else
                .{ .each = .{ .ref = f.ref, .body = try f.then.toOwnedSlice(gpa) } };
            const parent = if (stack.items.len > 0) stack.items[stack.items.len - 1].list() else &root;
            try parent.append(gpa, node);
        } else if (std.mem.startsWith(u8, s, "#if ") or std.mem.startsWith(u8, s, "#each ")) {
            const is_if = s[1] == 'i';
            const name = std.mem.trim(u8, s[if (is_if) 4 else 6..], " ");
            if (!isIdent(name)) return d.fail(.template, path, i);
            try stack.append(gpa, .{ .is_if = is_if, .off = i, .ref = ref(name, i) });
        } else if (s.len > 0 and s[0] == '>') {
            const name = std.mem.trim(u8, s[1..], " ");
            if (!text.isName(name)) return d.fail(.template, path, i);
            try cur.append(gpa, .{ .partial = .{ .name = name, .off = i } });
        } else if (isIdent(s)) {
            try cur.append(gpa, .{ .variable = ref(s, i) });
        } else return d.fail(.template, path, i);
        pos = k + 2;
    }
    if (stack.items.len > 0) return d.fail(.template, path, stack.items[stack.items.len - 1].off);
    if (pos < data.len) try root.append(gpa, .{ .literal = data[pos..] });
    return root.toOwnedSlice(gpa);
}

// ---------------------------------------------------------------- checking

pub const Scope = enum { page, tag, nav, nav_item };

pub const Type = union(enum) {
    str,
    frag,
    list: Scope,
};

/// The type of `f` in one scope, or null when that scope lacks it.
pub fn fieldType(scope: Scope, f: Field) ?Type {
    return switch (scope) {
        .page => switch (f) {
            .site_title, .base_url, .root, .url, .title, .weight => .str,
            .body, .toc => .frag,
            .tags => .{ .list = .tag },
            else => null,
        },
        .tag => switch (f) {
            .name => .str,
            else => null,
        },
        .nav => switch (f) {
            .site_title, .base_url, .root => .str,
            .pages => .{ .list = .nav_item },
            else => null,
        },
        .nav_item => switch (f) {
            .title, .url, .depth, .weight => .str,
            .tags => .{ .list = .tag },
            else => null,
        },
    };
}

fn lookupType(scopes: []const Scope, f: Field) ?Type {
    var i = scopes.len;
    while (i > 0) {
        i -= 1;
        if (fieldType(scopes[i], f)) |t| return t;
    }
    return null;
}

/// All templates of a site, sorted by name.
pub const Set = struct {
    templates: []Template,
    by_name: std.StringHashMapUnmanaged(u32),

    pub fn init(gpa: std.mem.Allocator, templates: []Template) error{OutOfMemory}!Set {
        var by_name: std.StringHashMapUnmanaged(u32) = .empty;
        try by_name.ensureTotalCapacity(gpa, @intCast(templates.len));
        for (templates, 0..) |t, i| by_name.putAssumeCapacity(t.name, @intCast(i));
        return .{ .templates = templates, .by_name = by_name };
    }

    pub fn index(s: Set, name: []const u8) ?u32 {
        return s.by_name.get(name);
    }

    /// A template a page may name in `template:` (not nav, not a partial).
    pub fn pageTemplate(s: Set, name: []const u8) ?u32 {
        const i = s.index(name) orelse return null;
        if (std.mem.eql(u8, name, "nav") or s.templates[i].isPartial()) return null;
        return i;
    }

    /// Checks every non-partial template in name order (section 8).
    pub fn check(s: Set, gpa: std.mem.Allocator, d: *Diag) Error!void {
        var scopes: std.ArrayList(Scope) = .empty;
        var chain: std.ArrayList(u32) = .empty;
        for (s.templates, 0..) |t, i| {
            if (t.isPartial()) continue;
            scopes.clearRetainingCapacity();
            chain.clearRetainingCapacity();
            try scopes.append(gpa, if (std.mem.eql(u8, t.name, "nav")) .nav else .page);
            try chain.append(gpa, @intCast(i));
            try s.checkNodes(gpa, t.path, t.nodes, &scopes, &chain, d);
        }
    }

    fn checkNodes(s: Set, gpa: std.mem.Allocator, path: []const u8, nodes: []Node, scopes: *std.ArrayList(Scope), chain: *std.ArrayList(u32), d: *Diag) Error!void {
        for (nodes) |*n| switch (n.*) {
            .literal => {},
            .variable => |r| {
                const t = lookupType(scopes.items, r.field) orelse return d.fail(.template, path, r.off);
                if (t == .list) return d.fail(.template, path, r.off);
            },
            .cond => |c| {
                _ = lookupType(scopes.items, c.ref.field) orelse return d.fail(.template, path, c.ref.off);
                try s.checkNodes(gpa, path, c.then, scopes, chain, d);
                try s.checkNodes(gpa, path, c.other, scopes, chain, d);
            },
            .each => |e| {
                const t = lookupType(scopes.items, e.ref.field) orelse return d.fail(.template, path, e.ref.off);
                if (t != .list) return d.fail(.template, path, e.ref.off);
                try scopes.append(gpa, t.list);
                try s.checkNodes(gpa, path, e.body, scopes, chain, d);
                scopes.items.len -= 1;
            },
            .partial => |*p| {
                const target = s.index(p.name) orelse return d.fail(.template, path, p.off);
                if (std.mem.indexOfScalar(u32, chain.items, target) != null)
                    return d.fail(.template_cycle, path, p.off);
                p.target = target;
                const sub = s.templates[target];
                try chain.append(gpa, target);
                try s.checkNodes(gpa, sub.path, sub.nodes, scopes, chain, d);
                chain.items.len -= 1;
            },
        };
    }

    /// Renders template `ti` (already checked) with `frame` as the outer
    /// scope.
    pub fn render(s: Set, gpa: std.mem.Allocator, out: *std.ArrayList(u8), ti: u32, frame: Binding) error{OutOfMemory}!void {
        var frames: std.ArrayList(Binding) = .empty;
        defer frames.deinit(gpa);
        try frames.append(gpa, frame);
        try s.renderNodes(gpa, out, s.templates[ti].nodes, &frames);
    }

    fn renderNodes(s: Set, gpa: std.mem.Allocator, out: *std.ArrayList(u8), nodes: []const Node, frames: *std.ArrayList(Binding)) error{OutOfMemory}!void {
        for (nodes) |n| switch (n) {
            .literal => |l| try out.appendSlice(gpa, l),
            .variable => |r| switch (lookup(frames.items, r.field)) {
                .str => |v| try escape.html(gpa, out, v),
                .frag => |v| try out.appendSlice(gpa, v),
                .tags, .items => unreachable,
            },
            .cond => |c| {
                const v = lookup(frames.items, c.ref.field);
                try s.renderNodes(gpa, out, if (v.truthy()) c.then else c.other, frames);
            },
            .each => |e| switch (lookup(frames.items, e.ref.field)) {
                .tags => |tags| for (tags) |t| {
                    try frames.append(gpa, .{ .tag = t });
                    try s.renderNodes(gpa, out, e.body, frames);
                    frames.items.len -= 1;
                },
                .items => |items| for (items) |*it| {
                    try frames.append(gpa, .{ .nav_item = it });
                    try s.renderNodes(gpa, out, e.body, frames);
                    frames.items.len -= 1;
                },
                .str, .frag => unreachable,
            },
            .partial => |p| try s.renderNodes(gpa, out, s.templates[p.target].nodes, frames),
        };
    }
};

// ---------------------------------------------------------------- values

pub const PageValues = struct {
    site_title: []const u8,
    base_url: []const u8,
    root: []const u8,
    url: []const u8,
    title: []const u8,
    weight: []const u8,
    body: []const u8,
    toc: []const u8,
    tags: []const []const u8,
};

pub const NavItem = struct {
    title: []const u8,
    url: []const u8,
    depth: []const u8,
    weight: []const u8,
    tags: []const []const u8,
};

pub const NavValues = struct {
    site_title: []const u8,
    base_url: []const u8,
    root: []const u8 = "",
    pages: []const NavItem,
};

/// One scope level while rendering.
pub const Binding = union(Scope) {
    page: *const PageValues,
    tag: []const u8,
    nav: *const NavValues,
    nav_item: *const NavItem,

    fn get(fr: Binding, f: Field) ?Value {
        return switch (fr) {
            .page => |p| switch (f) {
                .site_title => .{ .str = p.site_title },
                .base_url => .{ .str = p.base_url },
                .root => .{ .str = p.root },
                .url => .{ .str = p.url },
                .title => .{ .str = p.title },
                .weight => .{ .str = p.weight },
                .body => .{ .frag = p.body },
                .toc => .{ .frag = p.toc },
                .tags => .{ .tags = p.tags },
                else => null,
            },
            .tag => |t| switch (f) {
                .name => .{ .str = t },
                else => null,
            },
            .nav => |v| switch (f) {
                .site_title => .{ .str = v.site_title },
                .base_url => .{ .str = v.base_url },
                .root => .{ .str = v.root },
                .pages => .{ .items = v.pages },
                else => null,
            },
            .nav_item => |it| switch (f) {
                .title => .{ .str = it.title },
                .url => .{ .str = it.url },
                .depth => .{ .str = it.depth },
                .weight => .{ .str = it.weight },
                .tags => .{ .tags = it.tags },
                else => null,
            },
        };
    }
};

pub const Value = union(enum) {
    str: []const u8,
    frag: []const u8,
    tags: []const []const u8,
    items: []const NavItem,

    fn truthy(v: Value) bool {
        return switch (v) {
            inline else => |x| x.len > 0,
        };
    }
};

fn lookup(frames: []const Binding, f: Field) Value {
    var i = frames.len;
    while (i > 0) {
        i -= 1;
        if (frames[i].get(f)) |v| return v;
    }
    unreachable; // the template was checked
}

test parse {
    var arena = std.heap.ArenaAllocator.init(std.testing.allocator);
    defer arena.deinit();
    const a = arena.allocator();
    var d: Diag = .{};
    var ts = [_]Template{
        .{ .name = "_t", .path = "templates/_t.html", .nodes = try parse(a, "{{#each tags}}[{{name}}]{{/each}}", "x", &d) },
        .{ .name = "page", .path = "templates/page.html", .nodes = try parse(a, "<{{ title }}>{{#if toc}}{{toc}}{{else}}-{{/if}}{{> _t}}", "x", &d) },
    };
    const set = try Set.init(a, &ts);
    try set.check(a, &d);
    var out: std.ArrayList(u8) = .empty;
    const pv: PageValues = .{ .site_title = "", .base_url = "", .root = "", .url = "", .title = "A&B", .weight = "0", .body = "", .toc = "", .tags = &.{ "x", "y" } };
    try set.render(a, &out, 1, .{ .page = &pv });
    try std.testing.expectEqualStrings("<A&amp;B>-[x][y]", out.items);

    try std.testing.expectError(error.Failed, parse(a, "{{#if x}}{{else}}{{else}}{{/if}}", "x", &d));
    try std.testing.expectEqual(@as(usize, 17), d.offset);
    try std.testing.expectError(error.Failed, parse(a, "ab{{#if x}}{{#each y}}", "x", &d));
    try std.testing.expectEqual(@as(usize, 11), d.offset);
}
