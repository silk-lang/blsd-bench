// Command siteb is the sitebench static site generator CLI.
package main

import (
	"os"

	"siteb/internal/site"
)

func parseArgs(args []string) (*site.Options, bool) {
	if len(args) < 2 || args[0] != "build" || args[1] == "" {
		return nil, false
	}
	o := &site.Options{Src: args[1]}
	seen := map[string]bool{}
	for i := 2; i < len(args); i += 2 {
		k := args[i]
		switch k {
		case "--out", "--cache", "--mode", "--stats":
		default:
			return nil, false
		}
		if seen[k] || i+1 >= len(args) || args[i+1] == "" {
			return nil, false
		}
		seen[k] = true
		v := args[i+1]
		switch k {
		case "--out":
			o.Out = v
		case "--cache":
			o.Cache = v
		case "--stats":
			o.StatsPath = v
		case "--mode":
			switch v {
			case "full":
			case "incremental":
				o.Incremental = true
			default:
				return nil, false
			}
		}
	}
	if !seen["--out"] || !seen["--cache"] {
		return nil, false
	}
	return o, true
}

func main() {
	o, ok := parseArgs(os.Args[1:])
	if !ok {
		os.Stderr.WriteString("error usage - 0\n")
		os.Exit(2)
	}
	if _, d := site.Build(o); d != nil {
		os.Stderr.WriteString(d.Line())
		os.Exit(1)
	}
}
