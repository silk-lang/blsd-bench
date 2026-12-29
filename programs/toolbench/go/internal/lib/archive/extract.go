// Package archive holds the member formats of tar (ustar), ar and cpio
// (newc), and the extraction rules they share (spec/full.md 8).
package archive

import (
	"errors"
	"strings"
	"syscall"

	"toolb/internal/lib/fsx"
)

// ErrData reports a malformed archive.
var ErrData = errors.New("invalid archive")

// Kinds of extracted members.
const (
	File = 'f'
	Dir  = 'd'
	Link = 'l'
)

// Unsafe reports a name that is absolute or has a ".." component.
func Unsafe(name string) bool {
	if strings.HasPrefix(name, "/") {
		return true
	}
	for _, c := range strings.Split(name, "/") {
		if c == ".." {
			return true
		}
	}
	return false
}

// removeNondir removes an existing non-directory at path.
func removeNondir(path string) error {
	p := strings.TrimRight(path, "/")
	if p == "" {
		p = path
	}
	info, err := fsx.Lstat(p)
	if err == syscall.ENOENT {
		return nil
	}
	if err != nil {
		return err
	}
	if !info.IsDir() {
		return syscall.Unlink(p)
	}
	return nil
}

func exists(path string) bool {
	_, err := fsx.Stat(path)
	return err == nil
}

func isDir(path string) bool {
	info, err := fsx.Stat(path)
	return err == nil && info.IsDir()
}

// split is Python's posixpath.split.
func split(p string) (string, string) {
	i := strings.LastIndexByte(p, '/') + 1
	head, tail := p[:i], p[i:]
	if head != "" && strings.Trim(head, "/") != "" {
		head = strings.TrimRight(head, "/")
	}
	return head, tail
}

// makeDirs is Python's os.makedirs(name, 0o777, exist_ok=True).
func makeDirs(name string) error {
	head, tail := split(name)
	if tail == "" {
		head, tail = split(head)
	}
	if head != "" && tail != "" && !exists(head) {
		if err := makeDirs(head); err != nil && err != syscall.EEXIST {
			return err
		}
		if tail == "." {
			return nil
		}
	}
	if err := syscall.Mkdir(name, 0o777); err != nil {
		if !isDir(name) {
			return err
		}
	}
	return nil
}

// DirTime is a directory whose time is set after its contents.
type DirTime struct {
	Path  string
	Mtime int64
}

// Member is one entry to extract.
type Member struct {
	Name  string
	Kind  byte // File, Dir or Link
	Mode  uint32
	Mtime int64
	Data  []byte
	Link  string
}

// Extract creates m below the current directory; with parents missing
// parent directories are created. Directories are added to dirs.
func Extract(m *Member, parents bool, dirs *[]DirTime) error {
	path := m.Name
	if parents {
		trimmed := strings.TrimRight(m.Name, "/")
		if i := strings.LastIndexByte(trimmed, '/'); i > 0 {
			if err := makeDirs(trimmed[:i]); err != nil {
				return err
			}
		}
	}
	switch m.Kind {
	case Dir:
		if err := syscall.Mkdir(path, 0o777); err != nil {
			if err != syscall.EEXIST || !isDir(path) {
				return err
			}
		}
		if err := syscall.Chmod(path, m.Mode&0o7777); err != nil {
			return err
		}
		*dirs = append(*dirs, DirTime{path, m.Mtime})
	case File:
		if err := removeNondir(path); err != nil {
			return err
		}
		fd, err := syscall.Open(path, syscall.O_WRONLY|syscall.O_CREAT|syscall.O_TRUNC|syscall.O_CLOEXEC, 0o600)
		if err != nil {
			return err
		}
		err = writeAll(fd, m.Data)
		if err == nil {
			err = syscall.Fchmod(fd, m.Mode&0o7777)
		}
		syscall.Close(fd)
		if err != nil {
			return err
		}
		return fsx.SetTimesFollow(path, syscall.Timespec{Sec: m.Mtime})
	default:
		if err := removeNondir(path); err != nil {
			return err
		}
		return syscall.Symlink(m.Link, path)
	}
	return nil
}

// FinishDirs sets the times of the extracted directories, last first.
func FinishDirs(dirs []DirTime) {
	for k := len(dirs) - 1; k >= 0; k-- {
		fsx.SetTimesFollow(dirs[k].Path, syscall.Timespec{Sec: dirs[k].Mtime})
	}
}

func writeAll(fd int, data []byte) error {
	for len(data) > 0 {
		n, err := syscall.Write(fd, data)
		if err == syscall.EINTR {
			continue
		}
		if err != nil {
			return err
		}
		data = data[n:]
	}
	return nil
}

// WriteFile creates or truncates name (mode 0666 before the umask) and
// writes data to it.
func WriteFile(name string, data []byte) error {
	fd, err := syscall.Open(name, syscall.O_WRONLY|syscall.O_CREAT|syscall.O_TRUNC|syscall.O_CLOEXEC, 0o666)
	if err != nil {
		return err
	}
	err = writeAll(fd, data)
	if cerr := syscall.Close(fd); err == nil {
		err = cerr
	}
	return err
}

func padLen(n, unit int) int { return (unit - n%unit) % unit }
