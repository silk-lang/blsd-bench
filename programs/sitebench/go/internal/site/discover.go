// Package site discovers inputs and orchestrates a build.
package site

import (
	"os"
	"path/filepath"
	"slices"
	"strings"

	"siteb/internal/diag"
)

// Discover returns the paths (relative to src, POSIX form, starting with
// "content/") of every regular file under src/content whose name ends in
// ".md", sorted as unsigned bytes. Symbolic links are never followed.
func Discover(src string) ([]string, *diag.Error) {
	var found []string
	var walk func(rel string) *diag.Error
	walk = func(rel string) *diag.Error {
		ents, err := os.ReadDir(filepath.Join(src, rel))
		if err != nil {
			return diag.New(diag.IO, rel, 0)
		}
		for _, e := range ents {
			child := rel + "/" + e.Name()
			switch t := e.Type(); {
			case t&os.ModeSymlink != 0:
			case t.IsDir():
				if d := walk(child); d != nil {
					return d
				}
			case t.IsRegular() && strings.HasSuffix(e.Name(), ".md"):
				found = append(found, child)
			}
		}
		return nil
	}
	if d := walk("content"); d != nil {
		return nil, d
	}
	slices.Sort(found)
	return found, nil
}

// ValidPagePath reports whether every directory name and the file name
// without .md of "content/P.md" consist only of a-z, 0-9, _ and -.
func ValidPagePath(rel string) bool {
	p := rel[len("content/") : len(rel)-len(".md")]
	for _, s := range strings.Split(p, "/") {
		if !isName(s) {
			return false
		}
	}
	return true
}

func isName(s string) bool {
	if s == "" {
		return false
	}
	for i := 0; i < len(s); i++ {
		c := s[i]
		if !(c >= 'a' && c <= 'z' || c >= '0' && c <= '9' || c == '_' || c == '-') {
			return false
		}
	}
	return true
}

// templateFiles lists the regular, non-symlink files in src/templates whose
// name ends in .html, sorted by file name.
func templateFiles(src string) ([]string, *diag.Error) {
	ents, err := os.ReadDir(filepath.Join(src, "templates"))
	if err != nil {
		return nil, diag.New(diag.IO, "templates", 0)
	}
	var names []string
	for _, e := range ents {
		if e.Type().IsRegular() && strings.HasSuffix(e.Name(), ".html") {
			names = append(names, e.Name())
		}
	}
	slices.Sort(names)
	return names, nil
}
