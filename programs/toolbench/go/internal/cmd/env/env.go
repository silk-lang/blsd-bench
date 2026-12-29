// Package env implements env [-i] [-u NAME]... [NAME=VALUE]...
// (spec/standard.md); no command is executed.
package env

import (
	"os"
	"slices"
	"strings"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

func Main(args []string) int {
	p := opts.New(args, "iu:")
	all, ok := p.All()
	if !ok {
		return 2
	}
	vars := map[string]string{}
	empty := slices.ContainsFunc(all, func(o opts.Opt) bool { return o.Letter == 'i' })
	if !empty {
		for _, kv := range os.Environ() {
			name, value, ok := strings.Cut(kv, "=")
			if _, seen := vars[name]; ok && !seen {
				vars[name] = value // the first entry of a name wins
			}
		}
	}
	for _, o := range all {
		if o.Letter == 'u' {
			delete(vars, o.Arg)
		}
	}
	for _, op := range p.Operands() {
		name, value, ok := strings.Cut(op, "=")
		if !ok || name == "" {
			return diag.InvalidArgument(op)
		}
		vars[name] = value
	}
	names := make([]string, 0, len(vars))
	for name := range vars {
		names = append(names, name)
	}
	slices.Sort(names)
	for _, name := range names {
		stream.WriteString(name + "=" + vars[name] + "\n")
	}
	return 0
}
