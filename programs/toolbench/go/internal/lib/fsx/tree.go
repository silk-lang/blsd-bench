package fsx

import (
	"strings"
	"syscall"

	"toolb/internal/lib/diag"
)

// LastComponent returns the last component of path, ignoring trailing
// slashes ("/" for a path of only slashes).
func LastComponent(path string) string {
	s := strings.TrimRight(path, "/")
	if s == "" {
		if path != "" {
			return "/"
		}
		return ""
	}
	return s[strings.LastIndexByte(s, '/')+1:]
}

// Pair is one source and its destination path.
type Pair struct{ Src, Dst string }

// Destinations applies the destination rules of spec/full.md 1 to
// SRC... DEST. With several sources and a DEST that is not a directory it
// returns ok false (the caller reports "DEST: Not a directory").
func Destinations(srcs []string, dest string) ([]Pair, bool) {
	var pairs []Pair
	if info, err := Stat(dest); err == nil && info.IsDir() {
		for _, s := range srcs {
			pairs = append(pairs, Pair{s, Child(dest, LastComponent(s))})
		}
		return pairs, true
	}
	if len(srcs) != 1 {
		return nil, false
	}
	return []Pair{{srcs[0], dest}}, true
}

// Report receives the path and error of each failure of a tree operation.
type Report func(path string, err error)

// RemoveDir removes the directory path and everything below it, never
// following symbolic links (rm -r). With force a vanished entry is not an
// error. The directory itself is reported only when its contents were
// removed without a failure. It returns false after any failure.
func RemoveDir(path string, force bool, report Report) bool {
	names, err := ReadDir(path)
	if err != nil {
		report(path, err)
		return false
	}
	ok := true
	for _, n := range names {
		c := Child(path, n)
		info, err := Lstat(c)
		if err != nil {
			if !(force && err == syscall.ENOENT) {
				report(c, err)
				ok = false
			}
			continue
		}
		if info.IsDir() {
			ok = RemoveDir(c, force, report) && ok
		} else if err := syscall.Unlink(c); err != nil {
			report(c, err)
			ok = false
		}
	}
	if err := syscall.Rmdir(path); err != nil {
		if ok {
			report(path, err)
		}
		return false
	}
	return ok
}

// SetTimes sets the access and modification times of path (not following
// a final symbolic link) to t.
func SetTimes(path string, t syscall.Timespec) error {
	ts := []syscall.Timespec{t, t}
	return utimensat(path, ts, true)
}

// SetTimesFollow is SetTimes following symbolic links.
func SetTimesFollow(path string, t syscall.Timespec) error {
	return utimensat(path, []syscall.Timespec{t, t}, false)
}

const atSymlinkNoFollow = 0x100

func utimensat(path string, ts []syscall.Timespec, nofollow bool) error {
	p, err := syscall.BytePtrFromString(path)
	if err != nil {
		return err
	}
	flags := 0
	if nofollow {
		flags = atSymlinkNoFollow
	}
	atFdcwd := -100
	_, _, e := syscall.Syscall6(syscall.SYS_UTIMENSAT, uintptr(atFdcwd), uintptr(ptr(p)),
		uintptr(ptrTs(&ts[0])), uintptr(flags), 0, 0)
	if e != 0 {
		return e
	}
	return nil
}

// Now returns the current time.
func Now() syscall.Timespec {
	var tv syscall.Timeval
	syscall.Gettimeofday(&tv)
	return syscall.Timespec{Sec: tv.Sec, Nsec: tv.Usec * 1000}
}

// Copier copies files and trees as cp does (spec/full.md 1). Failures
// are diagnosed on stderr and recorded in Failed.
type Copier struct {
	Recursive bool // -r: copy directories, links and FIFOs as themselves
	Preserve  bool // -p: copy permission bits and modification time
	Failed    bool
}

func (c *Copier) report(path string, err error) {
	diag.FileError(path, err)
	c.Failed = true
}

