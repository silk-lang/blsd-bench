//! Scene file and OBJ parser (spec m1.2, m2.1). Mirrors reference/scene.py
//! check order.

use crate::vecmath::{cross, length, normalize, sub, Vec3};
use std::collections::HashMap;
use std::ffi::{OsStr, OsString};

pub const MAX_LINE: usize = 4096;
pub const MAX_FILE: usize = 64 * 1024 * 1024;
pub const MAX_PRIMS: usize = 1_000_000;
pub const MAX_MATERIALS: usize = 1000;
pub const MAX_COORD: f64 = 1_000_000.0;

pub const MAX_VERTS: usize = 10_000_000;

#[derive(Clone, Copy, Debug)]
pub struct CameraDef {
    pub eye: Vec3,
    pub look: Vec3,
    pub up: Vec3,
    pub fov: f64,
}

pub const MAX_LIGHTS: usize = 64;

/// Strict P6 texture: `data` holds w*h*3 bytes, rows top to bottom.
#[derive(Clone, Debug)]
pub struct Texture {
    pub w: usize,
    pub h: usize,
    pub data: Vec<u8>,
}

/// A material, shared by the parser and the shader.
#[derive(Clone, Debug)]
pub struct Material {
    pub kind: MatKind,
}

/// Material kind with byte colors already converted (`c / 255.0`).
#[derive(Clone, Debug)]
pub enum MatKind {
    Flat([f64; 3]),
    Diffuse([f64; 3]),
    Mirror([f64; 3]),
    Glass(f64),
    Textured(Texture),
}

#[derive(Clone, Copy, Debug)]
pub struct Light {
    pub pos: Vec3,
    pub rgb: [f64; 3],
}

fn c255(c: [u8; 3]) -> [f64; 3] {
    [c[0] as f64 / 255.0, c[1] as f64 / 255.0, c[2] as f64 / 255.0]
}

fn dec(d: &[u8]) -> Option<usize> {
    // [1-9][0-9]{0,3}
    if d.is_empty() || d.len() > 4 || d[0] == b'0' || !d.iter().all(u8::is_ascii_digit) {
        return None;
    }
    Some(d.iter().fold(0usize, |a, &c| a * 10 + (c - b'0') as usize))
}

/// Strict P6: exactly `P6\n<w> <h>\n255\n` then w*h*3 bytes (line 0 errors).
pub fn parse_texture(data: &[u8]) -> Result<Texture, ParseError> {
    let bad = || ParseError { path: None, line: 0, msg: "bad texture header" };
    if !data.starts_with(b"P6\n") {
        return Err(bad());
    }
    let rest = &data[3..];
    let sp = rest.iter().take(5).position(|&c| c == b' ').ok_or_else(bad)?;
    let w = dec(&rest[..sp]).ok_or_else(bad)?;
    let rest = &rest[sp + 1..];
    let nl = rest.iter().take(5).position(|&c| c == b'\n').ok_or_else(bad)?;
    let h = dec(&rest[..nl]).ok_or_else(bad)?;
    let rest = &rest[nl + 1..];
    if !rest.starts_with(b"255\n") {
        return Err(bad());
    }
    let px = &rest[4..];
    if w > 4096 || h > 4096 || px.len() != w * h * 3 {
        return Err(ParseError { path: None, line: 0, msg: "bad texture size" });
    }
    Ok(Texture { w, h, data: px.to_vec() })
}

#[derive(Clone, Debug)]
pub enum Prim {
    Sphere { material: usize, center: Vec3, radius: f64 },
    /// Vertices as written; `uv` is present for `f a/ta ...` faces.
    Triangle { material: usize, v: [Vec3; 3], uv: Option<[[f64; 2]; 3]> },
}

impl Prim {
    pub fn material(&self) -> usize {
        match self {
            Prim::Sphere { material, .. } | Prim::Triangle { material, .. } => *material,
        }
    }
}

