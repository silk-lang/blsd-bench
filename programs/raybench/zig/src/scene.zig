//! Scene file and OBJ parser (spec/m1.md "Scene file", spec/m2.md
//! "New scene directives", "OBJ subset"). Errors carry the file path and
//! 1-based physical line (0 for whole-file checks).

const std = @import("std");
const Io = std.Io;
const vec = @import("vec.zig");
const Vec3 = vec.Vec3;

pub const MAX_LINE = 4096;
pub const MAX_FILE: usize = 64 * 1024 * 1024;
pub const MAX_PRIMS = 1_000_000;
pub const MAX_MATERIALS = 1000;
pub const MAX_COORD: f64 = 1_000_000.0;

pub const MaterialKind = enum { flat, diffuse, mirror, glass, textured };

pub const MAX_LIGHTS = 64;
pub const MAX_TEX = 4096;

/// Strict binary PPM texture. `file` is the whole file (owned); `data` the
/// w*h*3 texel bytes inside it, rows top to bottom.
pub const Texture = struct {
    w: u32,
    h: u32,
    file: []u8,
    data: []const u8,
};

pub const Material = struct {
    kind: MaterialKind,
    /// flat, diffuse, mirror.
    color: [3]u8 = .{ 0, 0, 0 },
    /// glass.
    ior: f64 = 1.0,
    /// textured.
    tex: ?Texture = null,
};

pub const Light = struct {
    pos: Vec3,
    li: [3]f64,
};

pub const Sphere = struct {
    center: Vec3,
    radius: f64,
};

/// Vertices in winding order as written. `uv` is null for faces without
/// texture coordinates (used from milestone 3 on).
pub const Triangle = struct {
    v0: Vec3,
    v1: Vec3,
    v2: Vec3,
    uv: ?[3][2]f64 = null,
};

/// Spheres, triangles and mesh faces share one ID space (order of appearance).
pub const Shape = union(enum) {
    sphere: Sphere,
    triangle: Triangle,
};

pub const Primitive = struct {
    material: u32,
    shape: Shape,
};

pub const CameraSpec = struct {
    eye: Vec3,
    look: Vec3,
    up: Vec3,
    fov: f64,
};

pub const Scene = struct {
    width: u32,
    height: u32,
    camera: CameraSpec,
    background: [3]u8,
    materials: []Material,
    prims: []Primitive,
    lights: []Light,
    ambient: [3]f64,

    pub fn deinit(self: *Scene, gpa: std.mem.Allocator) void {
        for (self.materials) |m| if (m.tex) |t| gpa.free(t.file);
        gpa.free(self.materials);
        gpa.free(self.lights);
        gpa.free(self.prims);
    }
};

/// Filled on error.Parse (path, line, msg) and error.Io (path only).
pub const Diag = struct {
    path: []const u8 = "",
    line: usize = 0,
    msg: []const u8 = "",
};

pub const Error = error{ Parse, Io, OutOfMemory };

pub const MAX_VERTS = 10_000_000;
/// A line of at most 4096 bytes has at most 2048 tokens.
const MAX_TOKS = MAX_LINE / 2 + 1;

const LineKind = enum { skip, toks };

/// Shared line rules: length, CR, blank/comment, bytes. Returns the error
/// message through `msg` or splits into `toks` (count in `n`).
fn splitLine(raw: []const u8, toks: *[MAX_TOKS][]const u8, n: *usize, msg: *[]const u8) ?LineKind {
    if (raw.len > MAX_LINE) {
        msg.* = "line too long";
        return null;
    }
    if (std.mem.indexOfScalar(u8, raw, '\r') != null) {
        msg.* = "carriage return";
        return null;
    }
    if (isBlankOrComment(raw)) return .skip;
    if (hasInvalidByte(raw)) {
        msg.* = "invalid byte";
        return null;
    }
    var k: usize = 0;
    var it = std.mem.tokenizeAny(u8, raw, " \t");
    while (it.next()) |t| : (k += 1) toks[k] = t;
    n.* = k;
    return .toks;
}

