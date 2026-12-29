// Command rayb is the Go port of the Raybench CPU ray tracer.
package main

import (
	"os"

	"raybench/internal/cli"
)

func main() {
	os.Exit(cli.Run(os.Args[1:], os.Stderr))
}
