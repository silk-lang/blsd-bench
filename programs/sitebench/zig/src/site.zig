//! Build orchestration (spec/m2.md, spec/m3.md). Every check runs before
//! the first write. Phases:
//!   1. required inputs; cache (incremental only); site.conf; templates
//!   2. per page: path check, read, hash; unchanged pages (same hash as
//!      cached) reuse cached facts, the rest are parsed
//!   3. output collisions; link resolution of every published page from
//!      facts (hash lookups)
//!   4. invalidation: changed templates (closures), site.conf, titles
//!   5. render affected pages (bodies keep xref label slots) and write
//!      outputs whose hash changed or that are missing; nav, sitemap and
//!      search from facts under the same rule
//!   6. terms_changed; 7. stale output deletion; 8. cache; 9. stats

const std = @import("std");
const Io = std.Io;
const diag = @import("diag.zig");
const text = @import("text.zig");
const config = @import("config.zig");
const template = @import("template.zig");
const page_mod = @import("page.zig");
const links = @import("links.zig");
const render = @import("render.zig");
const globals = @import("globals.zig");
const discover = @import("discover.zig");
const cache = @import("cache.zig");
const facts_mod = @import("facts.zig");
const Stats = @import("stats.zig").Stats;
const Page = page_mod.Page;
const Facts = facts_mod.Facts;
const Diag = diag.Diag;
const Error = diag.Error;

pub const Mode = enum { full, incremental };

pub const Options = struct {
    src: []const u8,
    out: []const u8,
    cache: []const u8,
    mode: Mode = .full,
    stats: ?[]const u8 = null,
};

const reserved = [_][]const u8{ "nav.html", "search.json", "sitemap.xml" };

fn readChecked(gpa: std.mem.Allocator, io: Io, root: Io.Dir, rel: []const u8, st: *Stats, d: *Diag) Error![]u8 {
    const data = try discover.readFile(gpa, io, root, rel, d);
    st.read(data.len);
    if (text.firstInvalidUtf8(data)) |off| return d.fail(.bad_utf8, rel, off);
    return data;
}

const Templates = struct {
    set: template.Set,
    /// FNV-1a 64 of each template file, indexed like `set.templates`.
    hashes: []u64,
};

fn loadTemplates(gpa: std.mem.Allocator, io: Io, root: Io.Dir, st: *Stats, d: *Diag) Error!Templates {
    const names = try discover.templates(gpa, io, root, d);
    const tpls = try gpa.alloc(template.Template, names.len);
    const hashes = try gpa.alloc(u64, names.len);
    for (names, tpls, hashes) |fname, *t, *h| {
        const rel = try std.mem.concat(gpa, u8, &.{ "templates/", fname });
        const stem = fname[0 .. fname.len - ".html".len];
        if (!text.isName(stem)) return d.fail(.bad_path, rel, 0);
        const data = try readChecked(gpa, io, root, rel, st, d);
        h.* = text.fnv1a64(data);
        t.* = .{ .name = stem, .path = rel, .nodes = try template.parse(gpa, data, rel, d) };
    }
    const set = try template.Set.init(gpa, tpls);
    try set.check(gpa, d);
    return .{ .set = set, .hashes = hashes };
}

/// Whether template `ti`'s closure (itself plus every template reachable
/// through partials, in any branch) contains a changed template. Memoized
/// per template in `memo`.
fn closureChanged(gpa: std.mem.Allocator, tpls: template.Set, changed: []const bool, memo: []?bool, ti: u32) error{OutOfMemory}!bool {
    if (memo[ti]) |v| return v;
    const seen = try gpa.alloc(bool, tpls.templates.len);
    defer gpa.free(seen);
    @memset(seen, false);
    var todo: std.ArrayList(u32) = .empty;
    defer todo.deinit(gpa);
    var nodes: std.ArrayList([]const template.Node) = .empty;
    defer nodes.deinit(gpa);
    try todo.append(gpa, ti);
    var hit = false;
    while (todo.pop()) |t| {
        if (seen[t]) continue;
        seen[t] = true;
        if (changed[t]) {
            hit = true;
            break;
        }
        try nodes.append(gpa, tpls.templates[t].nodes);
        while (nodes.pop()) |list| for (list) |n| switch (n) {
            .literal, .variable => {},
            .cond => |c| {
                try nodes.append(gpa, c.then);
                try nodes.append(gpa, c.other);
            },
            .each => |e| try nodes.append(gpa, e.body),
            .partial => |p| if (tpls.index(p.name)) |k| try todo.append(gpa, k),
        };
    }
    memo[ti] = hit;
    return hit;
}

