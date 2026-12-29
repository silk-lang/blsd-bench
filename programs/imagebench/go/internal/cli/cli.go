// Package cli is the imgb command line (spec/m1.md section 2): parsing,
// buffers, dispatch (once per run, outside the pixel loops), timer, output.
package cli

import (
	"os"
	"strconv"
	"strings"
	"time"

	"imgb/internal/diag"
	"imgb/internal/kernels"
	"imgb/internal/pam"
	"imgb/internal/view"
)

const help = "usage: imgb <command> <input>... --out PATH [options]\n" +
	"commands:\n" +
	"  gray IN           luma to R, G and B; keep alpha\n" +
	"  composite BG OV   overlay OV on the opaque background BG\n" +
	"  blur IN           5x5 binomial blur of every channel\n" +
	"  histogram IN      256-bin luma histogram as text\n" +
	"  resize IN         bilinear resize to --size WxH\n" +
	"  transpose IN      swap rows and columns\n" +
	"  pipeline IN       resize to --size WxH, blur, gray\n" +
	"  copy IN           copy the pixels (control)\n" +
	"options:\n" +
	"  --out PATH        output file (required)\n" +
	"  --size WxH        output size for resize and pipeline\n" +
	"  --impl KIND       portable (default) or vector\n" +
	"  --timings         print the processing time to stderr\n"

const (
	cGray = iota
	cComposite
	cBlur
	cHistogram
	cResize
	cTranspose
	cPipeline
	cCopy
	nCommands
)

var commands = [nCommands]string{"gray", "composite", "blur", "histogram", "resize", "transpose", "pipeline", "copy"}
var nInputs = [nCommands]int{1, 2, 1, 1, 1, 1, 1, 1}

type options struct {
	cmd     int
	inputs  []string
	out     string
	dw, dh  int
	hasSize bool
	vector  bool
	timings bool
	layout  bool // --test-layout given
	loff    int
	lpad    int
}

func isDigit(c byte) bool { return c >= '0' && c <= '9' }

// dimField matches [1-9][0-9]{0,4}.
func dimField(s string) (int, bool) {
	if len(s) < 1 || len(s) > 5 || s[0] < '1' || s[0] > '9' {
		return 0, false
	}
	r := 0
	for i := 0; i < len(s); i++ {
		if !isDigit(s[i]) {
			return 0, false
		}
		r = r*10 + int(s[i]-'0')
	}
	return r, true
}

// smallField matches one or two decimal digits with value <= max.
func smallField(s string, max int) (int, bool) {
	if len(s) < 1 || len(s) > 2 {
		return 0, false
	}
	r := 0
	for i := 0; i < len(s); i++ {
		if !isDigit(s[i]) {
			return 0, false
		}
		r = r*10 + int(s[i]-'0')
	}
	if r > max {
		return 0, false
	}
	return r, true
}

