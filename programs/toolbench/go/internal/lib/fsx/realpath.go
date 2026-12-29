package fsx

import (
	"strings"
	"syscall"
)

// Realpath returns the canonical absolute path of path: every component
// must exist and symbolic links are resolved. It follows the algorithm of
// Python's posixpath.realpath(strict=True), the reference: ".." is applied
// to the path resolved so far, and a symlink loop fails with ELOOP.
func Realpath(path string) (string, error) {
	if path == "" {
		return "", syscall.ENOENT
	}
	return realpath(path, true)
}

// RealpathLax is Python's posixpath.realpath(strict=False): components
// that cannot be examined are kept as they are.
func RealpathLax(path string) string {
	r, _ := realpath(path, false)
	return r
}

func realpath(path string, strict bool) (string, error) {
	// rest is a stack of parts to resolve; a marker entry records that the
	// symlink below it is fully resolved once it is popped.
	type part struct {
		name   string
		marker bool
	}
	var rest []part
	push := func(p string) int {
		parts := strings.Split(p, "/")
		for k := len(parts) - 1; k >= 0; k-- {
			rest = append(rest, part{name: parts[k]})
		}
		return len(parts)
	}
	count := push(path)
	resolved := "/"
	if !strings.HasPrefix(path, "/") {
		wd, err := Getwd()
		if err != nil {
			return "", err
		}
		resolved = wd
	}
	seen := map[string]*string{} // symlink -> resolved target, nil while resolving
	for count > 0 {
		top := rest[len(rest)-1]
		rest = rest[:len(rest)-1]
		if top.marker {
			link := rest[len(rest)-1].name
			rest = rest[:len(rest)-1]
			r := resolved
			seen[link] = &r
			continue
		}
		count--
		name := top.name
		switch name {
		case "", ".":
			continue
		case "..":
			resolved = resolved[:strings.LastIndexByte(resolved, '/')]
			if resolved == "" {
				resolved = "/"
			}
			continue
		}
		next := resolved + "/" + name
		if resolved == "/" {
			next = "/" + name
		}
		info, err := Lstat(next)
		if err != nil {
			if !strict {
				resolved = next
				continue
			}
			return "", err
		}
		if !info.IsLink() {
			if strict && count > 0 && !info.IsDir() {
				return "", syscall.ENOTDIR
			}
			resolved = next
			continue
		}
		if r, ok := seen[next]; ok {
			if r != nil {
				resolved = *r
				continue
			}
			if strict {
				if _, err := Stat(next); err != nil {
					return "", err
				}
			}
			resolved = next
			continue
		}
		target, err := Readlink(next)
		if err != nil {
			if !strict {
				resolved = next
				continue
			}
			return "", err
		}
		if strings.HasPrefix(target, "/") {
			resolved = "/"
		}
		seen[next] = nil
		rest = append(rest, part{name: next}, part{marker: true})
		count += push(target)
	}
	return resolved, nil
}
