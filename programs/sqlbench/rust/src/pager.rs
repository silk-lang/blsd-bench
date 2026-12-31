//! Page file with an LRU page cache and diagnostic counters
//! (spec/format.md sections 2, 7 and 8).

use crate::format::*;
use crate::hash::IntMap;
use crate::{fail, Error, Result};
use std::fs::{File, OpenOptions};
use std::io::ErrorKind;
use std::os::fd::IntoRawFd;
use std::os::unix::fs::FileExt;

/// Cache capacity in frames (16 MiB of 4096-byte pages).
pub const CACHE_FRAMES: usize = 4096;
const NIL: u32 = u32::MAX;

/// One table descriptor of the header page.
#[derive(Clone, Copy, Default, Debug)]
pub struct TableDesc {
    pub root: u64,
    pub rows: u64,
    pub depth: u32,
    pub first: u64,
}

/// The in-memory header page.
#[derive(Clone, Copy, Debug)]
pub struct Header {
    pub page_count: u64,
    pub tables: [TableDesc; 2],
}

impl Header {
    fn encode(&self) -> Page {
        let mut b = [0u8; PAGE_SIZE];
        b[..8].copy_from_slice(MAGIC);
        put_u32(&mut b, 8, VERSION);
        put_u32(&mut b, 12, PAGE_SIZE as u32);
        put_u64(&mut b, 16, self.page_count);
        put_u32(&mut b, 24, TABLE_COUNT);
        for (t, d) in self.tables.iter().enumerate() {
            let o = 32 + 32 * t;
            put_u64(&mut b, o, d.root);
            put_u64(&mut b, o + 8, d.rows);
            put_u32(&mut b, o + 16, TABLES[t].cols as u32);
            put_u32(&mut b, o + 20, d.depth);
            put_u64(&mut b, o + 24, d.first);
        }
        b
    }

    fn decode(b: &Page, file_size: u64) -> std::result::Result<Header, &'static str> {
        if &b[..8] != MAGIC {
            return Err("bad magic");
        }
        if get_u32(b, 8) != VERSION {
            return Err("unsupported version");
        }
        if get_u32(b, 12) != PAGE_SIZE as u32 || get_u32(b, 24) != TABLE_COUNT {
            return Err("bad page size or table count");
        }
        let pc = get_u64(b, 16);
        if pc == 0 || pc > file_size / PAGE_SIZE as u64 || file_size != pc * PAGE_SIZE as u64 {
            return Err("file size does not match page count");
        }
        let mut h = Header { page_count: pc, tables: [TableDesc::default(); 2] };
        for (t, d) in h.tables.iter_mut().enumerate() {
            let o = 32 + 32 * t;
            if get_u32(b, o + 16) as usize != TABLES[t].cols {
                return Err("bad column count");
            }
            *d = TableDesc {
                root: get_u64(b, o),
                rows: get_u64(b, o + 8),
                depth: get_u32(b, o + 20),
                first: get_u64(b, o + 24),
            };
            if d.root == 0 {
                if d.rows != 0 || d.depth != 0 || d.first != 0 {
                    return Err("bad empty table descriptor");
                }
            } else if !((1..pc).contains(&d.root)
                && (1..pc).contains(&d.first)
                && (1..=MAX_DEPTH).contains(&d.depth))
            {
                return Err("bad table descriptor");
            }
        }
        Ok(h)
    }
}

/// Diagnostic counters (spec/format.md section 8).
#[derive(Default, Debug)]
pub struct Stats {
    pub page_reads: u64,
    pub cache_hits: u64,
    pub page_writes: u64,
    pub page_allocs: u64,
    pub leaf_splits: u64,
    pub internal_splits: u64,
    pub root_splits: u64,
    pub rows_visited: u64,
}