// parseArgs returns (-1) after printing help, 0 on success, else the exit code.
func parseArgs(args []string, o *options) int {
	if len(args) < 1 {
		return diag.Usage("missing command", "")
	}
	c := args[0]
	if c == "help" || c == "--help" {
		if _, err := os.Stdout.WriteString(help); err != nil {
			return diag.ExitIO
		}
		return -1
	}
	o.cmd = -1
	for i, name := range commands {
		if c == name {
			o.cmd = i
		}
	}
	if o.cmd < 0 {
		return diag.Usage("unknown command ", c)
	}
	sized := o.cmd == cResize || o.cmd == cPipeline
	var seen [5]bool
	for i := 1; i < len(args); i++ {
		a := args[i]
		if strings.HasPrefix(a, "--") {
			k := -1
			switch a {
			case "--out":
				k = 0
			case "--size":
				k = 1
			case "--impl":
				k = 2
			case "--timings":
				k = 3
			case "--test-layout":
				k = 4
			}
			if k < 0 || (k == 1 && !sized) {
				return diag.Usage("unknown option ", a)
			}
			if seen[k] {
				return diag.Usage("duplicate option ", a)
			}
			seen[k] = true
			if k == 3 {
				o.timings = true
				continue
			}
			if i+1 >= len(args) {
				return diag.Usage("missing value for ", a)
			}
			i++
			v := args[i]
			switch k {
			case 0:
				if v == "" {
					return diag.Usage("bad value for --out", "")
				}
				o.out = v
			case 2:
				switch v {
				case "portable":
					o.vector = false
				case "vector":
					o.vector = true
				default:
					return diag.Usage("bad value for --impl", "")
				}
			case 1:
				x := strings.IndexByte(v, 'x')
				if x < 0 {
					return diag.Usage("bad value for --size", "")
				}
				dw, ok1 := dimField(v[:x])
				dh, ok2 := dimField(v[x+1:])
				if !ok1 || !ok2 {
					return diag.Usage("bad value for --size", "")
				}
				if dw > pam.MaxDim || dh > pam.MaxDim || int64(dw)*int64(dh) > pam.MaxArea {
					return diag.Usage("value out of range for --size", "")
				}
				o.dw, o.dh, o.hasSize = dw, dh, true
			case 4:
				colon := strings.IndexByte(v, ':')
				if colon < 0 {
					return diag.Usage("bad value for --test-layout", "")
				}
				off, ok1 := smallField(v[:colon], 31)
				pad, ok2 := smallField(v[colon+1:], 63)
				if !ok1 || !ok2 {
					return diag.Usage("bad value for --test-layout", "")
				}
				o.loff, o.lpad, o.layout = off, pad, true
			}
			continue
		}
		if len(o.inputs) == nInputs[o.cmd] {
			return diag.Usage("unexpected argument ", a)
		}
		o.inputs = append(o.inputs, a)
	}
	if len(o.inputs) < nInputs[o.cmd] {
		return diag.Usage("missing input", "")
	}
	if o.out == "" {
		return diag.Usage("--out is required", "")
	}
	if sized && !o.hasSize {
		return diag.Usage("--size is required", "")
	}
	return 0
}

// vectorKernel is the kernel name for op, or "" when this executable has
// no vector implementation of it. Go 1.24 has no vector types or
// intrinsics and assembly is out of scope (spec/m3.md), so: none.
func vectorKernel(op string) string { return "" }

