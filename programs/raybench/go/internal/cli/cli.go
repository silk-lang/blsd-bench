// Package cli implements the rayb command line of spec/m1.md and spec/m2.md.
package cli

import (
	"fmt"
	"io"
	"os"
	"strings"
	"time"

	"raybench/internal/geom"
	"raybench/internal/ppm"
	"raybench/internal/rayio"
	"raybench/internal/render"
	"raybench/internal/scene"
)

// Exit codes.
const (
	ExitOK    = 0
	ExitUsage = 2
	ExitParse = 3
	ExitIO    = 4
)

// Error is a fatal error with an exit code and the message after "rayb: error: ".
type Error struct {
	Code int
	Msg  string
}

func (e *Error) Error() string { return e.Msg }

func usage(format string, a ...any) *Error {
	return &Error{ExitUsage, "usage: " + fmt.Sprintf(format, a...)}
}

// ParseUint accepts 1..20 ASCII digits with value in lo..hi.
func ParseUint(s string, lo, hi uint64) (uint64, bool, bool) {
	if len(s) < 1 || len(s) > 20 {
		return 0, false, false
	}
	var v uint64
	overflow := false
	for i := 0; i < len(s); i++ {
		c := s[i]
		if c < '0' || c > '9' {
			return 0, false, false
		}
		d := uint64(c - '0')
		if v > (^uint64(0)-d)/10 {
			overflow = true
		} else {
			v = v*10 + d
		}
	}
	if overflow || v < lo || v > hi {
		return 0, true, false
	}
	return v, true, true
}

type optKind int

const (
	optString optKind = iota
	optUint
	optFlag
	optEnum
)

type optSpec struct {
	kind   optKind
	lo, hi uint64
	enum   []string
}

type cmdSpec struct {
	npos int
	opts map[string]optSpec
}

var commands = map[string]cmdSpec{
	"render": {1, map[string]optSpec{
		"--out":     {kind: optString},
		"--workers": {kind: optUint, lo: 1, hi: 64},
		"--spp":     {kind: optUint, lo: 1, hi: 1024},
		"--depth":   {kind: optUint, lo: 0, hi: 16},
		"--seed":    {kind: optUint, lo: 0, hi: ^uint64(0)},
		"--stats":   {kind: optFlag},
		"--timings": {kind: optFlag},
	}},
	"build": {1, map[string]optSpec{
		"--out":     {kind: optString},
		"--stats":   {kind: optFlag},
		"--timings": {kind: optFlag},
	}},
	"trace": {2, map[string]optSpec{
		"--out":     {kind: optString},
		"--mode":    {kind: optEnum, enum: []string{"bvh", "brute"}},
		"--stats":   {kind: optFlag},
		"--timings": {kind: optFlag},
	}},
}

// Args are the validated arguments of one command.
type Args struct {
	Cmd  string
	Pos  []string
	Str  map[string]string // --out, --mode
	Uint map[string]uint64 // numeric options
	Flag map[string]bool   // --stats, --timings
}

func (a *Args) uintOr(k string, def uint64) uint64 {
	if v, ok := a.Uint[k]; ok {
		return v
	}
	return def
}

