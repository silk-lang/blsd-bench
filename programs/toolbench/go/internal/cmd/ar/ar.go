// Package ar implements ar KEY ARCHIVE [FILE]... (spec/full.md 8): the
// operations r, d, t, x and p with the modifiers c and v.
package ar

import (
	"errors"
	"strconv"
	"strings"
	"syscall"

	"toolb/internal/lib/archive"
	"toolb/internal/lib/diag"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

func write(name string, members []archive.ArMember) bool {
	if err := archive.WriteFile(name, archive.SerializeAr(members)); err != nil {
		diag.FileError(name, err)
		return false
	}
	return true
}

func Main(args []string) int {
	p := opts.New(args, "")
	for p.Next() {
	}
	if p.Failed() {
		return 2
	}
	ops := p.Operands()
	if len(ops) < 1 {
		return diag.MissingOperand()
	}
	key := ops[0]
	if key == "" || strings.IndexByte("rdtxp", key[0]) < 0 || strings.Trim(key[1:], "cv") != "" {
		return diag.InvalidArgument(key)
	}
	if len(ops) < 2 {
		return diag.MissingOperand()
	}
	op, verbose := key[0], strings.IndexByte(key[1:], 'v') >= 0
	name, names := ops[1], ops[2:]
	data, err := stream.ReadFile(name)
	if err != nil {
		if !errors.Is(err, syscall.ENOENT) || op != 'r' {
			diag.FileError(name, err)
			return 2
		}
		data = []byte(archive.ArMagic)
	}
	members, err := archive.ParseAr(data)
	if err != nil {
		return diag.DataError(name)
	}
	failed := false
	switch op {
	case 'r':
		for _, f := range names {
			mname := f[strings.LastIndexByte(f, '/')+1:]
			if len(mname) > 15 {
				diag.Print(f + ": name too long")
				failed = true
				continue
			}
			body, err := stream.ReadFile(f)
			if err != nil {
				diag.FileError(f, err)
				failed = true
				continue
			}
			found := false
			for k := range members {
				if members[k].Name == mname {
					members[k].Data = body
					found = true
					break
				}
			}
			if !found {
				members = append(members, archive.ArMember{Name: mname, Data: body})
			}
			if verbose {
				stream.WriteString("a - " + mname + "\n")
			}
		}
		if !write(name, members) {
			return 2
		}
	case 'd':
		for _, nm := range names {
			found := false
			for k := range members {
				if members[k].Name == nm {
					members = append(members[:k], members[k+1:]...)
					found = true
					if verbose {
						stream.WriteString("d - " + nm + "\n")
					}
					break
				}
			}
			if !found {
				diag.Print(nm + ": not found")
				failed = true
			}
		}
		if !write(name, members) {
			return 2
		}
	default:
		chosen := members
		if len(names) > 0 {
			chosen = nil
			for _, nm := range names {
				hit := false
				for _, m := range members {
					if m.Name == nm {
						chosen = append(chosen, m)
						hit = true
					}
				}
				if !hit {
					diag.Print(nm + ": not found")
					failed = true
				}
			}
		}
		for _, m := range chosen {
			switch op {
			case 't':
				if verbose {
					stream.WriteString("rw-r--r-- 0/0 " + strconv.Itoa(len(m.Data)) + " " + m.Name + "\n")
				} else {
					stream.WriteString(m.Name + "\n")
				}
			case 'p':
				stream.Write(m.Data)
			default:
				if err := archive.WriteFile(m.Name, m.Data); err != nil {
					diag.FileError(m.Name, err)
					failed = true
					continue
				}
				if verbose {
					stream.WriteString("x - " + m.Name + "\n")
				}
			}
		}
	}
	if failed {
		return 2
	}
	return 0
}
