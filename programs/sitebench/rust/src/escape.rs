//! Output escaping: HTML text/attributes, XML (sitemap) and JSON strings.

fn escape_with(out: &mut Vec<u8>, text: &[u8], apos: bool) {
    let mut last = 0;
    for (i, &b) in text.iter().enumerate() {
        let rep: &[u8] = match b {
            b'&' => b"&amp;",
            b'<' => b"&lt;",
            b'>' => b"&gt;",
            b'"' => b"&quot;",
            b'\'' if apos => b"&apos;",
            _ => continue,
        };
        out.extend_from_slice(&text[last..i]);
        out.extend_from_slice(rep);
        last = i + 1;
    }
    out.extend_from_slice(&text[last..]);
}

/// Append `text` with `& < > "` escaped (text and attribute values).
pub fn escape_into(out: &mut Vec<u8>, text: &[u8]) {
    escape_with(out, text, false);
}

/// Sitemap locations: the text rule plus `'` as `&apos;`.
pub fn xml_escape_into(out: &mut Vec<u8>, text: &[u8]) {
    escape_with(out, text, true);
}

pub fn escape(text: &[u8]) -> Vec<u8> {
    let mut out = Vec::with_capacity(text.len());
    escape_into(&mut out, text);
    out
}

/// Append a JSON string literal: `"` and `\` backslash-escaped, bytes below
/// 0x20 as `\u00xx`, everything else copied.
pub fn json_string_into(out: &mut Vec<u8>, text: &[u8]) {
    const HEX: &[u8; 16] = b"0123456789abcdef";
    out.push(b'"');
    for &c in text {
        match c {
            b'"' => out.extend_from_slice(b"\\\""),
            b'\\' => out.extend_from_slice(b"\\\\"),
            0..=0x1f => {
                out.extend_from_slice(b"\\u00");
                out.push(HEX[(c >> 4) as usize]);
                out.push(HEX[(c & 15) as usize]);
            }
            _ => out.push(c),
        }
    }
    out.push(b'"');
}

#[cfg(test)]
mod tests {
    #[test]
    fn escapes() {
        assert_eq!(super::escape(b"a&<b>\"c'"), b"a&amp;&lt;b&gt;&quot;c'".to_vec());
        let mut x = Vec::new();
        super::xml_escape_into(&mut x, b"a'&");
        assert_eq!(x, b"a&apos;&amp;".to_vec());
        let mut j = Vec::new();
        super::json_string_into(&mut j, b"a\"\\\n\x1f\xc3\xa9");
        assert_eq!(j, b"\"a\\\"\\\\\\u000a\\u001f\xc3\xa9\"".to_vec());
    }
}
