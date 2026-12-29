package site

import (
	"encoding/binary"
	"io/fs"
	"os"
	"path/filepath"
	"strings"

	"siteb/internal/diag"
	"siteb/internal/page"
	"siteb/internal/text"
)

// The cache file (format in README.md, "Cache format"): a 24-byte header
// (magic, payload length, checksum) and a length-prefixed binary payload.
const (
	cacheFile   = "siteb-go.cache"
	cacheMagic  = "SBGOCACH"
	cacheSchema = "siteb-go-m3.1"
	headerSize  = 24
)

// cacheData is a loaded cache.
type cacheData struct {
	confHash  uint64
	templates map[string]uint64
	outputs   map[string]uint64 // managed output path -> hash of its bytes
	outOrder  []string          // outputs in file order
	pages     map[string]*Facts // by path; URL and Dirs set
}

func cacheChecksum(payload []byte) uint64 {
	var n [8]byte
	binary.LittleEndian.PutUint64(n[:], uint64(len(payload)))
	return text.FNV1a64Add(text.FNV1a64(payload), n[:])
}

// ---------------------------------------------------------------- encoding

type encoder struct{ b []byte }

func (e *encoder) uint(v uint64)  { e.b = binary.AppendUvarint(e.b, v) }
func (e *encoder) int(v int)      { e.b = binary.AppendVarint(e.b, int64(v)) }
func (e *encoder) u64(v uint64)   { e.b = binary.LittleEndian.AppendUint64(e.b, v) }
func (e *encoder) bytes(s []byte) { e.uint(uint64(len(s))); e.b = append(e.b, s...) }
func (e *encoder) str(s string)   { e.uint(uint64(len(s))); e.b = append(e.b, s...) }
func (e *encoder) byte1(c byte)   { e.b = append(e.b, c) }
func (e *encoder) count(n int)    { e.uint(uint64(n)) }

func (e *encoder) facts(f *Facts) {
	e.str(f.Path)
	e.u64(f.Hash)
	var flags byte
	if f.Draft {
		flags |= 1
	}
	if f.HasBody {
		flags |= 2
	}
	e.byte1(flags)
	e.bytes(f.Title)
	e.int(f.Weight)
	e.count(len(f.Tags))
	for _, t := range f.Tags {
		e.bytes(t)
	}
	e.str(f.Template)
	e.int(f.TemplateOff)
	e.count(len(f.Anchors))
	for a := range f.Anchors {
		e.str(a)
	}
	e.bytes(f.TOC)
	e.count(len(f.Links))
	for _, l := range f.Links {
		e.uint(uint64(l.Off))
		if l.Xref {
			e.byte1(1)
		} else {
			e.byte1(0)
		}
		e.bytes(l.Dest)
	}
	e.count(len(f.Terms))
	for _, tc := range f.Terms {
		e.str(tc.Term)
		e.uint(uint64(tc.Count))
	}
	if f.HasBody {
		e.bytes(f.Body)
		e.count(len(f.Slots))
		for _, s := range f.Slots {
			e.uint(uint64(s.Pos))
			e.str(s.Target)
		}
	}
}

type output struct {
	path string
	hash uint64
}

// saveCache writes the cache atomically: a temporary file in dir, renamed
// over the old cache.
func saveCache(dir, out string, confHash uint64, tplNames []string, tplHash map[string]uint64,
	facts []*Facts, outputs []output) *diag.Error {
	e := &encoder{b: make([]byte, headerSize, 1<<16)}
	e.str(cacheSchema)
	e.str(out)
	e.u64(confHash)
	e.count(len(tplNames))
	for _, n := range tplNames {
		e.str(n)
		e.u64(tplHash[n])
	}
	e.count(len(outputs))
	for _, o := range outputs {
		e.str(o.path)
		e.u64(o.hash)
	}
	e.count(len(facts))
	for _, f := range facts {
		e.facts(f)
	}
	payload := e.b[headerSize:]
	copy(e.b, cacheMagic)
	binary.LittleEndian.PutUint64(e.b[8:], uint64(len(payload)))
	binary.LittleEndian.PutUint64(e.b[16:], cacheChecksum(payload))

	if err := os.MkdirAll(dir, 0o777); err != nil {
		return diag.New(diag.IO, dir, 0)
	}
	dest := filepath.Join(dir, cacheFile)
	tmp := dest + ".tmp"
	if err := os.WriteFile(tmp, e.b, 0o666); err != nil {
		return diag.New(diag.IO, tmp, 0)
	}
	if err := os.Rename(tmp, dest); err != nil {
		return diag.New(diag.IO, dest, 0)
	}
	return nil
}

// ---------------------------------------------------------------- decoding

// decoder reads the payload; any malformed input sets bad (never panics).
type decoder struct {
	b   []byte
	i   int
	bad bool
}

func (d *decoder) uint() uint64 {
	if d.bad {
		return 0
	}
	v, n := binary.Uvarint(d.b[d.i:])
	if n <= 0 {
		d.bad = true
		return 0
	}
	d.i += n
	return v
}

