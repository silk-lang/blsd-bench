//! BVH build, summary digest and stack traversal (spec m2.1).
//!
//! Flat preorder layout: a node's left child is the next node; interior
//! nodes store their right child index. Leaves index `order` (and `prims`,
//! the intersection data permuted into the same order).

use crate::intersect::{fmax, fmin, hit_box, prim_bounds, Counters, GPrim, Ray, ROBUST};
use crate::scene::Prim;
use crate::vecmath::Vec3;

pub const LEAF_MAX: usize = 4;
const FNV_OFFSET: u64 = 0xcbf29ce484222325;
const FNV_PRIME: u64 = 0x100000001b3;

#[derive(Clone, Copy, Debug)]
pub struct Node {
    pub lo: [f64; 3],
    pub hi: [f64; 3],
    /// Interior: right child index. Leaf: offset into `order`.
    pub idx: u32,
    /// 0 for interior nodes, 1..4 for leaves.
    pub count: u32,
}

pub struct Bvh {
    pub nodes: Vec<Node>,
    pub order: Vec<u32>,
    pub prims: Vec<GPrim>,
    pub leaves: usize,
    pub depth: usize,
}

impl Bvh {
    pub fn build(prims: &[Prim]) -> Bvh {
        let n = prims.len();
        let mut bvh = Bvh { nodes: Vec::new(), order: Vec::new(), prims: Vec::new(), leaves: 0, depth: 0 };
        if n == 0 {
            return bvh;
        }
        let bounds: Vec<([f64; 3], [f64; 3])> = prims.iter().map(prim_bounds).collect();
        let cent: Vec<[f64; 3]> = bounds
            .iter()
            .map(|(lo, hi)| [(lo[0] + hi[0]) * 0.5, (lo[1] + hi[1]) * 0.5, (lo[2] + hi[2]) * 0.5])
            .collect();
        let mut ids: Vec<u32> = (0..n as u32).collect();
        bvh.nodes.reserve(2 * n / LEAF_MAX + 1);
        // (start, end, parent to patch with this node's index, depth)
        let mut stack: Vec<(usize, usize, Option<usize>, usize)> = vec![(0, n, None, 0)];
        while let Some((s, e, parent, depth)) = stack.pop() {
            let idx = bvh.nodes.len();
            if let Some(p) = parent {
                bvh.nodes[p].idx = idx as u32;
            }
            if depth > bvh.depth {
                bvh.depth = depth;
            }
            let (mut lo, mut hi) = bounds[ids[s] as usize];
            for &id in &ids[s + 1..e] {
                let b = &bounds[id as usize];
                for a in 0..3 {
                    lo[a] = fmin(lo[a], b.0[a]);
                    hi[a] = fmax(hi[a], b.1[a]);
                }
            }
            let cnt = e - s;
            if cnt <= LEAF_MAX {
                bvh.nodes.push(Node { lo, hi, idx: s as u32, count: cnt as u32 });
                bvh.leaves += 1;
                continue;
            }
            let mut clo = cent[ids[s] as usize];
            let mut chi = clo;
            for &id in &ids[s + 1..e] {
                let c = &cent[id as usize];
                for a in 0..3 {
                    clo[a] = fmin(clo[a], c[a]);
                    chi[a] = fmax(chi[a], c[a]);
                }
            }
            let ext = [chi[0] - clo[0], chi[1] - clo[1], chi[2] - clo[2]];
            let mut axis = 0;
            if ext[1] > ext[axis] {
                axis = 1;
            }
            if ext[2] > ext[axis] {
                axis = 2;
            }
            // Keys (center, id) are unique, so an unstable sort is exact.
            ids[s..e].sort_unstable_by(|&x, &y| {
                cent[x as usize][axis].partial_cmp(&cent[y as usize][axis]).unwrap().then(x.cmp(&y))
            });
            let mid = s + cnt / 2;
            bvh.nodes.push(Node { lo, hi, idx: 0, count: 0 });
            stack.push((mid, e, Some(idx), depth + 1));
            stack.push((s, mid, None, depth + 1));
        }
        bvh.prims = ids.iter().map(|&id| GPrim::new(id, &prims[id as usize])).collect();
        bvh.order = ids;
        bvh
    }

    /// 64-bit FNV-1a over the serialized nodes (spec m2.1 "Summary").
    pub fn digest(&self) -> u64 {
        fn feed(h: &mut u64, bytes: &[u8]) {
            for &b in bytes {
                *h ^= b as u64;
                *h = h.wrapping_mul(FNV_PRIME);
            }
        }
        let mut h = FNV_OFFSET;
        for nd in &self.nodes {
            if nd.count == 0 {
                feed(&mut h, &[0]);
                feed(&mut h, &nd.idx.to_le_bytes());
            } else {
                feed(&mut h, &[1]);
                feed(&mut h, &nd.count.to_le_bytes());
                for k in nd.idx..nd.idx + nd.count {
                    feed(&mut h, &self.order[k as usize].to_le_bytes());
                }
            }
            for v in nd.lo.iter().chain(nd.hi.iter()) {
                feed(&mut h, &v.to_le_bytes());
            }
        }
        h
    }

