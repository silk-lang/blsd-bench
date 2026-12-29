//! mv SRC... DEST (spec/full.md section 2): rename(2), or copy and remove
//! across file systems.
const diag = @import("../lib/diag.zig");
const fsx = @import("../lib/fsx.zig");
const opts = @import("../lib/opts.zig");

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    if (o.next("") catch return 2) |_| unreachable;
    const pairs = fsx.destPairs(o.operands()) orelse return 2;
    var status: u8 = 0;
    for (pairs) |p| {
        fsx.rename(p.src, p.dst) catch |e| {
            if (e != error.CrossDevice) {
                diag.fileError(p.src, @errorCast(e));
                status = 2;
                continue;
            }
            if (!fsx.copyEntry(p.src, p.dst, true, true)) {
                status = 2;
                continue;
            }
            const s = fsx.lstat(p.src) catch |e2| {
                diag.fileError(p.src, e2);
                status = 2;
                continue;
            };
            if (s.isDir()) {
                if (!fsx.removeTree(p.src, false)) status = 2;
            } else fsx.unlink(p.src) catch |e2| {
                diag.fileError(p.src, e2);
                status = 2;
            };
        };
    }
    return status;
}