/// `[0-9]{1,10}` optionally followed by `/[0-9]{1,10}`.
fn parseRef(t: []const u8, vi: *u64, ti: *?u64) bool {
    const slash = std.mem.indexOfScalar(u8, t, '/');
    const a = if (slash) |k| t[0..k] else t;
    vi.* = parseDigits(a) orelse return false;
    if (slash) |k| {
        ti.* = parseDigits(t[k + 1 ..]) orelse return false;
    } else ti.* = null;
    return true;
}

fn parseDigits(s: []const u8) ?u64 {
    if (s.len < 1 or s.len > 10) return null;
    var v: u64 = 0;
    for (s) |c| {
        if (!isDigit(c)) return null;
        v = v * 10 + (c - '0');
    }
    return v;
}

/// The scene path up to and including its last `/` (empty if none).
fn scenePrefix(path: []const u8) []const u8 {
    const i = std.mem.lastIndexOfScalar(u8, path, '/') orelse return "";
    return path[0 .. i + 1];
}

fn isNameStart(c: u8) bool {
    return (c >= 'A' and c <= 'Z') or (c >= 'a' and c <= 'z') or c == '_';
}

fn isDigit(c: u8) bool {
    return c >= '0' and c <= '9';
}

/// `[A-Za-z_][A-Za-z0-9_]{0,63}`
pub fn validName(s: []const u8) bool {
    if (s.len == 0 or s.len > 64 or !isNameStart(s[0])) return false;
    for (s[1..]) |c| if (!(isNameStart(c) or isDigit(c))) return false;
    return true;
}

/// `-?[0-9]{1,10}`, then range-checked.
pub fn parseInt(s: []const u8, lo: i64, hi: i64) ?i64 {
    var p = s;
    var neg = false;
    if (p.len > 0 and p[0] == '-') {
        neg = true;
        p = p[1..];
    }
    if (p.len < 1 or p.len > 10) return null;
    var v: i64 = 0;
    for (p) |c| {
        if (!isDigit(c)) return null;
        v = v * 10 + (c - '0');
    }
    if (neg) v = -v;
    if (v < lo or v > hi) return null;
    return v;
}

const POW10 = [_]f64{ 1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9 };

/// `-?[0-9]+(\.[0-9]+)?`, at most 15 digits in total and 9 after the point.
/// Value is double(m) / double(10^k), both exact; |v| <= 1e6.
pub fn parseNumber(s: []const u8) ?f64 {
    var p = s;
    var neg = false;
    if (p.len > 0 and p[0] == '-') {
        neg = true;
        p = p[1..];
    }
    var m: u64 = 0;
    var int_digits: usize = 0;
    var i: usize = 0;
    while (i < p.len and isDigit(p[i])) : (i += 1) {
        int_digits += 1;
        if (int_digits > 15) return null;
        m = m * 10 + (p[i] - '0');
    }
    if (int_digits == 0) return null;
    var frac_digits: usize = 0;
    if (i < p.len) {
        if (p[i] != '.') return null;
        i += 1;
        while (i < p.len and isDigit(p[i])) : (i += 1) {
            frac_digits += 1;
            if (frac_digits > 9 or int_digits + frac_digits > 15) return null;
            m = m * 10 + (p[i] - '0');
        }
        if (frac_digits == 0 or i != p.len) return null;
    }
    var v = @as(f64, @floatFromInt(m)) / POW10[frac_digits];
    if (neg) v = -v;
    if (@abs(v) > MAX_COORD) return null;
    return v;
}

fn isBlankOrComment(line: []const u8) bool {
    for (line) |c| {
        if (c == ' ' or c == '\t') continue;
        return c == '#';
    }
    return true;
}

fn hasInvalidByte(line: []const u8) bool {
    for (line) |c| {
        if (c >= 0x80 or (c < 0x20 and c != '\t') or c == 0x7f) return true;
    }
    return false;
}

/// Run of 1..4 decimal digits without a leading zero, then `sep`.
fn texDim(data: []const u8, pos: *usize, sep: u8) ?u32 {
    var i = pos.*;
    const s = i;
    while (i < data.len and isDigit(data[i])) : (i += 1) {}
    const n = i - s;
    if (n < 1 or n > 4 or data[s] == '0') return null;
    if (i >= data.len or data[i] != sep) return null;
    var v: u32 = 0;
    for (data[s..i]) |c| v = v * 10 + (c - '0');
    pos.* = i + 1;
    return v;
}