impl Stats {
    pub fn line(&self) -> String {
        format!(
            "stats page_reads={} cache_hits={} page_writes={} page_allocs={} leaf_splits={} \
             internal_splits={} root_splits={} rows_visited={}",
            self.page_reads,
            self.cache_hits,
            self.page_writes,
            self.page_allocs,
            self.leaf_splits,
            self.internal_splits,
            self.root_splits,
            self.rows_visited
        )
    }
}

pub fn format_err(msg: &str) -> Error {
    fail(2, format!("format: {msg}"))
}

/// What a frame holds, and its neighbors in the recency list.
struct Frame {
    page: u64,
    prev: u32,
    next: u32,
    dirty: bool,
}

/// File plus page cache. Frames are added as pages come in, up to
/// CACHE_FRAMES; recency is a doubly linked list of frame indexes, with
/// `head` the most recently used frame and `tail` the least.
pub struct Pager {
    file: File,
    pub header: Header,
    pub stats: Stats,
    /// The pages of all frames, one after the other. The zeros come from the
    /// system, so a frame takes no memory before its first use.
    memory: Vec<u8>,
    frames: Vec<Frame>,
    head: u32,
    tail: u32,
    map: IntMap<u64, u32>,
}

impl Pager {
    fn new(file: File, header: Header, header_read: bool) -> Pager {
        Pager {
            file,
            header,
            stats: Stats { page_reads: header_read as u64, ..Stats::default() },
            memory: vec![0; CACHE_FRAMES * PAGE_SIZE],
            frames: Vec::new(),
            head: NIL,
            tail: NIL,
            map: IntMap::default(),
        }
    }

    /// Creates or truncates `path` with an empty in-memory header (`load`).
    pub fn create(path: &str) -> Result<Pager> {
        let f = OpenOptions::new()
            .read(true)
            .write(true)
            .create(true)
            .truncate(true)
            .open(path)
            .map_err(|_| fail(2, format!("io: cannot create {path}")))?;
        let h = Header { page_count: 1, tables: [TableDesc::default(); 2] };
        Ok(Pager::new(f, h, false))
    }

    /// Opens an existing database and validates its header.
    pub fn open(path: &str, write: bool) -> Result<Pager> {
        let f = OpenOptions::new()
            .read(true)
            .write(write)
            .open(path)
            .map_err(|_| fail(2, format!("io: cannot open {path}")))?;
        let mut b = [0u8; PAGE_SIZE];
        f.read_exact_at(&mut b, 0).map_err(|e| read_err(e, "truncated header page"))?;
        let size = f.metadata().map_err(|_| fail(2, format!("io: cannot stat {path}")))?.len();
        let h = Header::decode(&b, size).map_err(format_err)?;
        Ok(Pager::new(f, h, true))
    }

    #[inline]
    pub fn page(&self, fi: usize) -> &Page {
        &self.memory.as_chunks().0[fi]
    }

    /// Mutable access to a cached page; marks it dirty without changing
    /// its recency.
    #[inline]
    pub fn page_mut(&mut self, fi: usize) -> &mut Page {
        self.frames[fi].dirty = true;
        &mut self.memory.as_chunks_mut().0[fi]
    }

    fn unlink(&mut self, fi: u32) {
        let Frame { prev: p, next: n, .. } = self.frames[fi as usize];
        if p == NIL {
            self.head = n;
        } else {
            self.frames[p as usize].next = n;
        }
        if n == NIL {
            self.tail = p;
        } else {
            self.frames[n as usize].prev = p;
        }
    }

    fn push_front(&mut self, fi: u32) {
        let f = &mut self.frames[fi as usize];
        f.prev = NIL;
        f.next = self.head;
        if self.head == NIL {
            self.tail = fi;
        } else {
            self.frames[self.head as usize].prev = fi;
        }
        self.head = fi;
    }

    fn write_page(&mut self, page: u64, fi: usize) -> Result<()> {
        self.file
            .write_all_at(self.page(fi), page * PAGE_SIZE as u64)
            .map_err(|_| fail(2, "io: cannot write page".into()))?;
        self.stats.page_writes += 1;
        Ok(())
    }

