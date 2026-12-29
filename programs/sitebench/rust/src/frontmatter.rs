//! `key: value` entries (site.conf and front matter) and page front matter.

use crate::diag::{Category, Result, SiteError};
use crate::text::{is_blank, is_ws, trim_span, Span};

fn is_key_byte(b: u8) -> bool {
    b.is_ascii_alphanumeric() || b == b'_' || b == b'-'
}

/// One `key: value` line: key `[A-Za-z0-9_-]+` at column 0, `:`, then end of
/// line or space/tab and the value (trimmed). `None` if not an entry.
pub fn parse_entry(data: &[u8], s: Span) -> Option<(Span, Span)> {
    let text = s.of(data);
    let colon = text.iter().position(|&b| b == b':')?;
    if colon == 0 || !text[..colon].iter().all(|&b| is_key_byte(b)) {
        return None;
    }
    let rest = Span::new(s.start + colon + 1, s.end);
    if !rest.is_empty() && !is_ws(data[rest.start]) {
        return None;
    }
    Some((Span::new(s.start, s.start + colon), trim_span(data, rest)))
}

/// `-?[0-9]+`, no leading zeros, no `-0`, absolute value <= 1000000.
pub fn parse_weight(v: &[u8]) -> Option<i32> {
    let (neg, d) = match v.split_first() {
        Some((b'-', rest)) => (true, rest),
        _ => (false, v),
    };
    if d.is_empty() || d.len() > 7 || !d.iter().all(u8::is_ascii_digit) || (d.len() > 1 && d[0] == b'0') {
        return None;
    }
    if neg && d == b"0" {
        return None;
    }
    let n = d.iter().fold(0i32, |acc, &c| acc * 10 + (c - b'0') as i32);
    if n > 1_000_000 {
        return None;
    }
    Some(if neg { -n } else { n })
}

fn trim_spaces(t: &[u8]) -> &[u8] {
    let a = t.iter().take_while(|&&b| b == b' ').count();
    let b = t[a..].iter().rev().take_while(|&&b| b == b' ').count();
    &t[a..t.len() - b]
}

/// `[a, b]` with items `[a-z0-9-]+` (trimmed of spaces), no duplicates.
pub fn parse_tags(v: &[u8]) -> Option<Vec<Vec<u8>>> {
    if v.len() < 2 || v[0] != b'[' || v[v.len() - 1] != b']' {
        return None;
    }
    let inner = &v[1..v.len() - 1];
    let mut tags: Vec<Vec<u8>> = Vec::new();
    if trim_spaces(inner).is_empty() {
        return Some(tags);
    }
    for part in inner.split(|&b| b == b',') {
        let t = trim_spaces(part);
        let ok = !t.is_empty() && t.iter().all(|&b| b.is_ascii_lowercase() || b.is_ascii_digit() || b == b'-');
        if !ok || tags.iter().any(|x| x == t) {
            return None;
        }
        tags.push(t.to_vec());
    }
    Some(tags)
}

/// Validated front matter of one page.
#[derive(Clone, Debug, Default)]
pub struct FrontMatter {
    pub title: Vec<u8>,
    pub weight: i32,
    pub tags: Vec<Vec<u8>>,
    pub draft: bool,
    /// Page template name; `page` by default.
    pub template: Vec<u8>,
    /// File offset of the `template:` line, if present.
    pub template_off: Option<usize>,
    /// Index of the first body line.
    pub body_line: usize,
}

/// Parse and validate the front matter. `is_page_template` decides the
/// `template` key.
pub fn parse(data: &[u8], lines: &[Span], path: &[u8], is_page_template: &dyn Fn(&[u8]) -> bool) -> Result<FrontMatter> {
    let err = |c, off| Err(SiteError::new(c, path, off));
    if lines.is_empty() || lines[0].of(data) != b"---" {
        return err(Category::FrontMatter, 0);
    }
    let mut fm = FrontMatter { template: b"page".to_vec(), ..FrontMatter::default() };
    // title, weight, tags, draft, template
    let mut seen = [false; 5];
    for (i, &s) in lines.iter().enumerate().skip(1) {
        let off = s.start;
        if s.of(data) == b"---" {
            if !seen[0] {
                return err(Category::MissingTitle, off);
            }
            fm.body_line = i + 1;
            return Ok(fm);
        }
        if is_blank(data, s) {
            continue;
        }
        let Some((key, value)) = parse_entry(data, s) else {
            return err(Category::FrontMatter, off);
        };
        let k = match key.of(data) {
            b"title" => 0,
            b"weight" => 1,
            b"tags" => 2,
            b"draft" => 3,
            b"template" => 4,
            _ => return err(Category::FrontMatter, off),
        };
        if seen[k] {
            return err(Category::FrontMatter, off);
        }
        seen[k] = true;
        let v = value.of(data);
        let ok = match k {
            0 => {
                fm.title = v.to_vec();
                !v.is_empty()
            }
            1 => parse_weight(v).map(|w| fm.weight = w).is_some(),
            2 => parse_tags(v).map(|t| fm.tags = t).is_some(),
            3 => {
                fm.draft = v == b"true";
                v == b"true" || v == b"false"
            }
            _ => {
                fm.template = v.to_vec();
                fm.template_off = Some(off);
                is_page_template(v)
            }
        };
        if !ok {
            return err(Category::BadValue, off);
        }
    }
    err(Category::FrontMatter, data.len())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn weights_and_tags() {
        assert_eq!(parse_weight(b"-12"), Some(-12));
        assert_eq!(parse_weight(b"1000000"), Some(1000000));
        for bad in [&b"-0"[..], b"01", b"1000001", b"", b"-", b"+1", b"12345678"] {
            assert_eq!(parse_weight(bad), None);
        }
        assert_eq!(parse_tags(b"[ ]"), Some(vec![]));
        assert_eq!(parse_tags(b"[a, b-1 ]"), Some(vec![b"a".to_vec(), b"b-1".to_vec()]));
        assert_eq!(parse_tags(b"[a,a]"), None);
        assert_eq!(parse_tags(b"[a,]"), None);
        assert_eq!(parse_tags(b"[\t]"), None);
    }
}