/// Strict `P6\n<w> <h>\n255\n` + w*h*3 bytes. Takes ownership of `data`
/// on success.
pub fn parseTexture(data: []u8, msg: *[]const u8) ?Texture {
    var pos: usize = 3;
    if (!std.mem.startsWith(u8, data, "P6\n")) {
        msg.* = "bad texture header";
        return null;
    }
    const w = texDim(data, &pos, ' ');
    const h = if (w != null) texDim(data, &pos, '\n') else null;
    if (w == null or h == null or !std.mem.startsWith(u8, data[pos..], "255\n")) {
        msg.* = "bad texture header";
        return null;
    }
    pos += 4;
    if (w.? > MAX_TEX or h.? > MAX_TEX or data.len - pos != @as(usize, w.?) * h.? * 3) {
        msg.* = "bad texture size";
        return null;
    }
    return .{ .w = w.?, .h = h.?, .file = data, .data = data[pos..] };
}

const Parser = struct {
    gpa: std.mem.Allocator,
    io: Io,
    path: []const u8,
    diag: *Diag,
    line_no: usize = 0,
    seen_header: bool = false,
    width: ?u32 = null,
    height: u32 = 0,
    camera: ?CameraSpec = null,
    background: [3]u8 = .{ 0, 0, 0 },
    mat_names: std.StringHashMapUnmanaged(u32) = .empty,
    mats: std.ArrayList(Material) = .empty,
    prims: std.ArrayList(Primitive) = .empty,
    lights: std.ArrayList(Light) = .empty,
    ambient: [3]f64 = .{ 0.0, 0.0, 0.0 },

    fn fail(self: *Parser, msg: []const u8) Error {
        self.diag.* = .{ .path = self.path, .line = self.line_no, .msg = msg };
        return error.Parse;
    }

    fn addPrim(self: *Parser, p: Primitive) Error!void {
        try self.prims.append(self.gpa, p);
    }

    /// `mesh MAT PATH`: reads and parses the OBJ, appending its faces.
    fn mesh(self: *Parser, mi: u32, tok: []const u8) Error!void {
        const objpath = if (tok[0] == '/')
            try self.gpa.dupe(u8, tok)
        else
            try std.mem.concat(self.gpa, u8, &.{ scenePrefix(self.path), tok });
        // objpath is kept alive on error (it is printed); freed on success.
        const data = Io.Dir.cwd().readFileAlloc(self.io, objpath, self.gpa, .limited(MAX_FILE + 1)) catch |e| switch (e) {
            error.StreamTooLong => {
                self.diag.* = .{ .path = objpath, .line = 0, .msg = "file too large" };
                return error.Parse;
            },
            error.OutOfMemory => return error.OutOfMemory,
            else => {
                self.diag.* = .{ .path = objpath, .line = 0, .msg = "cannot read" };
                return error.Io;
            },
        };
        defer self.gpa.free(data);
        try self.parseObj(data, objpath, mi);
        self.gpa.free(objpath);
    }

    /// `material NAME textured PATH`: reads and validates the texture.
    fn texture(self: *Parser, tok: []const u8) Error!Texture {
        const tpath = if (tok[0] == '/')
            try self.gpa.dupe(u8, tok)
        else
            try std.mem.concat(self.gpa, u8, &.{ scenePrefix(self.path), tok });
        // tpath is kept alive on error (it is printed); freed on success.
        const data = Io.Dir.cwd().readFileAlloc(self.io, tpath, self.gpa, .unlimited) catch |e| switch (e) {
            error.OutOfMemory => return error.OutOfMemory,
            else => {
                self.diag.* = .{ .path = tpath, .line = 0, .msg = "cannot read" };
                return error.Io;
            },
        };
        var msg: []const u8 = "";
        const tex = parseTexture(data, &msg) orelse {
            self.gpa.free(data);
            self.diag.* = .{ .path = tpath, .line = 0, .msg = msg };
            return error.Parse;
        };
        self.gpa.free(tpath);
        return tex;
    }

    fn parseObj(self: *Parser, data: []const u8, objpath: []const u8, mi: u32) Error!void {
        const eql = std.mem.eql;
        var verts: std.ArrayList(Vec3) = .empty;
        defer verts.deinit(self.gpa);
        var uvs: std.ArrayList([2]f64) = .empty;
        defer uvs.deinit(self.gpa);
        var toks: [MAX_TOKS][]const u8 = undefined;
        var no: usize = 0;
        var start: usize = 0;
        while (start < data.len) {
            const end = std.mem.indexOfScalarPos(u8, data, start, '\n') orelse data.len;
            no += 1;
            const raw = data[start..end];
            start = end + 1;
            var n: usize = 0;
            var msg: []const u8 = "";
            const kind = splitLine(raw, &toks, &n, &msg) orelse return self.objFail(objpath, no, msg);
            if (kind == .skip) continue;
            const kw = toks[0];
            const args = toks[1..n];
            if (eql(u8, kw, "v")) {
                if (args.len != 3) return self.objFail(objpath, no, "wrong number of fields");
                var v: [3]f64 = undefined;
                for (args, 0..) |t, i| v[i] = parseNumber(t) orelse return self.objFail(objpath, no, "bad number");
                if (verts.items.len >= MAX_VERTS) return self.objFail(objpath, no, "too many vertices");
                try verts.append(self.gpa, Vec3.init(v[0], v[1], v[2]));
            } else if (eql(u8, kw, "vt")) {
                if (args.len != 2) return self.objFail(objpath, no, "wrong number of fields");
                var v: [2]f64 = undefined;
                for (args, 0..) |t, i| v[i] = parseNumber(t) orelse return self.objFail(objpath, no, "bad number");
                if (uvs.items.len >= MAX_VERTS) return self.objFail(objpath, no, "too many texture coordinates");
                try uvs.append(self.gpa, v);
            } else if (eql(u8, kw, "f")) {
                if (args.len != 3) return self.objFail(objpath, no, "wrong number of fields");
                var vi: [3]u64 = undefined;
                var ti: [3]?u64 = undefined;
                for (args, 0..) |t, i| {
                    if (!parseRef(t, &vi[i], &ti[i])) return self.objFail(objpath, no, "bad face reference");
                }
                const with_uv = ti[0] != null;
                for (ti) |x| if ((x != null) != with_uv) return self.objFail(objpath, no, "mixed face reference forms");
                for (0..3) |i| {
                    if (vi[i] < 1 or vi[i] > verts.items.len) return self.objFail(objpath, no, "vertex index out of range");
                    if (with_uv and (ti[i].? < 1 or ti[i].? > uvs.items.len))
                        return self.objFail(objpath, no, "texture index out of range");
                }
                if (self.prims.items.len >= MAX_PRIMS) return self.objFail(objpath, no, "too many primitives");
                const p = verts.items;
                var tri = Triangle{ .v0 = p[vi[0] - 1], .v1 = p[vi[1] - 1], .v2 = p[vi[2] - 1] };
                if (with_uv) tri.uv = .{ uvs.items[ti[0].? - 1], uvs.items[ti[1].? - 1], uvs.items[ti[2].? - 1] };
                try self.addPrim(.{ .material = mi, .shape = .{ .triangle = tri } });
            } else {
                return self.objFail(objpath, no, "unknown statement");
            }
        }
    }

    fn objFail(self: *Parser, objpath: []const u8, no: usize, msg: []const u8) Error {
        self.diag.* = .{ .path = objpath, .line = no, .msg = msg };
        return error.Parse;
    }

    fn deinit(self: *Parser) void {
        for (self.mats.items) |m| if (m.tex) |t| self.gpa.free(t.file);
        self.lights.deinit(self.gpa);
        self.mat_names.deinit(self.gpa);
        self.mats.deinit(self.gpa);
        self.prims.deinit(self.gpa);
    }

    fn nums(self: *Parser, comptime n: usize, args: []const []const u8) Error![n]f64 {
        if (args.len != n) return self.fail("wrong number of fields");
        var out: [n]f64 = undefined;
        for (args, 0..) |t, i| out[i] = parseNumber(t) orelse return self.fail("bad number");
        return out;
    }

    fn colors(self: *Parser, args: []const []const u8) Error![3]u8 {
        var c: [3]u8 = undefined;
        for (args, 0..) |t, i| {
            const v = parseInt(t, 0, 255) orelse return self.fail("bad color");
            c[i] = @intCast(v);
        }
        return c;
    }

    fn directive(self: *Parser, kw: []const u8, args: []const []const u8) Error!void {
        const eql = std.mem.eql;
        if (!self.seen_header) {
            if (!eql(u8, kw, "raybench") or args.len != 1 or !eql(u8, args[0], "1"))
                return self.fail("expected 'raybench 1' header");
            self.seen_header = true;
            return;
        }
        if (eql(u8, kw, "raybench")) {
            return self.fail("duplicate header");
        } else if (eql(u8, kw, "size")) {
            if (self.width != null) return self.fail("duplicate size");
            if (args.len != 2) return self.fail("wrong number of fields");
            const w = parseInt(args[0], 1, 4096);
            const h = parseInt(args[1], 1, 4096);
            if (w == null or h == null) return self.fail("bad size");
            self.width = @intCast(w.?);
            self.height = @intCast(h.?);
        } else if (eql(u8, kw, "camera")) {
            if (self.camera != null) return self.fail("duplicate camera");
            const v = try self.nums(10, args);
            const eye = Vec3.init(v[0], v[1], v[2]);
            const look = Vec3.init(v[3], v[4], v[5]);
            const up = Vec3.init(v[6], v[7], v[8]);
            const fov = v[9];
            if (!(0.0 < fov and fov < 180.0)) return self.fail("bad field of view");
            if (vec.length(vec.sub(eye, look)) == 0.0) return self.fail("degenerate camera");
            const w = vec.normalize(vec.sub(eye, look));
            if (vec.length(vec.cross(up, w)) == 0.0) return self.fail("degenerate camera");
            self.camera = .{ .eye = eye, .look = look, .up = up, .fov = fov };
        } else if (eql(u8, kw, "background")) {
            if (args.len != 3) return self.fail("wrong number of fields");
            self.background = try self.colors(args);
        } else if (eql(u8, kw, "material")) {
            if (args.len < 2) return self.fail("wrong number of fields");
            const name = args[0];
            const kind = args[1];
            if (!validName(name)) return self.fail("bad name");
            if (self.mat_names.contains(name)) return self.fail("duplicate material");
            var mat: Material = undefined;
            if (eql(u8, kind, "flat")) {
                if (args.len != 5) return self.fail("wrong number of fields");
                mat = .{ .kind = .flat, .color = try self.colors(args[2..5]) };
            } else if (eql(u8, kind, "diffuse") or eql(u8, kind, "mirror")) {
                if (args.len != 5) return self.fail("wrong number of fields");
                const k: MaterialKind = if (eql(u8, kind, "diffuse")) .diffuse else .mirror;
                mat = .{ .kind = k, .color = try self.colors(args[2..5]) };
            } else if (eql(u8, kind, "glass")) {
                if (args.len != 3) return self.fail("wrong number of fields");
                const ior = parseNumber(args[2]) orelse return self.fail("bad number");
                if (!(1.0 <= ior and ior <= 10.0)) return self.fail("bad index of refraction");
                mat = .{ .kind = .glass, .ior = ior };
            } else if (eql(u8, kind, "textured")) {
                if (args.len != 3) return self.fail("wrong number of fields");
                if (self.mats.items.len >= MAX_MATERIALS) return self.fail("too many materials");
                mat = .{ .kind = .textured, .tex = try self.texture(args[2]) };
            } else {
                return self.fail("unknown material kind");
            }
            if (self.mats.items.len >= MAX_MATERIALS) {
                if (mat.tex) |t| self.gpa.free(t.file);
                return self.fail("too many materials");
            }
            self.mats.append(self.gpa, mat) catch |e| {
                if (mat.tex) |t| self.gpa.free(t.file);
                return e;
            };
            try self.mat_names.put(self.gpa, name, @intCast(self.mats.items.len - 1));
        } else if (eql(u8, kw, "sphere")) {
            if (args.len != 5) return self.fail("wrong number of fields");
            const mi = self.mat_names.get(args[0]) orelse return self.fail("unknown material");
            const v = try self.nums(4, args[1..]);
            if (v[3] <= 0.0) return self.fail("bad radius");
            if (self.prims.items.len >= MAX_PRIMS) return self.fail("too many primitives");
            try self.prims.append(self.gpa, .{
                .material = mi,
                .shape = .{ .sphere = .{ .center = Vec3.init(v[0], v[1], v[2]), .radius = v[3] } },
            });
        } else if (eql(u8, kw, "light")) {
            // Oracle order: fields and numbers, the limit, then intensities.
            const v = try self.nums(6, args);
            if (self.lights.items.len >= MAX_LIGHTS) return self.fail("too many lights");
            if (v[3] < 0.0 or v[4] < 0.0 or v[5] < 0.0) return self.fail("bad intensity");
            try self.lights.append(self.gpa, .{ .pos = Vec3.init(v[0], v[1], v[2]), .li = .{ v[3], v[4], v[5] } });
        } else if (eql(u8, kw, "ambient")) {
            const v = try self.nums(3, args);
            if (v[0] < 0.0 or v[1] < 0.0 or v[2] < 0.0) return self.fail("bad intensity");
            self.ambient = v;
        } else if (eql(u8, kw, "triangle")) {
            if (args.len != 10) return self.fail("wrong number of fields");
            const mi = self.mat_names.get(args[0]) orelse return self.fail("unknown material");
            const v = try self.nums(9, args[1..]);
            if (self.prims.items.len >= MAX_PRIMS) return self.fail("too many primitives");
            try self.addPrim(.{ .material = mi, .shape = .{ .triangle = .{
                .v0 = Vec3.init(v[0], v[1], v[2]),
                .v1 = Vec3.init(v[3], v[4], v[5]),
                .v2 = Vec3.init(v[6], v[7], v[8]),
            } } });
        } else if (eql(u8, kw, "mesh")) {
            if (args.len != 2) return self.fail("wrong number of fields");
            const mi = self.mat_names.get(args[0]) orelse return self.fail("unknown material");
            try self.mesh(mi, args[1]);
        } else {
            return self.fail("unknown directive");
        }
    }

    fn line(self: *Parser, raw: []const u8) Error!void {
        var toks: [MAX_TOKS][]const u8 = undefined;
        var n: usize = 0;
        var msg: []const u8 = "";
        const kind = splitLine(raw, &toks, &n, &msg) orelse return self.fail(msg);
        if (kind == .skip) return;
        try self.directive(toks[0], toks[1..n]);
    }
};