// ParseArgs parses argv (without the program name).
func ParseArgs(argv []string) (*Args, *Error) {
	if len(argv) == 0 {
		return nil, usage("rayb render|build|trace ...")
	}
	cmd := argv[0]
	spec, ok := commands[cmd]
	if !ok {
		return nil, usage("unknown command %s", cmd)
	}
	argv = argv[1:]
	if len(argv) < spec.npos {
		return nil, usage("%s needs %d path argument(s)", cmd, spec.npos)
	}
	for _, p := range argv[:spec.npos] {
		if strings.HasPrefix(p, "--") {
			return nil, usage("%s needs %d path argument(s)", cmd, spec.npos)
		}
	}
	a := &Args{Cmd: cmd, Pos: argv[:spec.npos], Str: map[string]string{},
		Uint: map[string]uint64{}, Flag: map[string]bool{}}
	seen := map[string]bool{}
	for i := spec.npos; i < len(argv); {
		k := argv[i]
		o, known := spec.opts[k]
		if !known {
			return nil, usage("unknown option %s", k)
		}
		if seen[k] {
			return nil, usage("duplicate option %s", k)
		}
		seen[k] = true
		if o.kind == optFlag {
			a.Flag[k] = true
			i++
			continue
		}
		if i+1 >= len(argv) {
			return nil, usage("missing value for %s", k)
		}
		v := argv[i+1]
		switch o.kind {
		case optString:
			a.Str[k] = v
		case optEnum:
			good := false
			for _, e := range o.enum {
				good = good || e == v
			}
			if !good {
				return nil, usage("bad value for %s", k)
			}
			a.Str[k] = v
		case optUint:
			n, syntaxOK, inRange := ParseUint(v, o.lo, o.hi)
			if !syntaxOK {
				return nil, usage("bad value for %s", k)
			}
			if !inRange {
				return nil, usage("value out of range for %s", k)
			}
			a.Uint[k] = n
		}
		i += 2
	}
	if !seen["--out"] {
		return nil, usage("--out is required")
	}
	return a, nil
}

func readLimited(path string) ([]byte, error) {
	f, err := os.Open(path)
	if err != nil {
		return nil, err
	}
	defer f.Close()
	// Read one byte past the limit so the parser can report "file too large".
	return io.ReadAll(io.LimitReader(f, scene.MaxFile+1))
}

// Run executes argv (without the program name) and returns the exit code.
func Run(argv []string, stderr io.Writer) int {
	if err := run(argv, stderr); err != nil {
		fmt.Fprintf(stderr, "rayb: error: %s\n", err.Msg)
		return err.Code
	}
	return ExitOK
}

func loadScene(path string) (*scene.Scene, *Error) {
	data, err := readLimited(path)
	if err != nil {
		return nil, &Error{ExitIO, fmt.Sprintf("io: %s: cannot read", path)}
	}
	sc, err := scene.Parse(data, path, readLimited)
	if err != nil {
		switch e := err.(type) {
		case *scene.IoError:
			return nil, &Error{ExitIO, fmt.Sprintf("io: %s: cannot read", e.Path)}
		case *scene.ParseError:
			return nil, &Error{ExitParse, fmt.Sprintf("parse: %s:%d: %s", e.Path, e.Line, e.Msg)}
		}
		return nil, &Error{ExitParse, "parse: " + err.Error()}
	}
	return sc, nil
}

func writeOut(path string, data []byte) *Error {
	if err := os.WriteFile(path, data, 0o644); err != nil {
		return &Error{ExitIO, fmt.Sprintf("io: %s: cannot write", path)}
	}
	return nil
}

// timer accumulates the --timings stages (spec/m4.md) on the monotonic
// clock carried by time.Time.
type timer struct {
	t                         time.Time
	parse, build, work, write time.Duration
}

// lap adds the time since the previous lap to *stage.
func (tm *timer) lap(stage *time.Duration) {
	now := time.Now()
	*stage += now.Sub(tm.t)
	tm.t = now
}

func (tm *timer) line() string {
	ms := func(d time.Duration) float64 { return float64(d.Nanoseconds()) / 1e6 }
	return fmt.Sprintf("timings parse_ms=%.3f build_ms=%.3f work_ms=%.3f write_ms=%.3f\n",
		ms(tm.parse), ms(tm.build), ms(tm.work), ms(tm.write))
}

