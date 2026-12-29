//! Diagnostics: `error CATEGORY PATH OFFSET`.

use std::io::Write;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Category {
    Usage,
    MissingInput,
    BadUtf8,
    FrontMatter,
    MissingTitle,
    BadValue,
    Template,
    Io,
    BadPath,
    Config,
    TemplateCycle,
    UnclosedFence,
    TooDeep,
    OutputCollision,
    BrokenLink,
    BrokenAnchor,
}

impl Category {
    pub fn name(self) -> &'static str {
        match self {
            Category::Usage => "usage",
            Category::MissingInput => "missing-input",
            Category::BadUtf8 => "bad-utf8",
            Category::FrontMatter => "front-matter",
            Category::MissingTitle => "missing-title",
            Category::BadValue => "bad-value",
            Category::Template => "template",
            Category::Io => "io",
            Category::BadPath => "bad-path",
            Category::Config => "config",
            Category::TemplateCycle => "template-cycle",
            Category::UnclosedFence => "unclosed-fence",
            Category::TooDeep => "too-deep",
            Category::OutputCollision => "output-collision",
            Category::BrokenLink => "broken-link",
            Category::BrokenAnchor => "broken-anchor",
        }
    }
}

/// One build error. `path` is relative to SRC for inputs (raw bytes).
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct SiteError {
    pub category: Category,
    pub path: Vec<u8>,
    pub offset: usize,
}

impl SiteError {
    pub fn new(category: Category, path: &[u8], offset: usize) -> SiteError {
        SiteError { category, path: path.to_vec(), offset }
    }

    /// The full stderr line, including the trailing LF.
    pub fn line(&self) -> Vec<u8> {
        let mut out = Vec::with_capacity(self.path.len() + 32);
        out.extend_from_slice(b"error ");
        out.extend_from_slice(self.category.name().as_bytes());
        out.push(b' ');
        out.extend_from_slice(&self.path);
        let _ = writeln!(out, " {}", self.offset);
        out
    }
}

pub type Result<T> = std::result::Result<T, SiteError>;