    pub fn summary(&self, primitives: usize) -> String {
        format!(
            "raybench-bvh 1\nprimitives {}\nnodes {}\nleaves {}\ndepth {}\ndigest {:016x}\n",
            primitives,
            self.nodes.len(),
            self.leaves,
            self.depth,
            self.digest()
        )
    }

    /// Closest hit by stack traversal. `stack` is scratch space reused
    /// across rays. Returns (id or -1, t).
    #[inline]
    pub fn closest(
        &self,
        o: Vec3,
        d: Vec3,
        tmin: f64,
        tmax: f64,
        stack: &mut Vec<(u32, f64)>,
        ctr: &mut Counters,
    ) -> (i64, f64) {
        let mut best_t = tmax;
        let mut best_id: i64 = -1;
        let nodes = &self.nodes[..];
        if nodes.is_empty() {
            return (best_id, best_t);
        }
        let ray = Ray::new(o, d);
        ctr.boxes += 1;
        let tn = match hit_box(&ray, &nodes[0].lo, &nodes[0].hi, tmin, best_t) {
            Some(t) => t,
            None => return (best_id, best_t),
        };
        stack.clear();
        stack.push((0, tn));
        let (mut cn, mut cb, mut cp) = (0u64, 0u64, 0u64);
        while let Some((i, tn)) = stack.pop() {
            if tn > best_t * ROBUST {
                continue;
            }
            cn += 1;
            let nd = &nodes[i as usize];
            if nd.count > 0 {
                let s = nd.idx as usize;
                let e = s + nd.count as usize;
                cp += nd.count as u64;
                for g in &self.prims[s..e] {
                    if let Some(t) = g.hit(o, d, tmin, best_t) {
                        let pid = g.id as i64;
                        if t < best_t || pid < best_id {
                            best_t = t;
                            best_id = pid;
                        }
                    }
                }
                continue;
            }
            let li = i + 1;
            let ri = nd.idx;
            cb += 2;
            let ln = &nodes[li as usize];
            let rn = &nodes[ri as usize];
            let tl = hit_box(&ray, &ln.lo, &ln.hi, tmin, best_t);
            let tr = hit_box(&ray, &rn.lo, &rn.hi, tmin, best_t);
            match (tl, tr) {
                (Some(tl), Some(tr)) => {
                    if tr < tl {
                        stack.push((li, tl));
                        stack.push((ri, tr));
                    } else {
                        stack.push((ri, tr));
                        stack.push((li, tl));
                    }
                }
                (Some(tl), None) => stack.push((li, tl)),
                (None, Some(tr)) => stack.push((ri, tr)),
                (None, None) => {}
            }
        }
        ctr.nodes += cn;
        ctr.boxes += cb;
        ctr.prims += cp;
        (best_id, best_t)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::intersect::closest_brute;
    use crate::vecmath::{TMAX, TMIN};

    fn tri(x: f64, y: f64, z: f64) -> Prim {
        Prim::Triangle {
            material: 0,
            v: [Vec3::new(x, y, z), Vec3::new(x + 1.0, y, z), Vec3::new(x, y + 1.0, z)],
            uv: None,
        }
    }

    #[test]
    fn empty_and_single() {
        let b = Bvh::build(&[]);
        assert_eq!(b.nodes.len(), 0);
        assert_eq!(b.summary(0), "raybench-bvh 1\nprimitives 0\nnodes 0\nleaves 0\ndepth 0\ndigest cbf29ce484222325\n");
        let b = Bvh::build(&[tri(0.0, 0.0, 0.0)]);
        assert_eq!((b.nodes.len(), b.leaves, b.depth), (1, 1, 0));
    }

    #[test]
    fn preorder_and_brute_agree() {
        let mut prims = Vec::new();
        for i in 0..37 {
            let f = i as f64;
            prims.push(tri((f * 7.0) % 5.0 - 2.0, (f * 3.0) % 4.0 - 2.0, -(f % 6.0) - 1.0));
        }
        prims.push(Prim::Sphere { material: 0, center: Vec3::new(0.0, 0.0, -4.0), radius: 1.0 });
        let b = Bvh::build(&prims);
        let mut sorted = b.order.clone();
        sorted.sort();
        assert_eq!(sorted, (0..prims.len() as u32).collect::<Vec<_>>());
        for (i, nd) in b.nodes.iter().enumerate() {
            if nd.count == 0 {
                assert!(nd.idx as usize > i + 1);
            }
        }
        let geo: Vec<GPrim> = prims.iter().enumerate().map(|(i, p)| GPrim::new(i as u32, p)).collect();
        let mut st = Vec::new();
        let mut c1 = Counters::default();
        let mut c2 = Counters::default();
        let o = Vec3::new(0.1, 0.2, 3.0);
        for k in 0..50 {
            let d = crate::vecmath::normalize(Vec3::new((k as f64) * 0.01 - 0.25, 0.13 - (k as f64) * 0.005, -1.0));
            let a = b.closest(o, d, TMIN, TMAX, &mut st, &mut c1);
            let r = closest_brute(&geo, o, d, TMIN, TMAX, &mut c2);
            assert_eq!(a.0, r.0);
            assert_eq!(a.1.to_bits(), r.1.to_bits());
        }
    }
}