    /// Returns a frame not in the recency list or the map: a new one while
    /// fewer than CACHE_FRAMES exist, else the evicted least recently used
    /// frame (written first if dirty).
    fn take_frame(&mut self) -> Result<u32> {
        if self.frames.len() < CACHE_FRAMES {
            self.frames.push(Frame { page: 0, prev: NIL, next: NIL, dirty: false });
            return Ok((self.frames.len() - 1) as u32);
        }
        let fi = self.tail;
        self.unlink(fi);
        let Frame { page, dirty, .. } = self.frames[fi as usize];
        self.map.remove(&page);
        if dirty {
            self.frames[fi as usize].dirty = false;
            self.write_page(page, fi as usize)?;
        }
        Ok(fi)
    }

    /// fetch(p) of section 7.2, then checks the page kind and table id.
    pub fn fetch(&mut self, p: u64, table: usize, kind: u32) -> Result<usize> {
        let fi = match self.map.get(&p) {
            Some(&fi) => {
                self.stats.cache_hits += 1;
                if self.head != fi {
                    self.unlink(fi);
                    self.push_front(fi);
                }
                fi as usize
            }
            None => {
                let fi = self.take_frame()?;
                let f = fi as usize;
                let b: &mut Page = &mut self.memory.as_chunks_mut().0[f];
                self.file
                    .read_exact_at(b, p * PAGE_SIZE as u64)
                    .map_err(|e| read_err(e, "truncated page"))?;
                self.stats.page_reads += 1;
                validate_page(b, self.header.page_count).map_err(format_err)?;
                self.frames[f].page = p;
                self.map.insert(p, fi);
                self.push_front(fi);
                f
            }
        };
        let b = self.page(fi);
        if page_kind(b) != kind || page_table(b) as usize != table {
            return Err(format_err("unexpected page kind or table"));
        }
        Ok(fi)
    }

    /// allocate() of section 7.3: returns (page number, zeroed dirty frame).
    pub fn allocate(&mut self) -> Result<(u64, usize)> {
        let fi = self.take_frame()?;
        let f = fi as usize;
        let p = self.header.page_count;
        self.header.page_count += 1;
        self.page_mut(f).fill(0);
        self.frames[f].page = p;
        self.map.insert(p, fi);
        self.push_front(fi);
        self.stats.page_allocs += 1;
        Ok((p, f))
    }

    /// Writes every dirty frame in ascending page order, then the header.
    pub fn flush(&mut self) -> Result<()> {
        let mut dirty: Vec<(u64, usize)> = (0..self.frames.len())
            .filter(|&f| self.frames[f].dirty)
            .map(|f| (self.frames[f].page, f))
            .collect();
        dirty.sort_unstable();
        for (p, f) in dirty {
            self.write_page(p, f)?;
            self.frames[f].dirty = false;
        }
        let h = self.header.encode();
        self.file.write_all_at(&h, 0).map_err(|_| fail(2, "io: cannot write header".into()))?;
        self.stats.page_writes += 1;
        Ok(())
    }

    /// Closes a file that was written. Dropping it would hide an error.
    pub fn close(self) -> Result<Stats> {
        extern "C" {
            fn close(fd: i32) -> i32;
        }
        // SAFETY: the descriptor is open, and nothing else owns it any more.
        if unsafe { close(self.file.into_raw_fd()) } != 0 {
            return Err(fail(2, "io: cannot close database".into()));
        }
        Ok(self.stats)
    }

    /// Reads page `p` into `buf` bypassing the cache (used by `check`).
    pub fn read_raw(&self, p: u64, buf: &mut Page) -> Result<()> {
        self.file
            .read_exact_at(buf, p * PAGE_SIZE as u64)
            .map_err(|e| read_err(e, "truncated page"))
    }
}

fn read_err(e: std::io::Error, msg: &str) -> Error {
    if e.kind() == ErrorKind::UnexpectedEof {
        format_err(msg)
    } else {
        fail(2, format!("io: cannot read: {e}"))
    }
}
