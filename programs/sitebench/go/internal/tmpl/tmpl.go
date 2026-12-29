// Package tmpl compiles templates once into a small tree, type-checks them
// against scope descriptions and renders them against runtime scopes.
package tmpl

import (
	"bytes"

	"siteb/internal/diag"
	"siteb/internal/text"
)

// NodeKind is the type of a template node.
type NodeKind uint8

const (
	Literal NodeKind = iota + 1
	Var
	If
	Each
	Include
)

// Node is one item of a compiled template.
type Node struct {
	Kind NodeKind
	Lit  []byte // Literal
	Name string // Var, If, Each: field name; Include: template name
	Off  int    // offset of the tag's {{ in the template file
	Then []Node // If: then branch; Each: body
	Else []Node // If: else branch
	Ref  *Template
}

// Template is a compiled template.
type Template struct {
	Name  string // file name without .html
	Path  string // "templates/NAME.html"
	Nodes []Node
}

// IsPartial reports whether the template is only used through includes.
func (t *Template) IsPartial() bool { return len(t.Name) > 0 && t.Name[0] == '_' }

func isIdent(s []byte) bool {
	if len(s) == 0 || !(s[0] >= 'a' && s[0] <= 'z' || s[0] == '_') {
		return false
	}
	for _, c := range s {
		if !(c >= 'a' && c <= 'z' || c >= '0' && c <= '9' || c == '_') {
			return false
		}
	}
	return true
}

func trimSpaces(b []byte) []byte {
	i, j := 0, len(b)
	for i < j && b[i] == ' ' {
		i++
	}
	for j > i && b[j-1] == ' ' {
		j--
	}
	return b[i:j]
}

var (
	openTag  = []byte("{{")
	closeTag = []byte("}}")
)

// Parse compiles src (already UTF-8 checked). path is used in diagnostics.
func Parse(name, path string, src []byte) (*Template, *diag.Error) {
	t := &Template{Name: name, Path: path}
	// Nodes are built into per-block slices; a stack of open blocks keeps
	// the slice currently filled. Children are attached when a block
	// closes, so pointers into growing slices are never kept.
	type frame struct {
		kind    NodeKind
		node    Node
		then    []Node
		els     []Node
		hasElse bool
	}
	var stack []frame
	var root []Node
	cur := func() *[]Node {
		if len(stack) == 0 {
			return &root
		}
		f := &stack[len(stack)-1]
		if f.hasElse {
			return &f.els
		}
		return &f.then
	}
	pos, lit := 0, 0
	for {
		r := bytes.Index(src[pos:], openTag)
		if r < 0 {
			break
		}
		i := pos + r
		r = bytes.Index(src[i+2:], closeTag)
		if r < 0 {
			return nil, diag.New(diag.Template, path, i)
		}
		k := i + 2 + r
		s := trimSpaces(src[i+2 : k])
		if lit < i {
			c := cur()
			*c = append(*c, Node{Kind: Literal, Lit: src[lit:i], Off: lit})
		}
		switch {
		case string(s) == "else":
			if len(stack) == 0 || stack[len(stack)-1].kind != If || stack[len(stack)-1].hasElse {
				return nil, diag.New(diag.Template, path, i)
			}
			stack[len(stack)-1].hasElse = true
		case string(s) == "/if" || string(s) == "/each":
			want := If
			if string(s) == "/each" {
				want = Each
			}
			if len(stack) == 0 || stack[len(stack)-1].kind != want {
				return nil, diag.New(diag.Template, path, i)
			}
			f := stack[len(stack)-1]
			stack = stack[:len(stack)-1]
			n := f.node
			n.Then, n.Else = f.then, f.els
			c := cur()
			*c = append(*c, n)
		case bytes.HasPrefix(s, []byte("#if ")) || bytes.HasPrefix(s, []byte("#each ")):
			kind, nm := If, s[4:]
			if s[1] == 'e' {
				kind, nm = Each, s[6:]
			}
			nm = trimSpaces(nm)
			if !isIdent(nm) {
				return nil, diag.New(diag.Template, path, i)
			}
			stack = append(stack, frame{kind: kind, node: Node{Kind: kind, Name: string(nm), Off: i}})
		case len(s) > 0 && s[0] == '>':
			nm := trimSpaces(s[1:])
			if !text.IsName(nm) {
				return nil, diag.New(diag.Template, path, i)
			}
			c := cur()
			*c = append(*c, Node{Kind: Include, Name: string(nm), Off: i})
		case isIdent(s):
			c := cur()
			*c = append(*c, Node{Kind: Var, Name: string(s), Off: i})
		default:
			return nil, diag.New(diag.Template, path, i)
		}
		pos, lit = k+2, k+2
	}
	if len(stack) > 0 {
		return nil, diag.New(diag.Template, path, stack[len(stack)-1].node.Off)
	}
	if lit < len(src) {
		root = append(root, Node{Kind: Literal, Lit: src[lit:], Off: lit})
	}
	t.Nodes = root
	return t, nil
}