#[derive(Debug)]
pub struct Scene {
    pub width: u32,
    pub height: u32,
    pub camera: CameraDef,
    pub background: [u8; 3],
    pub materials: Vec<Material>,
    pub prims: Vec<Prim>,
    pub lights: Vec<Light>,
    pub ambient: [f64; 3],
}

/// A parse error at `line` of `path` (None: the scene file itself).
#[derive(Debug)]
pub struct ParseError {
    pub path: Option<OsString>,
    pub line: usize,
    pub msg: &'static str,
}

#[derive(Debug)]
pub enum SceneError {
    Parse(ParseError),
    /// An OBJ named by a `mesh` line could not be read.
    Io(OsString),
}

impl From<ParseError> for SceneError {
    fn from(e: ParseError) -> SceneError {
        SceneError::Parse(e)
    }
}

fn perr<T>(line: usize, msg: &'static str) -> Result<T, ParseError> {
    Err(ParseError { path: None, line, msg })
}

/// Number: -?[0-9]+(\.[0-9]+)?, <= 15 digits total, <= 9 fractional,
/// value double(m) / double(10^k), negated on '-', |v| <= 1e6.
pub fn parse_number(tok: &[u8]) -> Option<f64> {
    let (neg, rest) = match tok.first() {
        Some(b'-') => (true, &tok[1..]),
        _ => (false, tok),
    };
    let (ip, fp) = match rest.iter().position(|&c| c == b'.') {
        Some(p) => {
            let fp = &rest[p + 1..];
            if fp.is_empty() {
                return None;
            }
            (&rest[..p], fp)
        }
        None => (rest, &rest[rest.len()..]),
    };
    if ip.is_empty() || !ip.iter().all(u8::is_ascii_digit) || !fp.iter().all(u8::is_ascii_digit) {
        return None;
    }
    if ip.len() + fp.len() > 15 || fp.len() > 9 {
        return None;
    }
    let mut m: u64 = 0;
    for &c in ip.iter().chain(fp.iter()) {
        m = m * 10 + (c - b'0') as u64;
    }
    let mut p: u64 = 1;
    for _ in 0..fp.len() {
        p *= 10;
    }
    // Both conversions are exact: m < 10^15 < 2^53, p <= 10^9.
    let mut v = (m as f64) / (p as f64);
    if neg {
        v = -v;
    }
    if v.abs() > MAX_COORD {
        return None;
    }
    Some(v)
}

/// Integer: -?[0-9]{1,10}, then range-checked.
pub fn parse_int(tok: &[u8], lo: i64, hi: i64) -> Option<i64> {
    let (neg, digits) = match tok.first() {
        Some(b'-') => (true, &tok[1..]),
        _ => (false, tok),
    };
    if digits.is_empty() || digits.len() > 10 || !digits.iter().all(u8::is_ascii_digit) {
        return None;
    }
    let mut v: i64 = 0;
    for &c in digits {
        v = v * 10 + (c - b'0') as i64;
    }
    if neg {
        v = -v;
    }
    if v < lo || v > hi {
        None
    } else {
        Some(v)
    }
}

/// Name: [A-Za-z_][A-Za-z0-9_]{0,63}.
pub fn valid_name(tok: &[u8]) -> bool {
    match tok.first() {
        Some(&c) if c.is_ascii_alphabetic() || c == b'_' => {}
        _ => return false,
    }
    tok.len() <= 64 && tok.iter().all(|&c| c.is_ascii_alphanumeric() || c == b'_')
}

fn is_blank_byte(c: u8) -> bool {
    c == b' ' || c == b'\t'
}

/// Shared line rules (spec m1 "Scene file" steps 1-5): yields the line number
/// and tokens of each directive line, skipping blanks and comments.
pub struct Lines<'a> {
    data: &'a [u8],
    pos: usize,
    no: usize,
}

