// Command gbrun is the gbbench headless driver for the Go port of SameBoy
// (see spec/RUN.md). It mirrors src/c/gbrun.c.
package main

import (
	"bufio"
	"fmt"
	"os"
	"strconv"
	"strings"
	"time"

	"gbbench/internal/gb"
)

const (
	fnvOffset = 0xcbf29ce484222325
	fnvPrime  = 0x100000001b3
)

var (
	pixels          [256 * 224]uint32
	framesDone      uint32
	framesTarget    uint32
	checkpointEvery uint32 = 60
	frameChain      uint64 = fnvOffset
	audioHash       uint64 = fnvOffset
	audioCount      uint64
	vblankTypes     [5]uint64
	out             *bufio.Writer
	traceOut        *bufio.Writer
	traceLeft       uint64
	machine         *gb.GB
)

type inputEvent struct {
	frame uint32
	mask  uint32
}

var events []inputEvent

func fnvByte(h uint64, b uint8) uint64 {
	h ^= uint64(b)
	h *= fnvPrime
	return h
}

func fnvU64(h, v uint64) uint64 {
	for i := 0; i < 8; i++ {
		h = fnvByte(h, uint8(v>>(8*i)))
	}
	return h
}

func framebufferHash() uint64 {
	h := uint64(fnvOffset)
	for i := 0; i < 160*144; i++ {
		px := pixels[i]
		h = fnvByte(h, uint8(px>>16))
		h = fnvByte(h, uint8(px>>8))
		h = fnvByte(h, uint8(px))
	}
	return h
}

func rgbEncode(r, g, b uint8) uint32 {
	return uint32(r)<<16 | uint32(g)<<8 | uint32(b)
}

func vblank(typ int) {
	if framesDone >= framesTarget {
		return
	}
	if uint(typ) < 5 {
		vblankTypes[typ]++
	}
	framesDone++
	if framesDone%checkpointEvery == 0 || framesDone == framesTarget {
		fb := framebufferHash()
		frameChain = fnvU64(fnvU64(fnvU64(frameChain, uint64(framesDone)), uint64(typ)), fb)
		fmt.Fprintf(out, "frame %d %d %016x\n", framesDone, typ, fb)
	}
}

func sample(s gb.Sample) {
	if framesDone >= framesTarget {
		return
	}
	l := uint16(s.Left)
	r := uint16(s.Right)
	audioHash = fnvByte(audioHash, uint8(l))
	audioHash = fnvByte(audioHash, uint8(l>>8))
	audioHash = fnvByte(audioHash, uint8(r))
	audioHash = fnvByte(audioHash, uint8(r>>8))
	audioCount++
}

func trace(address uint16, opcode uint8) {
	if traceLeft == 0 {
		return
	}
	traceLeft--
	af, bc, de, hl, sp, _ := machine.Registers()
	ime := 0
	if machine.IME() {
		ime = 1
	}
	fmt.Fprintf(traceOut, "%d %04x %02x af=%04x bc=%04x de=%04x hl=%04x sp=%04x ly=%02x div=%04x ime=%d\n",
		framesDone, address, opcode, af, bc, de, hl, sp, machine.LY(), machine.DivCounter(), ime)
}

func fail(format string, args ...any) {
	out.Flush()
	fmt.Fprintf(os.Stderr, format, args...)
	os.Exit(2)
}

func readFile(path string) []byte {
	b, err := os.ReadFile(path)
	if err != nil {
		fail("gbrun: cannot open %s\n", path)
	}
	return b
}

// parseUint mimics strtoul(..., 10): leading digits, 0 if none.
func parseUint(s string) uint64 {
	s = strings.TrimLeft(s, " \t\n\v\f\r")
	neg := false
	if s != "" && (s[0] == '+' || s[0] == '-') {
		neg = s[0] == '-'
		s = s[1:]
	}
	var v uint64
	for i := 0; i < len(s) && s[i] >= '0' && s[i] <= '9'; i++ {
		v = v*10 + uint64(s[i]-'0')
	}
	if neg {
		v = -v
	}
	return v
}

func loadInput(path string) {
	f, err := os.Open(path)
	if err != nil {
		fail("gbrun: cannot open %s\n", path)
	}
	defer f.Close()
	sc := bufio.NewScanner(f)
	for sc.Scan() {
		line := sc.Text()
		if line == "" || line[0] == '#' {
			continue
		}
		fields := strings.Fields(line)
		if len(fields) < 2 {
			fail("gbrun: bad input line: %s\n", line)
		}
		frame, err1 := strconv.ParseUint(fields[0], 10, 32)
		mask, err2 := strconv.ParseUint(strings.TrimPrefix(strings.TrimPrefix(fields[1], "0x"), "0X"), 16, 32)
		if err1 != nil || err2 != nil {
			fail("gbrun: bad input line: %s\n", line)
		}
		if len(events) > 0 && uint32(frame) < events[len(events)-1].frame {
			fail("gbrun: input not sorted\n")
		}
		events = append(events, inputEvent{uint32(frame), uint32(mask) & 0xFF})
	}
}