/// Runs a build. `gpa` should be an arena: nothing is freed individually.
/// On an input error fills `d` and returns error.Failed before any write.
pub fn build(gpa: std.mem.Allocator, io: Io, opts: Options, d: *Diag) Error!Stats {
    var st: Stats = .{};
    const cwd = Io.Dir.cwd();
    var root = cwd.openDir(io, opts.src, .{}) catch return d.fail(.missing_input, config.path, 0);
    defer root.close(io);

    // 1. Inputs, cache, site.conf, templates.
    if (discover.kindOf(io, root, config.path) != .file) return d.fail(.missing_input, config.path, 0);
    if (discover.kindOf(io, root, "content") != .directory) return d.fail(.missing_input, "content", 0);
    for ([_][]const u8{ "templates/page.html", "templates/nav.html" }) |t|
        if (discover.kindOf(io, root, t) != .file) return d.fail(.missing_input, t, 0);
    const old: ?cache.Cache = if (opts.mode == .incremental) try cache.load(gpa, io, opts.cache, opts.out) else null;
    st.cache_used = @intFromBool(old != null);
    const cdata = try readChecked(gpa, io, root, config.path, &st, d);
    const conf = try config.parse(cdata, try text.splitLines(gpa, cdata), d);
    const conf_hash = text.fnv1a64(cdata);
    const loaded = try loadTemplates(gpa, io, root, &st, d);
    const tpls = loaded.set;

    // 2. Pages: unchanged ones (same hash as cached) reuse their facts,
    // the rest are parsed.
    const paths = try discover.pages(gpa, io, root, d);
    const facts = try gpa.alloc(Facts, paths.len);
    var tmp = std.heap.ArenaAllocator.init(std.heap.page_allocator);
    defer tmp.deinit();
    for (paths, facts) |path, *f| {
        defer _ = tmp.reset(.retain_capacity);
        if (!page_mod.validPath(path)) return d.fail(.bad_path, path, 0);
        const source = try discover.readFile(tmp.allocator(), io, root, path, d);
        st.read(source.len);
        const h = text.fnv1a64(source);
        if (old) |*o| if (o.page(path)) |c| if (c.hash == h) {
            f.* = c.*;
            f.reparsed = false;
            if (f.template_off >= 0) {
                f.tpl = tpls.pageTemplate(f.template) orelse
                    return d.fail(.bad_value, path, @intCast(f.template_off));
            } else f.tpl = tpls.index("page").?;
            continue;
        };
        const p = try gpa.create(Page);
        p.* = try page_mod.parse(gpa, tmp.allocator(), path, try gpa.dupe(u8, source), tpls, d);
        f.* = try Facts.fromPage(gpa, p, h, tpls);
        st.pages_parsed += 1;
    }

    // 3. Published pages (path order), collisions, links.
    var published: std.ArrayList(u32) = .empty;
    var index: links.Index = .empty;
    for (facts, 0..) |*f, i| {
        if (f.draft) continue;
        try published.append(gpa, @intCast(i));
        try index.put(gpa, f.path, @intCast(i));
    }
    for (published.items) |pi| {
        for (reserved) |r| if (std.mem.eql(u8, facts[pi].url, r)) return d.fail(.output_collision, facts[pi].path, 0);
    }
    const resolved = try gpa.alloc(links.Resolved, facts.len);
    for (published.items) |pi|
        resolved[pi] = try links.resolve(gpa, &facts[pi], facts, &index, &st.links_resolved, d);

    // 4. What must be rendered (spec/m3.md section 5).
    const changed_tpl = try gpa.alloc(bool, tpls.templates.len);
    for (tpls.templates, loaded.hashes, changed_tpl) |t, h, *c| {
        c.* = if (old) |o| (o.templates.get(t.name) orelse ~h) != h else true;
    }
    const memo = try gpa.alloc(?bool, tpls.templates.len);
    @memset(memo, null);
    const conf_changed = if (old) |o| o.conf_hash != conf_hash else true;
    var title_changed: std.StringHashMapUnmanaged(void) = .empty;
    if (old) |*o| for (published.items) |pi| {
        const f = &facts[pi];
        const c = o.page(f.path) orelse continue;
        if (!c.draft and !std.mem.eql(u8, c.title, f.title)) try title_changed.put(gpa, f.path, {});
    };

    // 5. Render and write (every check has passed). Pages are written as
    // they are rendered, so only one rendered page is held at a time.
    const weights = try gpa.alloc([]const u8, facts.len);
    const depths = try gpa.alloc([]const u8, facts.len);
    for (published.items) |pi| {
        weights[pi] = try std.fmt.allocPrint(gpa, "{d}", .{facts[pi].weight});
        depths[pi] = try std.fmt.allocPrint(gpa, "{d}", .{facts[pi].depth});
    }
    var out = try Writer.open(io, opts, d);
    defer out.close();
    var outputs: std.ArrayList(cache.Output) = .empty;
    try outputs.ensureTotalCapacity(gpa, published.items.len + reserved.len);
    const old_outputs: ?*const std.StringHashMapUnmanaged(u64) = if (old) |*o| &o.output_map else null;
    var body: std.ArrayList(u8) = .empty;
    var html: std.ArrayList(u8) = .empty;
    var slots: std.ArrayList(facts_mod.Slot) = .empty;
    const titles: Titles = .{ .facts = facts, .index = &index };
    for (published.items) |pi| {
        const f = &facts[pi];
        if (f.reparsed) {
            body.clearRetainingCapacity();
            slots.clearRetainingCapacity();
            const r: render.Renderer = .{ .gpa = gpa, .out = &body, .resolved = resolved[pi], .slots = &slots };
            try r.body(f.page.?.blocks);
            f.body = .{ .html = try gpa.dupe(u8, body.items), .slots = try gpa.dupe(facts_mod.Slot, slots.items) };
        }
        const b = f.body.?;
        const need = old == null or f.reparsed or conf_changed or f.out_hash == null or
            try closureChanged(gpa, tpls, changed_tpl, memo, f.tpl) or
            refersTo(b.slots, &title_changed) or !out.isFile(f.url);
        if (!need) {
            outputs.appendAssumeCapacity(.{ .path = f.url, .hash = f.out_hash.? });
            continue;
        }
        body.clearRetainingCapacity();
        html.clearRetainingCapacity();
        try render.fillBody(gpa, &body, b.html, b.slots, titles, Titles.get);
        const root_rel = try gpa.alloc(u8, 3 * f.depth);
        for (0..f.depth) |k| @memcpy(root_rel[3 * k ..][0..3], "../");
        const vals: template.PageValues = .{
            .site_title = conf.title,
            .base_url = conf.base_url,
            .root = root_rel,
            .url = f.url,
            .title = f.title,
            .weight = weights[pi],
            .body = body.items,
            .toc = f.toc,
            .tags = f.tags,
        };
        try tpls.render(gpa, &html, f.tpl, .{ .page = &vals });
        st.pages_rendered += 1;
        f.out_hash = try out.update(f.url, html.items, old_outputs, &st, d);
        outputs.appendAssumeCapacity(.{ .path = f.url, .hash = f.out_hash.? });
    }
    const by_url = try globals.byUrl(gpa, facts, published.items);
    const nav = try globals.nav(gpa, tpls, conf, facts, by_url, weights, depths);
    const search = try globals.search(gpa, facts, by_url, &st.index_terms);
    const sitemap = try globals.sitemap(gpa, conf, facts, by_url);
    for ([_][]const u8{ "nav.html", "search.json", "sitemap.xml" }, [_][]const u8{ nav, search, sitemap }) |name, data|
        outputs.appendAssumeCapacity(.{ .path = name, .hash = try out.update(name, data, old_outputs, &st, d) });

    // 6. Terms whose count changed for some page (spec/m3.md section 6).
    st.terms_changed = if (old) |*o| try termsChanged(gpa, o, facts) else st.index_terms;

    // 7. Delete stale managed outputs (ascending path order).
    if (old) |o| {
        var current: std.StringHashMapUnmanaged(void) = .empty;
        try current.ensureTotalCapacity(gpa, @intCast(outputs.items.len));
        for (outputs.items) |x| current.putAssumeCapacity(x.path, {});
        var stale: std.ArrayList([]const u8) = .empty;
        for (o.outputs) |x| if (!current.contains(x.path)) try stale.append(gpa, x.path);
        std.mem.sortUnstable([]const u8, stale.items, {}, struct {
            fn lt(_: void, a: []const u8, b: []const u8) bool {
                return std.mem.lessThan(u8, a, b);
            }
        }.lt);
        for (stale.items) |rel| {
            if (!out.isFile(rel)) continue;
            out.dir.deleteFile(io, rel) catch return d.fail(.io, opts.out, 0);
            st.outputs_deleted += 1;
        }
    }

    // 8. The cache, last.
    _ = try cache.save(io, opts.cache, .{
        .out = opts.out,
        .conf_hash = conf_hash,
        .tpls = tpls,
        .tpl_hashes = loaded.hashes,
        .facts = facts,
        .outputs = outputs.items,
    }, d);
    st.cache_bytes = cache.dirSize(io, opts.cache);

    // 9. Stats.
    if (opts.stats) |sp| {
        const s = try st.format(gpa);
        cwd.writeFile(io, .{ .sub_path = sp, .data = s }) catch return d.fail(.io, sp, 0);
    }
    return st;
}