impl<'a> Lines<'a> {
    pub fn new(data: &'a [u8]) -> Result<Lines<'a>, ParseError> {
        if data.len() > MAX_FILE {
            return perr(0, "file too large");
        }
        Ok(Lines { data, pos: 0, no: 0 })
    }

    /// Fill `toks` with the next directive line's tokens; returns its line
    /// number, or None at end of file.
    pub fn next_line(&mut self, toks: &mut Vec<&'a [u8]>) -> Result<Option<usize>, ParseError> {
        let data = self.data;
        loop {
            if self.pos >= data.len() {
                return Ok(None);
            }
            let rest = &data[self.pos..];
            let (raw, adv) = match rest.iter().position(|&c| c == b'\n') {
                Some(p) => (&rest[..p], p + 1),
                None => (rest, rest.len()),
            };
            self.pos += adv;
            self.no += 1;
            let no = self.no;
            if raw.len() > MAX_LINE {
                return perr(no, "line too long");
            }
            if raw.contains(&b'\r') {
                return perr(no, "carriage return");
            }
            match raw.iter().position(|&c| !is_blank_byte(c)) {
                None => continue,
                Some(p) if raw[p] == b'#' => continue,
                Some(_) => {}
            }
            if raw.iter().any(|&c| c >= 0x80 || (c < 0x20 && c != b'\t') || c == 0x7f) {
                return perr(no, "invalid byte");
            }
            toks.clear();
            toks.extend(raw.split(|&c| is_blank_byte(c)).filter(|t| !t.is_empty()));
            return Ok(Some(no));
        }
    }
}

/// The scene path up to and including its last '/', followed by `tok`
/// (or `tok` itself when it starts with '/'). Plain byte concatenation.
pub fn resolve_mesh_path(scene_path: &OsStr, tok: &[u8]) -> OsString {
    if tok.first() == Some(&b'/') {
        return bytes_to_os(tok.to_vec());
    }
    let sp = scene_path.as_encoded_bytes();
    let mut v = match sp.iter().rposition(|&c| c == b'/') {
        Some(i) => sp[..=i].to_vec(),
        None => Vec::new(),
    };
    v.extend_from_slice(tok);
    bytes_to_os(v)
}

#[cfg(unix)]
fn bytes_to_os(v: Vec<u8>) -> OsString {
    use std::os::unix::ffi::OsStringExt;
    OsString::from_vec(v)
}

#[cfg(not(unix))]
fn bytes_to_os(v: Vec<u8>) -> OsString {
    OsString::from(String::from_utf8_lossy(&v).into_owned())
}

/// Face reference: [0-9]{1,10} optionally followed by /[0-9]{1,10}.
fn parse_ref(t: &[u8]) -> Option<(u64, Option<u64>)> {
    fn digits(d: &[u8]) -> Option<u64> {
        if d.is_empty() || d.len() > 10 || !d.iter().all(u8::is_ascii_digit) {
            return None;
        }
        Some(d.iter().fold(0u64, |a, &c| a * 10 + (c - b'0') as u64))
    }
    match t.iter().position(|&c| c == b'/') {
        None => Some((digits(t)?, None)),
        Some(p) => Some((digits(&t[..p])?, Some(digits(&t[p + 1..])?))),
    }
}

/// Parse an OBJ (spec m2 subset) and append its faces to `prims`.
pub fn parse_obj(data: &[u8], mat: usize, prims: &mut Vec<Prim>) -> Result<(), ParseError> {
    let mut lines = Lines::new(data)?;
    let mut toks: Vec<&[u8]> = Vec::with_capacity(8);
    let mut verts: Vec<Vec3> = Vec::new();
    let mut uvs: Vec<[f64; 2]> = Vec::new();
    while let Some(no) = lines.next_line(&mut toks)? {
        let kw = toks[0];
        let args = &toks[1..];
        let num = |t: &[u8]| parse_number(t).ok_or(ParseError { path: None, line: no, msg: "bad number" });
        match kw {
            b"v" => {
                if args.len() != 3 {
                    return perr(no, "wrong number of fields");
                }
                let v = Vec3::new(num(args[0])?, num(args[1])?, num(args[2])?);
                if verts.len() >= MAX_VERTS {
                    return perr(no, "too many vertices");
                }
                verts.push(v);
            }
            b"vt" => {
                if args.len() != 2 {
                    return perr(no, "wrong number of fields");
                }
                let t = [num(args[0])?, num(args[1])?];
                if uvs.len() >= MAX_VERTS {
                    return perr(no, "too many texture coordinates");
                }
                uvs.push(t);
            }
            b"f" => {
                if args.len() != 3 {
                    return perr(no, "wrong number of fields");
                }
                let mut refs = [(0u64, None::<u64>); 3];
                for k in 0..3 {
                    refs[k] = match parse_ref(args[k]) {
                        Some(r) => r,
                        None => return perr(no, "bad face reference"),
                    };
                }
                let with_uv = refs[0].1.is_some();
                if refs.iter().any(|r| r.1.is_some() != with_uv) {
                    return perr(no, "mixed face reference forms");
                }
                for &(vi, ti) in &refs {
                    if vi < 1 || vi > verts.len() as u64 {
                        return perr(no, "vertex index out of range");
                    }
                    if let Some(ti) = ti {
                        if ti < 1 || ti > uvs.len() as u64 {
                            return perr(no, "texture index out of range");
                        }
                    }
                }
                if prims.len() >= MAX_PRIMS {
                    return perr(no, "too many primitives");
                }
                let v = [verts[refs[0].0 as usize - 1], verts[refs[1].0 as usize - 1], verts[refs[2].0 as usize - 1]];
                let uv = if with_uv {
                    let t = |k: usize| uvs[refs[k].1.unwrap() as usize - 1];
                    Some([t(0), t(1), t(2)])
                } else {
                    None
                };
                prims.push(Prim::Triangle { material: mat, v, uv });
            }
            _ => return perr(no, "unknown statement"),
        }
    }
    Ok(())
}

/// Parse a scene. `scene_path` is the path as given, used to resolve and
/// name the OBJ files of `mesh` lines.
pub fn parse_scene(data: &[u8], scene_path: &OsStr) -> Result<Scene, SceneError> {
    let mut lines = Lines::new(data)?;
    let mut toks: Vec<&[u8]> = Vec::with_capacity(16);

    let mut seen_header = false;
    let mut size: Option<(u32, u32)> = None;
    let mut camera: Option<CameraDef> = None;
    let mut background = [0u8; 3];
    let mut mat_index: HashMap<Vec<u8>, usize> = HashMap::new();
    let mut materials: Vec<Material> = Vec::new();
    let mut prims: Vec<Prim> = Vec::new();
    let mut lights: Vec<Light> = Vec::new();
    let mut ambient = [0.0f64; 3];

    while let Some(no) = lines.next_line(&mut toks)? {
        let kw = toks[0];
        let args = &toks[1..];

        if !seen_header {
            if kw != b"raybench" || args.len() != 1 || args[0] != b"1" {
                perr(no, "expected 'raybench 1' header")?;
            }
            seen_header = true;
            continue;
        }

        let nums = |a: &[&[u8]], n: usize| -> Result<Vec<f64>, ParseError> {
            if a.len() != n {
                return perr(no, "wrong number of fields");
            }
            let mut out = Vec::with_capacity(n);
            for t in a {
                match parse_number(t) {
                    Some(v) => out.push(v),
                    None => return perr(no, "bad number"),
                }
            }
            Ok(out)
        };

        match kw {
            b"raybench" => perr(no, "duplicate header")?,
            b"size" => {
                // Oracle order: duplicate check precedes the field count.
                if size.is_some() {
                    perr(no, "duplicate size")?;
                }
                if args.len() != 2 {
                    perr(no, "wrong number of fields")?;
                }
                let w = parse_int(args[0], 1, 4096);
                let h = parse_int(args[1], 1, 4096);
                match (w, h) {
                    (Some(w), Some(h)) => size = Some((w as u32, h as u32)),
                    _ => perr(no, "bad size")?,
                }
            }
            b"camera" => {
                if camera.is_some() {
                    perr(no, "duplicate camera")?;
                }
                let v = nums(args, 10)?;
                let eye = Vec3::new(v[0], v[1], v[2]);
                let look = Vec3::new(v[3], v[4], v[5]);
                let up = Vec3::new(v[6], v[7], v[8]);
                let fov = v[9];
                if !(0.0 < fov && fov < 180.0) {
                    perr(no, "bad field of view")?;
                }
                if length(sub(eye, look)) == 0.0 {
                    perr(no, "degenerate camera")?;
                }
                let w = normalize(sub(eye, look));
                if length(cross(up, w)) == 0.0 {
                    perr(no, "degenerate camera")?;
                }
                camera = Some(CameraDef { eye, look, up, fov });
            }
            b"background" => {
                if args.len() != 3 {
                    perr(no, "wrong number of fields")?;
                }
                let mut c = [0u8; 3];
                for k in 0..3 {
                    match parse_int(args[k], 0, 255) {
                        Some(v) => c[k] = v as u8,
                        None => perr(no, "bad color")?,
                    }
                }
                background = c;
            }
            b"material" => {
                if args.len() < 2 {
                    perr(no, "wrong number of fields")?;
                }
                let (name, kind) = (args[0], args[1]);
                if !valid_name(name) {
                    perr(no, "bad name")?;
                }
                if mat_index.contains_key(name) {
                    perr(no, "duplicate material")?;
                }
                let colors = |a: &[&[u8]]| -> Result<[u8; 3], ParseError> {
                    if a.len() != 5 {
                        return perr(no, "wrong number of fields");
                    }
                    let mut c = [0u8; 3];
                    for k in 0..3 {
                        match parse_int(a[2 + k], 0, 255) {
                            Some(v) => c[k] = v as u8,
                            None => return perr(no, "bad color"),
                        }
                    }
                    Ok(c)
                };
                let mkind = match kind {
                    b"flat" => MatKind::Flat(c255(colors(args)?)),
                    b"diffuse" => MatKind::Diffuse(c255(colors(args)?)),
                    b"mirror" => MatKind::Mirror(c255(colors(args)?)),
                    b"glass" => {
                        if args.len() != 3 {
                            perr(no, "wrong number of fields")?;
                        }
                        let ior = match parse_number(args[2]) {
                            Some(v) => v,
                            None => perr(no, "bad number")?,
                        };
                        if !(1.0 <= ior && ior <= 10.0) {
                            perr(no, "bad index of refraction")?;
                        }
                        MatKind::Glass(ior)
                    }
                    b"textured" => {
                        if args.len() != 3 {
                            perr(no, "wrong number of fields")?;
                        }
                        if materials.len() >= MAX_MATERIALS {
                            perr(no, "too many materials")?;
                        }
                        let tpath = resolve_mesh_path(scene_path, args[2]);
                        let tdata = match std::fs::read(&tpath) {
                            Ok(b) => b,
                            Err(_) => return Err(SceneError::Io(tpath)),
                        };
                        match parse_texture(&tdata) {
                            Ok(t) => MatKind::Textured(t),
                            Err(mut e) => {
                                e.path = Some(tpath);
                                return Err(SceneError::Parse(e));
                            }
                        }
                    }
                    _ => perr(no, "unknown material kind")?,
                };
                if materials.len() >= MAX_MATERIALS {
                    perr(no, "too many materials")?;
                }
                mat_index.insert(name.to_vec(), materials.len());
                materials.push(Material { kind: mkind });
            }
            b"sphere" => {
                if args.len() != 5 {
                    perr(no, "wrong number of fields")?;
                }
                let mi = match mat_index.get(args[0]) {
                    Some(&mi) => mi,
                    None => perr(no, "unknown material")?,
                };
                let v = nums(&args[1..], 4)?;
                if v[3] <= 0.0 {
                    perr(no, "bad radius")?;
                }
                if prims.len() >= MAX_PRIMS {
                    perr(no, "too many primitives")?;
                }
                prims.push(Prim::Sphere {
                    material: mi,
                    center: Vec3::new(v[0], v[1], v[2]),
                    radius: v[3],
                });
            }
            b"light" => {
                // Oracle order: the limit precedes the intensity check.
                let v = nums(args, 6)?;
                if lights.len() >= MAX_LIGHTS {
                    perr(no, "too many lights")?;
                }
                if v[3] < 0.0 || v[4] < 0.0 || v[5] < 0.0 {
                    perr(no, "bad intensity")?;
                }
                lights.push(Light { pos: Vec3::new(v[0], v[1], v[2]), rgb: [v[3], v[4], v[5]] });
            }
            b"ambient" => {
                let v = nums(args, 3)?;
                if v[0] < 0.0 || v[1] < 0.0 || v[2] < 0.0 {
                    perr(no, "bad intensity")?;
                }
                ambient = [v[0], v[1], v[2]];
            }
            b"triangle" => {
                if args.len() != 10 {
                    perr(no, "wrong number of fields")?;
                }
                let mi = match mat_index.get(args[0]) {
                    Some(&mi) => mi,
                    None => perr(no, "unknown material")?,
                };
                let v = nums(&args[1..], 9)?;
                if prims.len() >= MAX_PRIMS {
                    perr(no, "too many primitives")?;
                }
                prims.push(Prim::Triangle {
                    material: mi,
                    v: [Vec3::new(v[0], v[1], v[2]), Vec3::new(v[3], v[4], v[5]), Vec3::new(v[6], v[7], v[8])],
                    uv: None,
                });
            }
            b"mesh" => {
                if args.len() != 2 {
                    perr(no, "wrong number of fields")?;
                }
                let mi = match mat_index.get(args[0]) {
                    Some(&mi) => mi,
                    None => perr(no, "unknown material")?,
                };
                let objpath = resolve_mesh_path(scene_path, args[1]);
                let obj = match std::fs::read(&objpath) {
                    Ok(b) => b,
                    Err(_) => return Err(SceneError::Io(objpath)),
                };
                if let Err(mut e) = parse_obj(&obj, mi, &mut prims) {
                    e.path = Some(objpath);
                    return Err(SceneError::Parse(e));
                }
            }
            _ => perr(no, "unknown directive")?,
        }
    }

    if !seen_header {
        perr(0, "missing header")?;
    }
    let (width, height) = match size {
        Some(s) => s,
        None => perr(0, "missing size")?,
    };
    let camera = match camera {
        Some(c) => c,
        None => perr(0, "missing camera")?,
    };
    Ok(Scene { width, height, camera, background, materials, prims, lights, ambient })
}

#[cfg(test)]
mod tests {
    use super::*;

