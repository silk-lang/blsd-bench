package tmpl

import "siteb/internal/diag"

// ValueKind is the type of a field.
type ValueKind uint8

const (
	Str  ValueKind = iota + 1 // escaped when inserted
	Frag                      // HTML fragment inserted unchanged
	List
)

// Field describes one field of a scope. Item is the scope of a list item.
type Field struct {
	Kind ValueKind
	Item ScopeType
}

// ScopeType maps field names to their types.
type ScopeType map[string]Field

// The scopes of spec m2 section 8.
var (
	TagScope     = ScopeType{"name": {Kind: Str}}
	PageScope    = ScopeType{"site_title": {Kind: Str}, "base_url": {Kind: Str}, "root": {Kind: Str}, "url": {Kind: Str}, "title": {Kind: Str}, "weight": {Kind: Str}, "body": {Kind: Frag}, "toc": {Kind: Frag}, "tags": {Kind: List, Item: TagScope}}
	NavItemScope = ScopeType{"title": {Kind: Str}, "url": {Kind: Str}, "depth": {Kind: Str}, "weight": {Kind: Str}, "tags": {Kind: List, Item: TagScope}}
	NavScope     = ScopeType{"site_title": {Kind: Str}, "base_url": {Kind: Str}, "root": {Kind: Str}, "pages": {Kind: List, Item: NavItemScope}}
)

func lookupType(scopes []ScopeType, name string) (Field, bool) {
	for i := len(scopes) - 1; i >= 0; i-- {
		if f, ok := scopes[i][name]; ok {
			return f, true
		}
	}
	return Field{}, false
}

// Set is every template of a site by name.
type Set map[string]*Template

// Check type-checks the non-partial template t in scope, following
// includes. It also links Include nodes to their templates.
func (s Set) Check(t *Template, scope ScopeType) *diag.Error {
	return s.check(t, t.Nodes, []ScopeType{scope}, []string{t.Name})
}

func (s Set) check(t *Template, nodes []Node, scopes []ScopeType, chain []string) *diag.Error {
	for i := range nodes {
		n := &nodes[i]
		switch n.Kind {
		case Var:
			f, ok := lookupType(scopes, n.Name)
			if !ok || f.Kind == List {
				return diag.New(diag.Template, t.Path, n.Off)
			}
		case If:
			if _, ok := lookupType(scopes, n.Name); !ok {
				return diag.New(diag.Template, t.Path, n.Off)
			}
			if d := s.check(t, n.Then, scopes, chain); d != nil {
				return d
			}
			if d := s.check(t, n.Else, scopes, chain); d != nil {
				return d
			}
		case Each:
			f, ok := lookupType(scopes, n.Name)
			if !ok || f.Kind != List {
				return diag.New(diag.Template, t.Path, n.Off)
			}
			inner := append(scopes[:len(scopes):len(scopes)], f.Item)
			if d := s.check(t, n.Then, inner, chain); d != nil {
				return d
			}
		case Include:
			sub, ok := s[n.Name]
			if !ok {
				return diag.New(diag.Template, t.Path, n.Off)
			}
			for _, c := range chain {
				if c == n.Name {
					return diag.New(diag.TemplateCycle, t.Path, n.Off)
				}
			}
			n.Ref = sub
			if d := s.check(sub, sub.Nodes, scopes, append(chain[:len(chain):len(chain)], n.Name)); d != nil {
				return d
			}
		}
	}
	return nil
}
