//! Discovery and file IO: the `content/` walk and whole-file reads/writes.

use std::ffi::OsStr;
use std::fs;
use std::io;
use std::os::unix::ffi::OsStrExt;
use std::path::{Path, PathBuf};

/// Join a base directory with a relative byte path.
pub fn join(base: &Path, rel: &[u8]) -> PathBuf {
    base.join(OsStr::from_bytes(rel))
}

/// Relative paths (bytes, starting with `content/`) of every regular `.md`
/// file under `SRC/content`, sorted by unsigned bytes. Symlinks are never
/// followed or reported.
pub fn discover_pages(src: &Path) -> io::Result<Vec<Vec<u8>>> {
    let mut found = Vec::new();
    walk(&src.join("content"), b"content".to_vec(), &mut found)?;
    found.sort_unstable();
    Ok(found)
}

fn walk(dir: &Path, rel: Vec<u8>, found: &mut Vec<Vec<u8>>) -> io::Result<()> {
    for ent in fs::read_dir(dir)? {
        let ent = ent?;
        let ft = ent.file_type()?; // does not follow symlinks
        if ft.is_symlink() {
            continue;
        }
        let name = ent.file_name();
        let name = name.as_bytes();
        let mut child = Vec::with_capacity(rel.len() + 1 + name.len());
        child.extend_from_slice(&rel);
        child.push(b'/');
        child.extend_from_slice(name);
        if ft.is_dir() {
            walk(&ent.path(), child, found)?;
        } else if ft.is_file() && name.ends_with(b".md") {
            found.push(child);
        }
    }
    Ok(())
}

/// File names `*.html` of the regular files (not symlinks) directly in
/// `dir`, sorted by unsigned bytes.
pub fn list_templates(dir: &Path) -> io::Result<Vec<Vec<u8>>> {
    let mut names = Vec::new();
    for ent in fs::read_dir(dir)? {
        let ent = ent?;
        let ft = ent.file_type()?;
        let name = ent.file_name();
        if ft.is_file() && name.as_bytes().ends_with(b".html") {
            names.push(name.as_bytes().to_vec());
        }
    }
    names.sort_unstable();
    Ok(names)
}

/// `lstat` checks: symlinks and other non-regular files do not count.
pub fn is_dir_nofollow(p: &Path) -> bool {
    fs::symlink_metadata(p).map(|m| m.is_dir()).unwrap_or(false)
}

pub fn is_file_nofollow(p: &Path) -> bool {
    fs::symlink_metadata(p).map(|m| m.is_file()).unwrap_or(false)
}

pub fn read_whole(p: &Path) -> io::Result<Vec<u8>> {
    fs::read(p)
}

/// Create `p` and its parents.
pub fn ensure_dir(p: &Path) -> io::Result<()> {
    fs::create_dir_all(p)
}

/// Write (create or replace) a file, creating its parent directories.
pub fn write_whole(p: &Path, data: &[u8]) -> io::Result<()> {
    if let Some(parent) = p.parent() {
        if !parent.as_os_str().is_empty() {
            fs::create_dir_all(parent)?;
        }
    }
    fs::write(p, data)
}
