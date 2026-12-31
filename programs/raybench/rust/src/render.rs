//! Renderer (spec m3.1): Lambert + ambient + hard shadows, mirror, glass,
//! textures, jittered supersampling, and a tiled multi-threaded loop.
//! All binary64 in the spec's order; only sqrt and floor.

use crate::bvh::Bvh;
use crate::camera::Camera;
use crate::intersect::{hit_triangle, Counters, GPrim};
use crate::sampling;
use crate::scene::{MatKind, Prim, Scene, Texture};
use crate::vecmath::{cross, dot, normalize, sub, Vec3, TMAX, TMIN};
use std::sync::atomic::{AtomicUsize, Ordering};
use std::thread;

pub const OFFSET: f64 = 1e-6;
pub const TILE: u32 = 16;
/// Scale of the ambient term in `shade`.
const AMBIENT_GAIN: f64 = 1.0;

pub struct Options {
    pub workers: u32,
    pub spp: u32,
    pub depth: u32,
    pub seed: u64,
}

/// All counters of one worker (summed after the join).
#[derive(Clone, Copy, Debug, Default)]
pub struct RenderStats {
    pub primary: u64,
    pub shadow: u64,
    pub secondary: u64,
    pub trav: Counters,
}

impl RenderStats {
    fn add(&mut self, o: &RenderStats) {
        self.primary += o.primary;
        self.shadow += o.shadow;
        self.secondary += o.secondary;
        self.trav.nodes += o.trav.nodes;
        self.trav.boxes += o.trav.boxes;
        self.trav.prims += o.trav.prims;
    }
}

#[inline]
pub fn quantize(x: f64) -> u8 {
    let y = if x < 0.0 {
        0.0
    } else if x > 1.0 {
        1.0
    } else {
        x
    };
    (255.0 * y + 0.5).floor() as u8
}

#[inline]
fn offset(p: Vec3, n: Vec3, s: f64) -> Vec3 {
    Vec3::new(p.x + n.x * s, p.y + n.y * s, p.z + n.z * s)
}

#[inline]
fn reflect(d: Vec3, n: Vec3) -> Vec3 {
    let dn2 = 2.0 * dot(d, n);
    normalize(Vec3::new(d.x - n.x * dn2, d.y - n.y * dn2, d.z - n.z * dn2))
}

fn texel(tex: &Texture, s: f64, t: f64) -> [f64; 3] {
    let fs = s - s.floor();
    let ft = t - t.floor();
    // `as usize` truncates toward zero like Python's int() for these
    // non-negative values.
    let mut x = (fs * tex.w as f64) as usize;
    if x >= tex.w {
        x = tex.w - 1;
    }
    let mut y = (ft * tex.h as f64) as usize;
    if y >= tex.h {
        y = tex.h - 1;
    }
    let row = tex.h - 1 - y;
    let k = (row * tex.w + x) * 3;
    [tex.data[k] as f64 / 255.0, tex.data[k + 1] as f64 / 255.0, tex.data[k + 2] as f64 / 255.0]
}

/// Read-only render state shared by every worker.
struct Renderer<'a> {
    sc: &'a Scene,
    bvh: Bvh,
    /// Intersection data indexed by primitive ID.
    geo: Vec<GPrim>,
    /// Material index per primitive ID.
    mat: Vec<u32>,
    bg: [f64; 3],
    cam: Camera,
    opts: &'a Options,
}

/// Per-worker scratch: traversal stack and counters.
struct Ctx {
    stack: Vec<(u32, f64)>,
    st: RenderStats,
}