func run(argv []string, stderr io.Writer) *Error {
	a, uerr := ParseArgs(argv)
	if uerr != nil {
		return uerr
	}
	tm := &timer{t: time.Now()}
	sc, e := loadScene(a.Pos[0])
	if e != nil {
		return e
	}
	out := a.Str["--out"]
	stats := a.Flag["--stats"]
	switch a.Cmd {
	case "render":
		tm.lap(&tm.parse)
		pr := render.Prepare(sc)
		tm.lap(&tm.build)
		rgb, st := pr.Render(render.Options{
			Workers: int(a.uintOr("--workers", 1)), Spp: int(a.uintOr("--spp", 1)),
			Depth: int(a.uintOr("--depth", 0)), Seed: a.uintOr("--seed", 1)})
		tm.lap(&tm.work)
		if e := writeOut(out, ppm.Encode(sc.Width, sc.Height, rgb)); e != nil {
			return e
		}
		tm.lap(&tm.write)
		if stats {
			fmt.Fprintf(stderr, "stats rays=%d shadow=%d secondary=%d nodes=%d boxes=%d prims=%d\n",
				st.Primary, st.Shadow, st.Secondary, st.Nodes, st.Boxes, st.Prims)
			var b strings.Builder
			fmt.Fprintf(&b, "workers %d tiles", len(st.Tiles))
			for _, t := range st.Tiles {
				fmt.Fprintf(&b, " %d", t)
			}
			b.WriteByte('\n')
			io.WriteString(stderr, b.String())
		}
	case "build":
		tm.lap(&tm.parse)
		bv := geom.Build(sc.Prims)
		tm.lap(&tm.build)
		sum := fmt.Sprintf("raybench-bvh 1\nprimitives %d\nnodes %d\nleaves %d\ndepth %d\ndigest %016x\n",
			len(sc.Prims), len(bv.Nodes), bv.Leaves, bv.Depth, bv.Digest())
		if e := writeOut(out, []byte(sum)); e != nil {
			return e
		}
		tm.lap(&tm.write)
		if stats {
			fmt.Fprintf(stderr, "stats primitives=%d nodes=%d\n", len(sc.Prims), len(bv.Nodes))
		}
	case "trace":
		raysPath := a.Pos[1]
		data, err := rayio.ReadFile(raysPath)
		if err != nil {
			return &Error{ExitIO, fmt.Sprintf("io: %s: cannot read", raysPath)}
		}
		rays, err := rayio.Parse(data)
		if err != nil {
			return &Error{ExitParse, fmt.Sprintf("parse: %s:0: %s", raysPath, err)}
		}
		data = nil
		tm.lap(&tm.parse)
		n := len(rays) / 6
		buf := rayio.HitsBuffer(n)
		var tr *geom.Tracer
		hits := 0
		if a.Str["--mode"] == "brute" {
			tr = geom.NewTracer(nil, geom.NewGeometry(sc.Prims, nil))
			tm.lap(&tm.build)
			for i := 0; i < n; i++ {
				o, d := rayio.Ray(rays, i)
				id, t := tr.Brute(o, d)
				if id >= 0 {
					hits++
				}
				rayio.PutHit(buf, i, id, t)
			}
		} else {
			bv := geom.Build(sc.Prims)
			tr = geom.NewTracer(bv, geom.NewGeometry(sc.Prims, bv.Order))
			tm.lap(&tm.build)
			for i := 0; i < n; i++ {
				o, d := rayio.Ray(rays, i)
				id, t := tr.Closest(o, d)
				if id >= 0 {
					hits++
				}
				rayio.PutHit(buf, i, id, t)
			}
		}
		tm.lap(&tm.work)
		if e := writeOut(out, buf); e != nil {
			return e
		}
		tm.lap(&tm.write)
		if stats {
			fmt.Fprintf(stderr, "stats rays=%d hits=%d nodes=%d boxes=%d prims=%d\n",
				n, hits, tr.Ctr.Nodes, tr.Ctr.Boxes, tr.Ctr.Prims)
		}
	}
	if a.Flag["--timings"] {
		io.WriteString(stderr, tm.line())
	}
	return nil
}
