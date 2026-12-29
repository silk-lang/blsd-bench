//! false (spec/full.md section 3): ignores its arguments, exits 1.
pub fn main(args: []const []const u8) u8 {
    _ = args;
    return 1;
}
