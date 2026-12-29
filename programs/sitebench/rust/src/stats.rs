//! Work counters (spec/m3.md section 6).

use std::fmt::Write;

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Stats {
    pub files_discovered: u64,
    pub bytes_read: u64,
    pub pages_parsed: u64,
    pub pages_rendered: u64,
    pub outputs_written: u64,
    pub outputs_deleted: u64,
    pub links_resolved: u64,
    pub index_terms: u64,
    pub terms_changed: u64,
    pub cache_used: u64,
    pub cache_bytes: u64,
}

impl Stats {
    pub fn text(&self) -> String {
        let mut s = String::new();
        let _ = write!(
            s,
            "files_discovered {}\nbytes_read {}\npages_parsed {}\npages_rendered {}\noutputs_written {}\noutputs_deleted {}\nlinks_resolved {}\nindex_terms {}\nterms_changed {}\ncache_used {}\ncache_bytes {}\n",
            self.files_discovered,
            self.bytes_read,
            self.pages_parsed,
            self.pages_rendered,
            self.outputs_written,
            self.outputs_deleted,
            self.links_resolved,
            self.index_terms,
            self.terms_changed,
            self.cache_used,
            self.cache_bytes
        );
        s
    }
}