impl<'a> Renderer<'a> {
    fn trace(&self, o: Vec3, d: Vec3, k: u32, cx: &mut Ctx) -> [f64; 3] {
        let (pid, t) = self.bvh.closest(o, d, TMIN, TMAX, &mut cx.stack, &mut cx.st.trav);
        if pid < 0 {
            return self.bg;
        }
        let pid = pid as usize;
        let mat = &self.sc.materials[self.mat[pid] as usize];
        if let MatKind::Flat(c) = &mat.kind {
            return *c;
        }
        let p = Vec3::new(o.x + d.x * t, o.y + d.y * t, o.z + d.z * t);
        let g = &self.geo[pid];
        let ng = if g.sphere { normalize(sub(p, g.a)) } else { normalize(cross(g.b, g.c)) };
        let (n, front) = if dot(d, ng) < 0.0 { (ng, true) } else { (Vec3::new(-ng.x, -ng.y, -ng.z), false) };
        match &mat.kind {
            MatKind::Diffuse(alb) => self.shade(p, n, *alb, cx),
            MatKind::Textured(tex) => {
                let (s, tt) = if g.sphere {
                    (0.5 + ng.x * 0.5, 0.5 + ng.y * 0.5)
                } else {
                    let (_, u, v) = hit_triangle(o, d, g.a, g.b, g.c, TMIN, TMAX).unwrap_or((0.0, 0.0, 0.0));
                    match &self.sc.prims[pid] {
                        Prim::Triangle { uv: Some(uv), .. } => {
                            let w = (1.0 - u) - v;
                            (
                                (uv[0][0] * w + uv[1][0] * u) + uv[2][0] * v,
                                (uv[0][1] * w + uv[1][1] * u) + uv[2][1] * v,
                            )
                        }
                        _ => (u, v),
                    }
                };
                let alb = texel(tex, s, tt);
                self.shade(p, n, alb, cx)
            }
            _ if k == 0 => [0.0, 0.0, 0.0],
            MatKind::Mirror(tint) => {
                let r = reflect(d, n);
                cx.st.secondary += 1;
                let c = self.trace(offset(p, n, OFFSET), r, k - 1, cx);
                [tint[0] * c[0], tint[1] * c[1], tint[2] * c[2]]
            }
            MatKind::Glass(ior) => {
                let eta = if front { 1.0 / *ior } else { *ior };
                let cosi = -dot(d, n);
                let kk = 1.0 - (eta * eta) * (1.0 - cosi * cosi);
                cx.st.secondary += 1;
                if kk < 0.0 {
                    return self.trace(offset(p, n, OFFSET), reflect(d, n), k - 1, cx);
                }
                let f = eta * cosi - kk.sqrt();
                let dir = normalize(Vec3::new(d.x * eta + n.x * f, d.y * eta + n.y * f, d.z * eta + n.z * f));
                self.trace(offset(p, n, -OFFSET), dir, k - 1, cx)
            }
            MatKind::Flat(c) => *c,
        }
    }

    fn shade(&self, p: Vec3, n: Vec3, alb: [f64; 3], cx: &mut Ctx) -> [f64; 3] {
        let amb = self.sc.ambient;
        let mut acc = [(alb[0] * amb[0]) * AMBIENT_GAIN, (alb[1] * amb[1]) * AMBIENT_GAIN, (alb[2] * amb[2]) * AMBIENT_GAIN];
        let so = offset(p, n, OFFSET);
        for li in &self.sc.lights {
            let l = sub(li.pos, p);
            let dist2 = dot(l, l);
            let dist = dist2.sqrt();
            if dist == 0.0 {
                continue;
            }
            let l = Vec3::new(l.x / dist, l.y / dist, l.z / dist);
            let ndl = dot(n, l);
            if ndl <= 0.0 {
                continue;
            }
            cx.st.shadow += 1;
            let (hid, _) = self.bvh.closest(so, l, TMIN, dist, &mut cx.stack, &mut cx.st.trav);
            if hid >= 0 {
                continue;
            }
            let f = ndl / dist2;
            for a in 0..3 {
                acc[a] = acc[a] + alb[a] * (li.rgb[a] * f);
            }
        }
        acc
    }

    fn pixel(&self, i: u32, j: u32, cx: &mut Ctx) -> [u8; 3] {
        let spp = self.opts.spp;
        let pix = j as u64 * self.sc.width as u64 + i as u64;
        let mut acc = [0.0f64; 3];
        for s in 0..spp {
            let (sx, sy) = if spp == 1 {
                (0.5, 0.5)
            } else {
                (sampling::rand01(self.opts.seed, pix, s as u64, 0), sampling::rand01(self.opts.seed, pix, s as u64, 1))
            };
            let (o, d) = self.cam.ray(i, j, sx, sy);
            cx.st.primary += 1;
            let c = self.trace(o, d, self.opts.depth, cx);
            for a in 0..3 {
                acc[a] = acc[a] + c[a];
            }
        }
        let n = spp as f64;
        [quantize(acc[0] / n), quantize(acc[1] / n), quantize(acc[2] / n)]
    }
}

