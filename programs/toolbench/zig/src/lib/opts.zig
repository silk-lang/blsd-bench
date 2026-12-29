//! POSIX-style option scanning (spec/m1.md 1.5). args[0] is the command
//! name. A spec lists letters; a letter followed by ':' takes an argument.
const std = @import("std");
const diag = @import("diag.zig");

pub const Parser = struct {
    args: []const []const u8,
    /// Next argument to look at; the first operand once options end.
    index: usize = 1,
    /// Position inside the current cluster, 0 if none.
    pos: usize = 0,
    /// Argument of the last option that takes one.
    arg: []const u8 = "",

    pub fn init(args: []const []const u8) Parser {
        return .{ .args = args };
    }

    /// Next option letter, null once options end; error.Usage after the
    /// diagnostic was printed (the caller exits 2).
    pub fn next(self: *Parser, comptime spec: []const u8) error{Usage}!?u8 {
        self.arg = "";
        if (self.pos == 0) {
            if (self.index >= self.args.len) return null;
            const a = self.args[self.index];
            if (a.len < 2 or a[0] != '-') return null;
            if (a.len == 2 and a[1] == '-') {
                self.index += 1;
                return null;
            }
            self.pos = 1;
        }
        const a = self.args[self.index];
        const c = a[self.pos];
        const letter = [2]u8{ '-', c };
        const hit = if (c == ':') null else std.mem.indexOfScalar(u8, spec, c);
        const i = hit orelse {
            _ = diag.usage("invalid option: ", &letter);
            return error.Usage;
        };
        if (i + 1 < spec.len and spec[i + 1] == ':') {
            if (self.pos + 1 < a.len) {
                self.arg = a[self.pos + 1 ..];
            } else if (self.index + 1 < self.args.len) {
                self.index += 1;
                self.arg = self.args[self.index];
            } else {
                _ = diag.usage("missing argument: ", &letter);
                return error.Usage;
            }
            self.index += 1;
            self.pos = 0;
            return c;
        }
        self.pos += 1;
        if (self.pos == a.len) {
            self.index += 1;
            self.pos = 0;
        }
        return c;
    }

    pub fn operands(self: *const Parser) []const []const u8 {
        return self.args[self.index..];
    }
};
