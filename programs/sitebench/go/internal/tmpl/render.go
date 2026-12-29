package tmpl

import "siteb/internal/text"

// Value is a runtime field value.
type Value struct {
	Kind ValueKind
	B    []byte  // Str (unescaped) or Frag
	List []Scope // List
}

// Scope is a runtime scope: Get returns a field's value.
type Scope interface {
	Get(name string) (Value, bool)
}

// Render appends t rendered in scope to dst. t must have been checked.
func (t *Template) Render(dst []byte, scope Scope) []byte {
	scopes := make([]Scope, 1, 4)
	scopes[0] = scope
	return render(dst, t.Nodes, scopes)
}

func lookup(scopes []Scope, name string) Value {
	for i := len(scopes) - 1; i >= 0; i-- {
		if v, ok := scopes[i].Get(name); ok {
			return v
		}
	}
	panic("tmpl: unchecked name " + name)
}

func render(dst []byte, nodes []Node, scopes []Scope) []byte {
	for i := range nodes {
		n := &nodes[i]
		switch n.Kind {
		case Literal:
			dst = append(dst, n.Lit...)
		case Var:
			v := lookup(scopes, n.Name)
			if v.Kind == Frag {
				dst = append(dst, v.B...)
			} else {
				dst = text.AppendEscaped(dst, v.B)
			}
		case If:
			v := lookup(scopes, n.Name)
			if len(v.B) > 0 || len(v.List) > 0 {
				dst = render(dst, n.Then, scopes)
			} else {
				dst = render(dst, n.Else, scopes)
			}
		case Each:
			v := lookup(scopes, n.Name)
			for _, item := range v.List {
				dst = render(dst, n.Then, append(scopes, item))
			}
		case Include:
			dst = render(dst, n.Ref.Nodes, scopes)
		}
	}
	return dst
}