    fn parse(b: &[u8]) -> Result<Scene, SceneError> {
        parse_scene(b, OsStr::new("dir/x.ray"))
    }

    fn line(r: Result<Scene, SceneError>) -> (usize, &'static str) {
        match r {
            Err(SceneError::Parse(e)) => (e.line, e.msg),
            _ => panic!("expected parse error"),
        }
    }

    #[test]
    fn numbers() {
        assert_eq!(parse_number(b"-0").unwrap().to_bits(), (-0.0f64).to_bits());
        assert_eq!(parse_number(b"0.1"), Some(0.1));
        assert_eq!(parse_number(b"1000000"), Some(1e6));
        assert_eq!(parse_number(b"-1000000.0"), Some(-1e6));
        for bad in [&b"1000000.5"[..], b"+1", b".5", b"1.", b"1e3", b"nan", b"inf", b"0.1234567891",
                    b"1234567890123456", b"-", b"", b"1.2.3", b"0,5"] {
            assert_eq!(parse_number(bad), None, "{:?}", std::str::from_utf8(bad));
        }
        assert_eq!(parse_number(b"123456.123456789"), Some(123456123456789.0 / 1e9));
    }

    #[test]
    fn ints_and_names() {
        assert_eq!(parse_int(b"-0", 0, 255), Some(0));
        assert_eq!(parse_int(b"256", 0, 255), None);
        assert_eq!(parse_int(b"99999999999", 0, i64::MAX), None);
        assert!(valid_name(b"_a9"));
        assert!(!valid_name(b"9m"));
        assert!(valid_name(&[b'a'; 64]));
        assert!(!valid_name(&[b'a'; 65]));
    }