/// What one worker produced: the tiles it took (in the order taken), their
/// pixels concatenated (each tile row-major), and its counters.
#[derive(Default)]
struct WorkerOut {
    tiles: Vec<usize>,
    pixels: Vec<u8>,
    st: RenderStats,
}

/// Render to a row-major RGB buffer (rows top to bottom). Returns the
/// buffer, the summed counters and the number of tiles each worker rendered.
pub fn render(sc: &Scene, bvh: Bvh, opts: &Options) -> (Vec<u8>, RenderStats, Vec<usize>) {
    let geo: Vec<GPrim> = sc.prims.iter().enumerate().map(|(i, p)| GPrim::new(i as u32, p)).collect();
    let mat: Vec<u32> = sc.prims.iter().map(|p| p.material() as u32).collect();
    let bg = [sc.background[0] as f64 / 255.0, sc.background[1] as f64 / 255.0, sc.background[2] as f64 / 255.0];
    let r = Renderer { sc, bvh, geo, mat, bg, cam: Camera::new(sc), opts };

    let (w, h) = (sc.width, sc.height);
    let tx_n = ((w + TILE - 1) / TILE) as usize;
    let ty_n = ((h + TILE - 1) / TILE) as usize;
    let ntiles = tx_n * ty_n;
    let tile_rect = |t: usize| -> (u32, u32, u32, u32) {
        let x0 = (t % tx_n) as u32 * TILE;
        let y0 = (t / tx_n) as u32 * TILE;
        (x0, y0, (x0 + TILE).min(w), (y0 + TILE).min(h))
    };
    let next = AtomicUsize::new(0);
    let nworkers = opts.workers.max(1) as usize;

    let work = || -> WorkerOut {
        let mut cx = Ctx { stack: Vec::with_capacity(128), st: RenderStats::default() };
        let mut out = WorkerOut::default();
        loop {
            let t = next.fetch_add(1, Ordering::Relaxed);
            if t >= ntiles {
                break;
            }
            let (x0, y0, x1, y1) = tile_rect(t);
            out.tiles.push(t);
            for j in y0..y1 {
                for i in x0..x1 {
                    out.pixels.extend_from_slice(&r.pixel(i, j, &mut cx));
                }
            }
        }
        out.st = cx.st;
        out
    };

    let mut outs: Vec<WorkerOut> = if nworkers == 1 {
        vec![work()]
    } else {
        thread::scope(|s| {
            // The threads that do start take the tiles of the others, too.
            let hs: Vec<_> = (0..nworkers).map_while(|_| thread::Builder::new().spawn_scoped(s, &work).ok()).collect();
            if hs.is_empty() {
                return vec![work()];
            }
            hs.into_iter().map(|h| h.join().expect("worker panicked")).collect()
        })
    };
    outs.resize_with(nworkers, WorkerOut::default);

    let mut img = vec![0u8; w as usize * h as usize * 3];
    let mut st = RenderStats::default();
    let mut counts = Vec::with_capacity(outs.len());
    for o in &outs {
        st.add(&o.st);
        counts.push(o.tiles.len());
        let mut k = 0;
        for &t in &o.tiles {
            let (x0, y0, x1, y1) = tile_rect(t);
            let row = (x1 - x0) as usize * 3;
            for j in y0..y1 {
                let dst = (j as usize * w as usize + x0 as usize) * 3;
                img[dst..dst + row].copy_from_slice(&o.pixels[k..k + row]);
                k += row;
            }
        }
    }
    (img, st, counts)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn quantize_rule() {
        assert_eq!(quantize(-0.1), 0);
        assert_eq!(quantize(2.0), 255);
        assert_eq!(quantize(0.5), 128);
        assert_eq!(quantize(f64::NAN), 0);
    }
}