// Copy copies src to dst.
func (c *Copier) Copy(src, dst string) {
	stat := Stat
	if c.Recursive {
		stat = Lstat
	}
	info, err := stat(src)
	if err != nil {
		c.report(src, err)
		return
	}
	switch {
	case info.IsDir():
		if !c.Recursive {
			c.report(src, syscall.EISDIR)
			return
		}
		rs, rd := RealpathLax(src), RealpathLax(dst)
		if rd == rs || strings.HasPrefix(rd, strings.TrimRight(rs, "/")+"/") {
			diag.Print(src + ": cannot copy a directory into itself")
			c.Failed = true
			return
		}
		if err := syscall.Mkdir(dst, info.Mode&0o777); err != nil {
			if di, serr := Stat(dst); err != syscall.EEXIST || serr != nil || !di.IsDir() {
				c.report(dst, err)
				return
			}
		}
		names, err := ReadDir(src)
		if err != nil {
			c.report(src, err)
		}
		for _, n := range names {
			c.Copy(Child(src, n), Child(dst, n))
		}
		if c.Preserve {
			c.attrs(dst, info)
		}
	case info.IsReg():
		if di, err := Stat(dst); err == nil && di.Dev == info.Dev && di.Ino == info.Ino {
			diag.Print(src + ": same file")
			c.Failed = true
			return
		}
		if c.copyData(src, dst) && c.Preserve {
			c.attrs(dst, info)
		}
	case c.Recursive && info.IsLink():
		target, err := Readlink(src)
		if err == nil {
			err = syscall.Symlink(target, dst)
		}
		if err != nil {
			c.report(dst, err)
		}
	case c.Recursive && info.IsFifo():
		if err := syscall.Mkfifo(dst, 0o666); err != nil {
			c.report(dst, err)
			return
		}
		if c.Preserve {
			c.attrs(dst, info)
		}
	default:
		c.report(src, syscall.EIO)
	}
}

// copyData copies the contents of src ("-" is standard input) into dst,
// created or truncated.
func (c *Copier) copyData(src, dst string) bool {
	in := 0
	if src != "-" {
		fd, err := syscall.Open(src, syscall.O_RDONLY|syscall.O_CLOEXEC, 0)
		if err != nil {
			c.report(src, err)
			return false
		}
		in = fd
		defer syscall.Close(fd)
	}
	// Read everything first, as the reference does, so that a read error
	// leaves dst untouched; files in the suite are small.
	data, err := readFd(in)
	if err != nil {
		c.report(src, err)
		return false
	}
	return c.put(dst, data)
}

func (c *Copier) put(dst string, data []byte) bool {
	if err := PutFile(dst, data); err != nil {
		c.report(dst, err)
		return false
	}
	return true
}

// PutFile creates or truncates name (mode 0666 before the umask) and
// writes data to it.
func PutFile(name string, data []byte) error {
	fd, err := syscall.Open(name, syscall.O_WRONLY|syscall.O_CREAT|syscall.O_TRUNC|syscall.O_CLOEXEC, 0o666)
	if err != nil {
		return err
	}
	for len(data) > 0 {
		n, err := syscall.Write(fd, data)
		if err == syscall.EINTR {
			continue
		}
		if err != nil {
			syscall.Close(fd)
			return err
		}
		data = data[n:]
	}
	return syscall.Close(fd)
}

func readFd(fd int) ([]byte, error) {
	var data []byte
	buf := make([]byte, 64<<10)
	for {
		n, err := syscall.Read(fd, buf)
		if err == syscall.EINTR {
			continue
		}
		if err != nil {
			return nil, err
		}
		if n <= 0 {
			return data, nil
		}
		data = append(data, buf[:n]...)
	}
}

// attrs copies the permission bits and modification time of info to dst.
func (c *Copier) attrs(dst string, info Info) {
	err := syscall.Chmod(dst, info.Mode&0o7777)
	if err == nil {
		err = SetTimesFollow(dst, info.MtimeSpec)
	}
	if err != nil {
		c.report(dst, err)
	}
}