    #[test]
    fn errors_and_lines() {
        assert_eq!(line(parse(b"")).0, 0);
        assert_eq!(line(parse(b"raybench 1\n")).1, "missing size");
        assert_eq!(line(parse(b"raybench 1\r\n")).0, 1);
        assert_eq!(line(parse(b"# c\n\nsize 1 1\n")).0, 3);
        let ok = b"raybench 1\nsize 3 1\ncamera 0 0 0 0 0 -1 0 1 0 90\nmaterial m flat 1 2 3\ntriangle m 0 0 0 1 0 0 0 1 0";
        let sc = parse(ok).unwrap();
        assert_eq!((sc.width, sc.height, sc.prims.len()), (3, 1, 1));
        assert_eq!(line(parse(b"raybench 1\nmaterial m flat 1 2 3\ntriangle m 0 0 0 1 0 0 0 1\n")).0, 3);
    }

    #[test]
    fn textures() {
        let t = parse_texture(b"P6\n2 1\n255\n\x01\x02\x03\x04\x05\x06").unwrap();
        assert_eq!((t.w, t.h, t.data.len()), (2, 1, 6));
        let msg = |b: &[u8]| parse_texture(b).unwrap_err().msg;
        assert_eq!(msg(b"P6\n2 1\n255\n\x00"), "bad texture size");
        assert_eq!(msg(b"P6\n02 1\n255\n"), "bad texture header");
        assert_eq!(msg(b"P6\n0 1\n255\n"), "bad texture header");
        assert_eq!(msg(b"P6\n5000 1\n255\n"), "bad texture size");
        assert_eq!(msg(b"P6\n10000 1\n255\n"), "bad texture header");
        assert_eq!(msg(b"P3\n1 1\n255\n"), "bad texture header");
        assert_eq!(msg(b"P6\n# c\n1 1\n255\n\x00\x00\x00"), "bad texture header");
    }