/// Whether a body cross-references one of `paths`.
fn refersTo(slots: []const facts_mod.Slot, paths: *const std.StringHashMapUnmanaged(void)) bool {
    for (slots) |x| if (paths.contains(x.target)) return true;
    return false;
}

/// Looks up the current title of a cross-reference target (a published
/// page, as link resolution checked).
const Titles = struct {
    facts: []const Facts,
    index: *const links.Index,

    fn get(t: Titles, path: []const u8) []const u8 {
        return t.facts[t.index.get(path).?].title;
    }
};

/// Distinct terms t for which some page has a different count of t than
/// in the cache. Unchanged pages have the same terms; a new, removed or
/// drafted page counts as having all its terms changed.
fn termsChanged(gpa: std.mem.Allocator, old: *const cache.Cache, facts: []const Facts) error{OutOfMemory}!u64 {
    var changed: std.StringHashMapUnmanaged(void) = .empty;
    var counts: std.StringHashMapUnmanaged(u32) = .empty;
    for (facts) |*f| {
        if (!f.reparsed) continue;
        counts.clearRetainingCapacity();
        if (old.page(f.path)) |c| for (c.terms) |t| try counts.put(gpa, t.word, t.count);
        for (f.terms) |t| {
            if (counts.fetchRemove(t.word)) |kv| {
                if (kv.value != t.count) try changed.put(gpa, t.word, {});
            } else try changed.put(gpa, t.word, {});
        }
        var it = counts.keyIterator();
        while (it.next()) |w| try changed.put(gpa, w.*, {});
    }
    // Pages that are gone (drafts have no terms).
    for (old.pages) |*c| {
        if (containsPath(facts, c.path)) continue;
        for (c.terms) |t| try changed.put(gpa, t.word, {});
    }
    return changed.count();
}