/// Parses scene bytes read from `path` (meshes are resolved against it and
/// read through `io`). `data` must outlive the returned Scene only during
/// parsing (names are not retained). On error.Parse / error.Io, `diag` is
/// filled.
pub fn parse(gpa: std.mem.Allocator, io: Io, path: []const u8, data: []const u8, diag: *Diag) Error!Scene {
    var p = Parser{ .gpa = gpa, .io = io, .path = path, .diag = diag };
    defer p.deinit();
    if (data.len > MAX_FILE) return p.fail("file too large");
    var start: usize = 0;
    while (start < data.len) {
        const end = std.mem.indexOfScalarPos(u8, data, start, '\n') orelse data.len;
        p.line_no += 1;
        try p.line(data[start..end]);
        start = end + 1;
    }
    p.line_no = 0;
    if (!p.seen_header) return p.fail("missing header");
    if (p.width == null) return p.fail("missing size");
    if (p.camera == null) return p.fail("missing camera");
    const mats = try p.mats.toOwnedSlice(gpa);
    errdefer gpa.free(mats);
    const prims = try p.prims.toOwnedSlice(gpa);
    errdefer gpa.free(prims);
    const lights = try p.lights.toOwnedSlice(gpa);
    return .{
        .lights = lights,
        .ambient = p.ambient,
        .width = p.width.?,
        .height = p.height,
        .camera = p.camera.?,
        .background = p.background,
        .materials = mats,
        .prims = prims,
    };
}
