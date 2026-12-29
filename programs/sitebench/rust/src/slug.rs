//! Heading slugs.

/// Append the slug of `text` (a heading's plain text; LF counts as space).
pub fn slug_into(out: &mut Vec<u8>, text: &[u8]) {
    let start = out.len();
    let mut pending_dash = false;
    for &c in text {
        let b = match c {
            b'A'..=b'Z' => c + 32,
            b'a'..=b'z' | b'0'..=b'9' | b'_' => c,
            b'-' | b' ' | b'\t' | b'\n' => {
                pending_dash = true;
                continue;
            }
            0x80..=0xff => c,
            _ => continue,
        };
        // A run of dashes collapses to one; leading dashes are dropped.
        if pending_dash && out.len() > start {
            out.push(b'-');
        }
        pending_dash = false;
        out.push(b);
    }
    if out.len() == start {
        out.extend_from_slice(b"section");
    }
}

pub fn slug(text: &[u8]) -> Vec<u8> {
    let mut out = Vec::new();
    slug_into(&mut out, text);
    out
}

#[cfg(test)]
mod tests {
    use super::slug;

    #[test]
    fn slugs() {
        assert_eq!(slug(b"Hello, World!"), b"hello-world".to_vec());
        assert_eq!(slug(b" -a--b- "), b"a-b".to_vec());
        assert_eq!(slug(b"a.-.b"), b"a-b".to_vec());
        assert_eq!(slug(b"?!"), b"section".to_vec());
        assert_eq!(slug("Café x".as_bytes()), "café-x".as_bytes().to_vec());
        assert_eq!(slug(b"a_B"), b"a_b".to_vec());
        assert_eq!(slug(b"a\nb"), b"a-b".to_vec());
    }
}
