// Command imgb is the Go port of Imagebench (spec/m1.md, spec/m2.md, spec/m3.md).
package main

import (
	"os"

	"imgb/internal/cli"
)

func main() {
	os.Exit(cli.Run(os.Args[1:]))
}