    #[test]
    fn mesh_paths() {
        assert_eq!(resolve_mesh_path(OsStr::new("a/b/s.ray"), b"m.obj"), OsString::from("a/b/m.obj"));
        assert_eq!(resolve_mesh_path(OsStr::new("s.ray"), b"m.obj"), OsString::from("m.obj"));
        assert_eq!(resolve_mesh_path(OsStr::new("a/s.ray"), b"/x/m.obj"), OsString::from("/x/m.obj"));
        assert_eq!(resolve_mesh_path(OsStr::new("a//s.ray"), b"../m.obj"), OsString::from("a//../m.obj"));
    }

    #[test]
    fn obj_rules() {
        let mut p = Vec::new();
        let ok = parse_obj(b"v 0 0 0\nv 1 0 0\nv 0 1 0\nvt 0 0\nf 1 2 3\nf 1/1 2/1 3/1\n", 0, &mut p);
        assert!(ok.is_ok());
        assert_eq!(p.len(), 2);
        let bad = |src: &[u8]| parse_obj(src, 0, &mut Vec::new()).unwrap_err();
        assert_eq!(bad(b"v 0 0 0\nf 1 1 2\n").line, 2);
        assert_eq!(bad(b"v 0 0 0\nf 1 1 1 1\n").msg, "wrong number of fields");
        assert_eq!(bad(b"v 0 0 0\nf 1 1 1/1\n").msg, "mixed face reference forms");
        assert_eq!(bad(b"v 0 0 0\nf 1 1 x/1\n").msg, "bad face reference");
        assert_eq!(bad(b"v 0 0 0\nf 1//1 1//1 1//1\n").msg, "bad face reference");
        assert_eq!(bad(b"v 0 0 0\nf 0 1 1\n").msg, "vertex index out of range");
        assert_eq!(bad(b"v 0 0 0\nf 1/1 1/1 1/1\n").msg, "texture index out of range");
        assert_eq!(bad(b"v 0 0 0\nvn 0 0 1\n").msg, "unknown statement");
    }
}