func usage() {
	fail("usage: gbrun --model dmg|cgb --boot BOOT.bin --frames N [--every K] [--input FILE] [--audio RATE] [--dump OUT.ppm] [--trace FILE [--trace-limit N]] [--timings] ROM\n")
}

func main() {
	out = bufio.NewWriterSize(os.Stdout, 1<<16)
	defer out.Flush()

	var modelName, bootPath, inputPath, romPath, dumpPath, tracePath string
	traceLimit := uint64(2000000)
	audioRate := uint32(0)
	timings := false
	args := os.Args
	for i := 1; i < len(args); i++ {
		a := args[i]
		hasNext := i+1 < len(args)
		switch {
		case a == "--model" && hasNext:
			i++
			modelName = args[i]
		case a == "--boot" && hasNext:
			i++
			bootPath = args[i]
		case a == "--frames" && hasNext:
			i++
			framesTarget = uint32(parseUint(args[i]))
		case a == "--every" && hasNext:
			i++
			checkpointEvery = uint32(parseUint(args[i]))
		case a == "--input" && hasNext:
			i++
			inputPath = args[i]
		case a == "--audio" && hasNext:
			i++
			audioRate = uint32(parseUint(args[i]))
		case a == "--dump" && hasNext:
			i++
			dumpPath = args[i]
		case a == "--trace" && hasNext:
			i++
			tracePath = args[i]
		case a == "--trace-limit" && hasNext:
			i++
			traceLimit = parseUint(args[i])
		case a == "--timings":
			timings = true
		case len(a) > 0 && a[0] == '-':
			usage()
		default:
			romPath = a
		}
	}
	if modelName == "" || bootPath == "" || romPath == "" || framesTarget == 0 || checkpointEvery == 0 {
		usage()
	}
	var model uint32
	switch modelName {
	case "dmg":
		model = gb.ModelDMGB
	case "cgb":
		model = gb.ModelCGBE
	default:
		usage()
	}
	if inputPath != "" {
		loadInput(inputPath)
	}

	t0 := time.Now()
	machine = gb.New(model)
	boot := readFile(bootPath)
	rom := readFile(romPath)
	machine.LoadBootROM(boot)
	if err := machine.LoadROM(rom); err != nil {
		fail("gbrun: %v\n", err)
	}
	machine.SetPixelsOutput(pixels[:])
	machine.SetRGBEncodeCallback(rgbEncode)
	machine.SetVblankCallback(vblank)
	machine.SetColorCorrectionCurves()
	machine.SetEmulateJoypadBouncing(false)
	if audioRate != 0 {
		machine.SetSampleRate(audioRate)
		machine.SetHighpassAccurate()
		machine.SetSampleCallback(sample)
	}
	machine.SetTurbo(true, true)
	var traceFile *os.File
	if tracePath != "" {
		var err error
		traceFile, err = os.Create(tracePath)
		if err != nil {
			fail("gbrun: cannot write %s\n", tracePath)
		}
		traceOut = bufio.NewWriterSize(traceFile, 1<<20)
		traceLeft = traceLimit
		machine.SetExecutionCallback(trace)
	}

	fmt.Fprintf(out, "gbrun 1\n")
	t1 := time.Now()
	var cycles uint64
	eventNext := 0
	for framesDone < framesTarget {
		for eventNext < len(events) && events[eventNext].frame <= framesDone {
			machine.SetKeyMask(events[eventNext].mask)
			eventNext++
		}
		cycles += uint64(machine.Run())
	}
	t2 := time.Now()

	fb := framebufferHash()
	fmt.Fprintf(out, "vblanks normal=%d lcd_off=%d artificial=%d repeat=%d skipped=%d\n",
		vblankTypes[0], vblankTypes[1], vblankTypes[2], vblankTypes[3], vblankTypes[4])
	fmt.Fprintf(out, "cycles %d\n", cycles)
	fmt.Fprintf(out, "final_fb %016x\n", fb)
	fmt.Fprintf(out, "frame_chain %016x\n", frameChain)
	fmt.Fprintf(out, "audio %d %016x\n", audioCount, audioHash)
	af, bc, de, hl, sp, pc := machine.Registers()
	fmt.Fprintf(out, "cpu af=%04x bc=%04x de=%04x hl=%04x sp=%04x pc=%04x\n", af, bc, de, hl, sp, pc)
	if traceFile != nil {
		traceOut.Flush()
		traceFile.Close()
	}
	if dumpPath != "" {
		buf := make([]byte, 0, 15+160*144*3)
		buf = append(buf, "P6\n160 144\n255\n"...)
		for i := 0; i < 160*144; i++ {
			buf = append(buf, uint8(pixels[i]>>16), uint8(pixels[i]>>8), uint8(pixels[i]))
		}
		if err := os.WriteFile(dumpPath, buf, 0o644); err != nil {
			fail("gbrun: cannot write %s\n", dumpPath)
		}
	}
	if timings {
		ms := func(d time.Duration) float64 { return float64(d.Nanoseconds()) / 1e6 }
		fmt.Fprintf(os.Stderr, "timing setup_ms=%.3f run_ms=%.3f\n", ms(t1.Sub(t0)), ms(t2.Sub(t1)))
	}
}
