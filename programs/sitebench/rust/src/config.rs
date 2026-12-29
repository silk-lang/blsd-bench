//! `site.conf`: `title` and `base_url`.

use crate::diag::{Category, Result, SiteError};
use crate::frontmatter::parse_entry;
use crate::text::{invalid_utf8_offset, is_blank, split_lines};

pub const PATH: &[u8] = b"site.conf";

#[derive(Clone, Debug, Default)]
pub struct Config {
    pub title: Vec<u8>,
    pub base_url: Vec<u8>,
}

fn valid_base_url(v: &[u8]) -> bool {
    (v.starts_with(b"http://") || v.starts_with(b"https://"))
        && v.ends_with(b"/")
        && v.iter().all(|&c| c > 0x20 && c != b'"' && c != b'<' && c != b'>')
}

pub fn parse(data: &[u8]) -> Result<Config> {
    let err = |c, off| Err(SiteError::new(c, PATH, off));
    if let Some(off) = invalid_utf8_offset(data) {
        return err(Category::BadUtf8, off);
    }
    let (mut title, mut base_url): (Option<Vec<u8>>, Option<Vec<u8>>) = (None, None);
    for s in split_lines(data) {
        if is_blank(data, s) {
            continue;
        }
        let Some((key, value)) = parse_entry(data, s) else {
            return err(Category::Config, s.start);
        };
        let v = value.of(data);
        let (slot, ok) = match key.of(data) {
            b"title" => (&mut title, !v.is_empty()),
            b"base_url" => (&mut base_url, valid_base_url(v)),
            _ => return err(Category::Config, s.start),
        };
        if slot.is_some() {
            return err(Category::Config, s.start);
        }
        if !ok {
            return err(Category::BadValue, s.start);
        }
        *slot = Some(v.to_vec());
    }
    match (title, base_url) {
        (Some(title), Some(base_url)) => Ok(Config { title, base_url }),
        _ => err(Category::Config, data.len()),
    }
}
