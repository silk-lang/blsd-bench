//! RBRAYS1 ray streams and RBHITS1 hit records (spec m2.1).

pub const RAYS_MAGIC: &[u8; 8] = b"RBRAYS1\n";
pub const HITS_MAGIC: &[u8; 8] = b"RBHITS1\n";
pub const MAX_RAYS: u64 = 100_000_000;

/// Rays as `[ox, oy, oz, dx, dy, dz]`. Errors are messages for
/// `parse: <path>:0: <msg>`.
pub fn parse_rays(data: &[u8]) -> Result<Vec<[f64; 6]>, &'static str> {
    if data.len() < 16 || &data[..8] != RAYS_MAGIC {
        return Err("bad ray file header");
    }
    let n = u64::from_le_bytes(data[8..16].try_into().unwrap());
    if n > MAX_RAYS || data.len() as u64 != 16 + 48 * n {
        return Err("bad ray file size");
    }
    let mut rays = Vec::with_capacity(n as usize);
    for rec in data[16..].chunks_exact(48) {
        let mut v = [0.0f64; 6];
        for (k, x) in v.iter_mut().enumerate() {
            *x = f64::from_le_bytes(rec[8 * k..8 * k + 8].try_into().unwrap());
        }
        if !v.iter().all(|x| x.is_finite()) {
            return Err("non-finite ray");
        }
        if v[3] == 0.0 && v[4] == 0.0 && v[5] == 0.0 {
            return Err("zero ray direction");
        }
        rays.push(v);
    }
    Ok(rays)
}

/// Encode hits; a miss (id < 0) is written as -1 with distance 0.0.
pub fn encode_hits(hits: &[(i64, f64)]) -> Vec<u8> {
    let mut out = Vec::with_capacity(16 + 16 * hits.len());
    out.extend_from_slice(HITS_MAGIC);
    out.extend_from_slice(&(hits.len() as u64).to_le_bytes());
    for &(id, t) in hits {
        let (id, t) = if id >= 0 { (id, t) } else { (-1, 0.0) };
        out.extend_from_slice(&id.to_le_bytes());
        out.extend_from_slice(&t.to_le_bytes());
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    fn stream(n: u64, vals: &[f64]) -> Vec<u8> {
        let mut b = RAYS_MAGIC.to_vec();
        b.extend_from_slice(&n.to_le_bytes());
        for v in vals {
            b.extend_from_slice(&v.to_le_bytes());
        }
        b
    }

    #[test]
    fn validation() {
        assert_eq!(parse_rays(&stream(0, &[])).unwrap().len(), 0);
        assert_eq!(parse_rays(&stream(1, &[0.0, 0.0, 0.0, 0.0, 0.0, -1.0])).unwrap().len(), 1);
        assert!(parse_rays(b"RBRAYS1\n").is_err());
        assert!(parse_rays(&stream(2, &[0.0, 0.0, 0.0, 0.0, 0.0, -1.0])).is_err());
        assert!(parse_rays(&stream(u64::MAX, &[])).is_err());
        assert!(parse_rays(&stream(1, &[0.0, 0.0, 0.0, -0.0, 0.0, 0.0])).is_err());
        assert!(parse_rays(&stream(1, &[f64::NAN, 0.0, 0.0, 1.0, 0.0, 0.0])).is_err());
        let mut b = stream(0, &[]);
        b[0] = b'X';
        assert!(parse_rays(&b).is_err());
    }

    #[test]
    fn hits_layout() {
        let b = encode_hits(&[(3, 2.5), (-1, 1e30)]);
        assert_eq!(b.len(), 48);
        assert_eq!(&b[32..48], &[0xff; 8].iter().chain([0u8; 8].iter()).copied().collect::<Vec<u8>>()[..]);
    }
}