// Run executes imgb with args (without the program name) and returns the
// exit code.
func Run(args []string) int {
	var o options
	r := parseArgs(args, &o)
	if r == -1 {
		return 0
	}
	if r != 0 {
		return r
	}
	op := commands[o.cmd]
	kernel := "scalar"
	if o.vector {
		kernel = vectorKernel(op)
		if kernel == "" {
			return diag.Unsupported(op)
		}
	}
	in := make([]pam.Image, len(o.inputs))
	for i, p := range o.inputs {
		if r = pam.Read(p, &in[i]); r != 0 {
			return r
		}
	}
	src := in[0].View
	var src2 view.View
	if o.cmd == cComposite {
		b, f := in[0].View, in[1].View
		if b.Width != f.Width || b.Height != f.Height {
			return diag.Input(o.inputs[1], "size "+strconv.Itoa(f.Width)+"x"+strconv.Itoa(f.Height)+
				" does not match background "+strconv.Itoa(b.Width)+"x"+strconv.Itoa(b.Height))
		}
		for y := 0; y < b.Height; y++ {
			row := b.Row(y)
			for x := 0; x < b.Width; x++ {
				if row[4*x+3] != 255 {
					return diag.Input(o.inputs[0], "background not opaque at "+strconv.Itoa(x)+","+strconv.Itoa(y))
				}
			}
		}
		src2 = f
	}
	var a alloc
	a.layout, a.off, a.pad = o.layout, o.loff, o.lpad
	// Inputs are copied into their own 64-byte aligned views (guarded with
	// --test-layout) before the timer (spec/m2.md).
	{
		vs := [2]*view.View{&src, &src2}
		names := [2]string{"input", "input2"}
		for i := range o.inputs {
			nv := a.view(vs[i].Width, vs[i].Height, names[i], guardIn)
			for y := 0; y < nv.Height; y++ {
				copy(nv.Row(y), vs[i].Row(y))
			}
			*vs[i] = nv
		}
	}
	// Allocate every output and temporary before the timer.
	ow, oh := src.Width, src.Height
	switch o.cmd {
	case cResize, cPipeline:
		ow, oh = o.dw, o.dh
	case cTranspose:
		ow, oh = src.Height, src.Width
	}
	var dst, ia, ib view.View
	var tmp []uint16
	var xt, yt []view.Tap
	var counts [256]uint32
	if o.cmd != cHistogram {
		dst = a.view(ow, oh, "output", guardOut)
	}
	if o.cmd == cBlur || o.cmd == cPipeline {
		tmp = alignedU16(ow * oh * 4)
	}
	if o.cmd == cResize || o.cmd == cPipeline {
		xt = make([]view.Tap, ow)
		yt = make([]view.Tap, oh)
	}
	if o.cmd == cPipeline {
		ia = a.view(ow, oh, "intermediate-a", guardOut)
		ib = a.view(ow, oh, "intermediate-b", guardOut)
	}
	// Pre-touch every buffer the passes write (spec/m2.md): faults stay outside the timer.
	for _, v := range []view.View{dst, ia, ib} {
		for i := range v.Data {
			v.Data[i] = 0xA5
		}
	}
	for i := range tmp {
		tmp[i] = 0xA5A5
	}
	for i := range xt {
		xt[i] = view.Tap{}
	}
	for i := range yt {
		yt[i] = view.Tap{}
	}
	t0 := time.Now()
	switch o.cmd {
	case cGray:
		kernels.Gray(&src, &dst)
	case cComposite:
		kernels.Composite(&src, &src2, &dst)
	case cBlur:
		kernels.Blur(&src, tmp, &dst)
	case cHistogram:
		kernels.Histogram(&src, &counts)
	case cCopy:
		kernels.Copy(&src, &dst)
	case cTranspose:
		kernels.Transpose(&src, &dst)
	case cResize:
		kernels.ResizeTable(src.Width, ow, xt)
		kernels.ResizeTable(src.Height, oh, yt)
		kernels.Resize(&src, xt, yt, &dst)
	case cPipeline:
		kernels.ResizeTable(src.Width, ow, xt)
		kernels.ResizeTable(src.Height, oh, yt)
		kernels.Resize(&src, xt, yt, &ia)
		kernels.Blur(&ia, tmp, &ib)
		kernels.Gray(&ib, &dst)
	}
	ns := time.Since(t0).Nanoseconds()
	if o.layout {
		if r = a.check(); r != 0 {
			return r
		}
	}
	pixels := int64(ow) * int64(oh)
	if o.cmd == cHistogram {
		text := make([]byte, 0, 256*24)
		for i, c := range counts {
			text = strconv.AppendInt(text, int64(i), 10)
			text = append(text, ' ')
			text = strconv.AppendUint(text, uint64(c), 10)
			text = append(text, '\n')
		}
		if r = pam.WriteAll(o.out, text); r != 0 {
			return r
		}
	} else {
		w := contiguous(&dst)
		if r = pam.Write(o.out, &w); r != 0 {
			return r
		}
	}
	if o.timings {
		impl := "portable"
		if o.vector {
			impl = "vector"
		}
		_, _ = os.Stderr.WriteString("timings op=" + op + " impl=" + impl + " kernel=" + kernel +
			" pixels=" + strconv.FormatInt(pixels, 10) + " process_ns=" + strconv.FormatInt(ns, 10) + "\n")
	}
	return 0
}

// contiguous returns v, or a contiguous copy of it when its rows are padded.
func contiguous(v *view.View) view.View {
	if v.Contiguous() {
		return *v
	}
	rb := v.Width * 4
	p := make([]byte, rb*v.Height)
	for y := 0; y < v.Height; y++ {
		copy(p[y*rb:y*rb+rb], v.Row(y))
	}
	return view.View{Data: p, Width: v.Width, Height: v.Height, Stride: rb}
}