/// Whether `path` is among the (path-sorted) facts.
fn containsPath(facts: []const Facts, path: []const u8) bool {
    var lo: usize = 0;
    var hi: usize = facts.len;
    while (lo < hi) {
        const mid = (lo + hi) / 2;
        switch (std.mem.order(u8, facts[mid].path, path)) {
            .eq => return true,
            .lt => lo = mid + 1,
            .gt => hi = mid,
        }
    }
    return false;
}

/// Creates CACHE and OUT, then writes files under OUT.
const Writer = struct {
    io: Io,
    opts: Options,
    dir: Io.Dir,

    fn open(io: Io, opts: Options, d: *Diag) Error!Writer {
        const cwd = Io.Dir.cwd();
        cwd.createDirPath(io, opts.cache) catch return d.fail(.io, opts.cache, 0);
        cwd.createDirPath(io, opts.out) catch return d.fail(.io, opts.out, 0);
        const dir = cwd.openDir(io, opts.out, .{}) catch return d.fail(.io, opts.out, 0);
        return .{ .io = io, .opts = opts, .dir = dir };
    }

    fn close(w: *Writer) void {
        w.dir.close(w.io);
    }

    /// Whether `rel` (relative to OUT) is a regular file.
    fn isFile(w: *Writer, rel: []const u8) bool {
        return discover.kindOf(w.io, w.dir, rel) == .file;
    }

    /// Writes output `rel` unless the cache records the same hash for it
    /// and it is still a regular file. Returns the hash of `data`.
    fn update(w: *Writer, rel: []const u8, data: []const u8, old: ?*const std.StringHashMapUnmanaged(u64), st: *Stats, d: *Diag) Error!u64 {
        const h = text.fnv1a64(data);
        const same = if (old) |o| (o.get(rel) orelse ~h) == h else false;
        if (!same or !w.isFile(rel)) try w.write(rel, data, st, d);
        return h;
    }

    /// Writes `data` at `rel` (relative to OUT), creating directories.
    fn write(w: *Writer, rel: []const u8, data: []const u8, st: *Stats, d: *Diag) Error!void {
        if (std.fs.path.dirnamePosix(rel)) |parent|
            w.dir.createDirPath(w.io, parent) catch return d.fail(.io, w.opts.out, 0);
        w.dir.writeFile(w.io, .{ .sub_path = rel, .data = data }) catch return d.fail(.io, w.opts.out, 0);
        st.outputs_written += 1;
    }
};
