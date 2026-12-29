//! Line iteration: a line keeps its LF, the last may lack one. Reader
//! streams an fd (lines of any length; the buffer grows to hold the
//! longest); Splitter walks a buffer already in memory.
const std = @import("std");
const diag = @import("diag.zig");
const stream = @import("stream.zig");

/// A line without its LF.
pub fn content(line: []const u8) []const u8 {
    return if (line.len > 0 and line[line.len - 1] == '\n') line[0 .. line.len - 1] else line;
}

/// Lines of an in-memory buffer, each keeping its LF (the last may lack one).
pub const Splitter = struct {
    data: []const u8,
    pos: usize = 0,

    pub fn init(data: []const u8) Splitter {
        return .{ .data = data };
    }

    pub fn next(self: *Splitter) ?[]const u8 {
        if (self.pos >= self.data.len) return null;
        const end = if (std.mem.indexOfScalarPos(u8, self.data, self.pos, '\n')) |nl| nl + 1 else self.data.len;
        const line = self.data[self.pos..end];
        self.pos = end;
        return line;
    }
};

pub const Reader = struct {
    fd: stream.Fd,
    buf: []u8,
    start: usize = 0,
    end: usize = 0,
    eof: bool = false,

    pub fn init(fd: stream.Fd) Reader {
        return .{ .fd = fd, .buf = diag.gpa.alloc(u8, 65536) catch diag.oom() };
    }

    pub fn deinit(self: *Reader) void {
        diag.gpa.free(self.buf);
    }

    /// The next line (valid until the next call), or null at end of input.
    pub fn next(self: *Reader) stream.SysError!?[]const u8 {
        var scan = self.start;
        while (true) {
            if (std.mem.indexOfScalarPos(u8, self.buf[0..self.end], scan, '\n')) |nl| {
                const line = self.buf[self.start .. nl + 1];
                self.start = nl + 1;
                return line;
            }
            if (self.eof) {
                if (self.start == self.end) return null;
                const line = self.buf[self.start..self.end];
                self.start = self.end;
                return line;
            }
            // Make room: move the partial line to the front, grow if full.
            if (self.start > 0) {
                const partial = self.end - self.start;
                std.mem.copyForwards(u8, self.buf[0..partial], self.buf[self.start..self.end]);
                self.start = 0;
                self.end = partial;
            }
            if (self.end == self.buf.len) self.buf = diag.gpa.realloc(self.buf, self.buf.len * 2) catch diag.oom();
            scan = self.end;
            const got = try stream.read(self.fd, self.buf[self.end..]);
            if (got == 0) self.eof = true;
            self.end += got;
        }
    }
};
