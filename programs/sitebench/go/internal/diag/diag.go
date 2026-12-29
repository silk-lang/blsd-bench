// Package diag defines the single-line diagnostics of the siteb contract.
package diag

import "fmt"

// Category names a class of input error (spec m1 section 5, m2 section 10).
type Category string

const (
	Usage        Category = "usage"
	MissingInput Category = "missing-input"
	BadUTF8      Category = "bad-utf8"
	FrontMatter  Category = "front-matter"
	MissingTitle Category = "missing-title"
	BadValue     Category = "bad-value"
	Template     Category = "template"
	// IO reports an operating-system failure (unreadable input, unwritable
	// output). Not part of the m1 contract; shared convention across ports.
	IO Category = "io"

	// Milestone 2.
	BadPath         Category = "bad-path"
	Config          Category = "config"
	TemplateCycle   Category = "template-cycle"
	UnclosedFence   Category = "unclosed-fence"
	TooDeep         Category = "too-deep"
	OutputCollision Category = "output-collision"
	BrokenLink      Category = "broken-link"
	BrokenAnchor    Category = "broken-anchor"
)

// Error is an input error reported as `error CATEGORY PATH OFFSET`.
type Error struct {
	Category Category
	Path     string
	Offset   int
}

func New(c Category, path string, off int) *Error {
	return &Error{Category: c, Path: path, Offset: off}
}

func (e *Error) Error() string {
	return fmt.Sprintf("%s %s %d", e.Category, e.Path, e.Offset)
}

// Line is the exact stderr line, including the trailing LF.
func (e *Error) Line() string {
	return "error " + e.Error() + "\n"
}
