// Package fsx provides file status, sorted directory listings, path
// joining, file type names and mode strings (spec/standard.md 1).
package fsx

import (
	"os"
	"slices"
	"syscall"
)

// Info is the part of struct stat the commands use.
type Info struct {
	Mode      uint32
	Size      int64
	Nlink     uint64
	Mtime     int64 // seconds since the epoch, truncated toward zero
	Dev       uint64
	Ino       uint64
	MtimeSpec syscall.Timespec // exact modification time
}

func fromStat(st *syscall.Stat_t) Info {
	mtime := st.Mtim.Sec
	if mtime < 0 && st.Mtim.Nsec > 0 {
		mtime++ // like the reference's int(st_mtime)
	}
	return Info{Mode: st.Mode, Size: st.Size, Nlink: uint64(st.Nlink), Mtime: mtime,
		Dev: uint64(st.Dev), Ino: st.Ino, MtimeSpec: st.Mtim}
}

// Lstat describes path without following a final symbolic link.
func Lstat(path string) (Info, error) {
	var st syscall.Stat_t
	if err := syscall.Lstat(path, &st); err != nil {
		return Info{}, err
	}
	return fromStat(&st), nil
}

// Stat describes path, following symbolic links.
func Stat(path string) (Info, error) {
	var st syscall.Stat_t
	if err := syscall.Stat(path, &st); err != nil {
		return Info{}, err
	}
	return fromStat(&st), nil
}

func (i Info) kind() uint32 { return i.Mode & syscall.S_IFMT }

func (i Info) IsReg() bool  { return i.kind() == syscall.S_IFREG }
func (i Info) IsDir() bool  { return i.kind() == syscall.S_IFDIR }
func (i Info) IsLink() bool { return i.kind() == syscall.S_IFLNK }
func (i Info) IsFifo() bool { return i.kind() == syscall.S_IFIFO }

// Perm returns the permission, setuid, setgid and sticky bits.
func (i Info) Perm() uint32 { return i.Mode & 0o7777 }

// TypeName names the file type.
func (i Info) TypeName() string {
	switch {
	case i.IsReg():
		return "regular file"
	case i.IsDir():
		return "directory"
	case i.IsLink():
		return "symbolic link"
	case i.IsFifo():
		return "fifo"
	}
	return "other"
}

// ModeString returns the type letter and the nine rwx permission letters.
func (i Info) ModeString() string {
	b := []byte("?rwxrwxrwx")
	switch {
	case i.IsReg():
		b[0] = '-'
	case i.IsDir():
		b[0] = 'd'
	case i.IsLink():
		b[0] = 'l'
	case i.IsFifo():
		b[0] = 'p'
	}
	for k := 0; k < 9; k++ {
		if i.Mode&(0o400>>k) == 0 {
			b[k+1] = '-'
		}
	}
	return string(b)
}

// ReadDir returns the entry names of a directory sorted by unsigned
// bytes, without "." and "..".
func ReadDir(path string) ([]string, error) {
	f, err := os.OpenFile(path, os.O_RDONLY|syscall.O_DIRECTORY, 0)
	if err != nil {
		return nil, err
	}
	defer f.Close()
	names, err := f.Readdirnames(-1)
	if err != nil {
		return nil, err
	}
	slices.Sort(names)
	return names, nil
}

// Child joins a directory path and an entry name with one '/'.
func Child(parent, name string) string {
	if len(parent) > 0 && parent[len(parent)-1] == '/' {
		return parent + name
	}
	return parent + "/" + name
}

// Readlink returns the target of a symbolic link.
func Readlink(path string) (string, error) { return os.Readlink(path) }

// Getwd returns the current directory as the kernel reports it.
func Getwd() (string, error) { return syscall.Getwd() }
