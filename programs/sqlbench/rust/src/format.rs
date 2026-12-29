//! File format version 2 constants and byte helpers (spec/format.md
//! sections 1 to 4).

pub const PAGE_SIZE: usize = 4096;
pub const VERSION: u32 = 2;
pub const MAGIC: &[u8; 8] = b"SQLBENCH";
pub const TABLE_COUNT: u32 = 2;
pub const MAX_DEPTH: u32 = 16;

/// Page kinds.
pub const LEAF: u32 = 1;
pub const INTERNAL: u32 = 2;

/// Internal node capacity in keys.
pub const IC: usize = 253;

/// Rows start here in a leaf page.
pub const LEAF_ROWS: usize = 32;
/// Offset of the next-leaf pointer in a leaf page.
pub const LEAF_NEXT: usize = 16;
/// Offset of child 0 in an internal page; pair `i` (key `i`, child `i + 1`)
/// starts at `INTERNAL_PAIRS + 16 * i`.
pub const INTERNAL_CHILD0: usize = 32;
pub const INTERNAL_PAIRS: usize = 40;

/// Number of columns of the orders table (the one SQL can read).
pub const NCOLS: usize = 5;
pub const COL_ID: usize = 0;

/// An orders row.
pub type Row = [i64; NCOLS];

pub const CUSTOMERS: usize = 0;
pub const ORDERS: usize = 1;

/// Static description of a table.
pub struct TableDef {
    pub name: &'static str,
    pub cols: usize,
    pub row_bytes: usize,
    /// Leaf capacity `LC`.
    pub lc: usize,
    pub csv_header: &'static [u8],
}

pub const TABLES: [TableDef; 2] = [
    TableDef { name: "customers", cols: 2, row_bytes: 16, lc: 254, csv_header: b"id,region\n" },
    TableDef {
        name: "orders",
        cols: 5,
        row_bytes: 40,
        lc: 101,
        csv_header: b"id,customer_id,day,amount_cents,status\n",
    },
];

/// Maps the CLI table name to its id.
pub fn table_id(name: &str) -> Option<usize> {
    TABLES.iter().position(|t| t.name == name)
}

#[inline]
pub fn get_u32(p: &[u8], off: usize) -> u32 {
    u32::from_le_bytes(p[off..off + 4].try_into().unwrap())
}
#[inline]
pub fn get_u64(p: &[u8], off: usize) -> u64 {
    u64::from_le_bytes(p[off..off + 8].try_into().unwrap())
}
#[inline]
pub fn get_i64(p: &[u8], off: usize) -> i64 {
    i64::from_le_bytes(p[off..off + 8].try_into().unwrap())
}
#[inline]
pub fn put_u32(p: &mut [u8], off: usize, v: u32) {
    p[off..off + 4].copy_from_slice(&v.to_le_bytes());
}
#[inline]
pub fn put_u64(p: &mut [u8], off: usize, v: u64) {
    p[off..off + 8].copy_from_slice(&v.to_le_bytes());
}
#[inline]
pub fn put_i64(p: &mut [u8], off: usize, v: i64) {
    p[off..off + 8].copy_from_slice(&v.to_le_bytes());
}

/// Page header fields shared by both kinds.
#[inline]
pub fn page_kind(p: &[u8]) -> u32 {
    get_u32(p, 0)
}
#[inline]
pub fn page_table(p: &[u8]) -> u32 {
    get_u32(p, 4)
}
#[inline]
pub fn page_count_field(p: &[u8]) -> usize {
    get_u32(p, 8) as usize
}

/// Key `i` of a leaf with the given row width.
#[inline]
pub fn leaf_key(p: &[u8], rb: usize, i: usize) -> i64 {
    get_i64(p, LEAF_ROWS + i * rb)
}
#[inline]
pub fn leaf_next(p: &[u8]) -> u64 {
    get_u64(p, LEAF_NEXT)
}
#[inline]
pub fn internal_key(p: &[u8], i: usize) -> i64 {
    get_i64(p, INTERNAL_PAIRS + 16 * i)
}
/// Child `i` (0..=k) of an internal page.
#[inline]
pub fn internal_child(p: &[u8], i: usize) -> u64 {
    if i == 0 {
        get_u64(p, INTERNAL_CHILD0)
    } else {
        get_u64(p, INTERNAL_PAIRS + 16 * (i - 1) + 8)
    }
}

/// Validates a page as read from the file (spec/format.md section 9),
/// independent of where it was reached from. Returns a format message.
pub fn validate_page(p: &[u8], page_count: u64) -> Result<(), &'static str> {
    let table = page_table(p) as usize;
    if table >= TABLES.len() {
        return Err("bad table id");
    }
    let n = page_count_field(p);
    match page_kind(p) {
        LEAF => {
            let t = &TABLES[table];
            if n < 1 || n > t.lc {
                return Err("bad leaf row count");
            }
            if leaf_next(p) >= page_count {
                return Err("bad next pointer");
            }
            let mut prev = leaf_key(p, t.row_bytes, 0);
            for i in 1..n {
                let k = leaf_key(p, t.row_bytes, i);
                if k <= prev {
                    return Err("keys out of order");
                }
                prev = k;
            }
            Ok(())
        }
        INTERNAL => {
            if !(1..=IC).contains(&n) {
                return Err("bad key count");
            }
            for i in 0..=n {
                let c = internal_child(p, i);
                if c < 1 || c >= page_count {
                    return Err("bad child pointer");
                }
            }
            let mut prev = internal_key(p, 0);
            for i in 1..n {
                let k = internal_key(p, i);
                if k <= prev {
                    return Err("keys out of order");
                }
                prev = k;
            }
            Ok(())
        }
        _ => Err("bad page kind"),
    }
}
