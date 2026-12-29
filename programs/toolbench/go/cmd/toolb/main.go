// Command toolb is the multi-call dispatcher (spec/m1.md 1.2). The command
// table is generated into registry.go from spec/commands.json.
package main

import (
	"os"
	"sort"
	"strings"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/stream"
)

type command struct {
	name, help string
	main       func([]string) int
}

// find looks name up in the table, which is sorted by unsigned bytes.
func find(name string) *command {
	i := sort.Search(len(commands), func(i int) bool { return commands[i].name >= name })
	if i < len(commands) && commands[i].name == name {
		return &commands[i]
	}
	return nil
}

func usage() int {
	diag.Plain("usage: toolb NAME [ARG]...")
	return 2
}

func notFound(name string) int {
	diag.SetCommand(name)
	diag.Print("command not found")
	return 127
}

func run(c *command, args []string) int {
	diag.SetCommand(c.name)
	status := c.main(args)
	stream.Flush()
	return status
}

func dispatch(argv []string) int {
	arg0 := "toolb"
	if len(argv) > 0 {
		arg0 = argv[0]
	}
	prog := arg0[strings.LastIndexByte(arg0, '/')+1:]
	if prog != "toolb" {
		if c := find(prog); c != nil {
			return run(c, argv)
		}
		return notFound(prog)
	}
	if len(argv) < 2 {
		return usage()
	}
	switch a := argv[1]; {
	case a == "--list":
		if len(argv) != 2 {
			return usage()
		}
		for _, c := range commands {
			stream.WriteString(c.name)
			stream.WriteByte('\n')
		}
		stream.Flush()
		return 0
	case a == "--help":
		if len(argv) != 3 {
			return usage()
		}
		c := find(argv[2])
		if c == nil {
			return notFound(argv[2])
		}
		stream.WriteString(c.help)
		stream.Flush()
		return 0
	case strings.HasPrefix(a, "-"):
		return usage()
	default:
		if c := find(a); c != nil {
			return run(c, argv[1:])
		}
		return notFound(a)
	}
}

func main() { os.Exit(dispatch(os.Args)) }