func (d *decoder) int() int {
	if d.bad {
		return 0
	}
	v, n := binary.Varint(d.b[d.i:])
	if n <= 0 {
		d.bad = true
		return 0
	}
	d.i += n
	return int(v)
}

func (d *decoder) u64() uint64 {
	if d.bad || len(d.b)-d.i < 8 {
		d.bad = true
		return 0
	}
	v := binary.LittleEndian.Uint64(d.b[d.i:])
	d.i += 8
	return v
}

func (d *decoder) byte1() byte {
	if d.bad || d.i >= len(d.b) {
		d.bad = true
		return 0
	}
	d.i++
	return d.b[d.i-1]
}

// count reads an element count; every element takes at least one byte.
func (d *decoder) count() int {
	n := d.uint()
	if n > uint64(len(d.b)-d.i) {
		d.bad = true
		return 0
	}
	return int(n)
}

// bytes returns a slice of the payload (not copied).
func (d *decoder) bytes() []byte {
	n := d.count()
	if d.bad {
		return nil
	}
	s := d.b[d.i : d.i+n : d.i+n]
	d.i += n
	return s
}

func (d *decoder) str() string { return string(d.bytes()) }

func (d *decoder) facts() *Facts {
	f := &Facts{}
	path := d.str()
	if d.bad || !strings.HasPrefix(path, "content/") || !strings.HasSuffix(path, ".md") || !ValidPagePath(path) {
		d.bad = true
		return nil
	}
	f.setPath(path)
	f.Hash = d.u64()
	flags := d.byte1()
	f.Draft, f.HasBody = flags&1 != 0, flags&2 != 0
	f.Title = d.bytes()
	f.Weight = d.int()
	if n := d.count(); n > 0 {
		f.Tags = make([][]byte, n)
		for i := range f.Tags {
			f.Tags[i] = d.bytes()
		}
	}
	f.Template = d.str()
	f.TemplateOff = d.int()
	n := d.count()
	f.Anchors = make(map[string]struct{}, n)
	for range n {
		f.Anchors[d.str()] = struct{}{}
	}
	f.TOC = d.bytes()
	if n := d.count(); n > 0 {
		f.Links = make([]page.LinkRef, n)
		for i := range f.Links {
			l := &f.Links[i]
			l.Off = int(d.uint())
			l.Xref = d.byte1() != 0
			l.Dest = d.bytes()
		}
	}
	if n := d.count(); n > 0 {
		f.Terms = make([]page.TermCount, n)
		for i := range f.Terms {
			f.Terms[i].Term = d.str()
			f.Terms[i].Count = int(d.uint())
		}
	}
	if f.HasBody {
		f.Body = d.bytes()
		if n := d.count(); n > 0 {
			f.Slots = make([]page.Slot, n)
			prev := 0
			for i := range f.Slots {
				s := &f.Slots[i]
				s.Pos = int(d.uint())
				s.Target = d.str()
				if s.Pos < prev || s.Pos > len(f.Body) {
					d.bad = true
				}
				prev = s.Pos
			}
		}
	}
	if d.bad {
		return nil
	}
	return f
}

// loadCache returns the cache in dir, or nil when it is missing, damaged,
// of another schema or written for another OUT argument.
func loadCache(dir, out string) *cacheData {
	data, err := os.ReadFile(filepath.Join(dir, cacheFile))
	if err != nil || len(data) < headerSize || string(data[:8]) != cacheMagic {
		return nil
	}
	payload := data[headerSize:]
	if binary.LittleEndian.Uint64(data[8:]) != uint64(len(payload)) ||
		binary.LittleEndian.Uint64(data[16:]) != cacheChecksum(payload) {
		return nil
	}
	d := &decoder{b: payload}
	if d.str() != cacheSchema || d.str() != out || d.bad {
		return nil
	}
	c := &cacheData{confHash: d.u64()}
	n := d.count()
	c.templates = make(map[string]uint64, n)
	for range n {
		name := d.str()
		c.templates[name] = d.u64()
	}
	n = d.count()
	c.outputs = make(map[string]uint64, n)
	c.outOrder = make([]string, 0, n)
	for range n {
		p := d.str()
		if !validOutput(p) {
			return nil
		}
		c.outputs[p] = d.u64()
		c.outOrder = append(c.outOrder, p)
	}
	n = d.count()
	c.pages = make(map[string]*Facts, n)
	for range n {
		f := d.facts()
		if d.bad {
			return nil
		}
		c.pages[f.Path] = f
	}
	if d.bad || d.i != len(payload) {
		return nil
	}
	return c
}

// validOutput reports whether p can be a managed output path, so a cache
// never makes the build delete anything else.
func validOutput(p string) bool {
	if reserved[p] {
		return true
	}
	base, ok := strings.CutSuffix(p, ".html")
	return ok && ValidPagePath("content/"+base+".md")
}

// dirSize is the total size of the files under dir.
func dirSize(dir string) int64 {
	var total int64
	filepath.WalkDir(dir, func(_ string, e fs.DirEntry, err error) error {
		if err == nil && !e.IsDir() {
			if fi, err := e.Info(); err == nil {
				total += fi.Size()
			}
		}
		return nil
	})
	return total
}
