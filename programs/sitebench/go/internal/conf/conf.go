// Package conf parses SRC/site.conf.
package conf

import (
	"bytes"

	"siteb/internal/diag"
	"siteb/internal/text"
)

// Path is the diagnostic path of the configuration file.
const Path = "site.conf"

// Site holds the site settings.
type Site struct {
	Title   []byte
	BaseURL []byte
}

func validBaseURL(v []byte) bool {
	if !(bytes.HasPrefix(v, []byte("http://")) || bytes.HasPrefix(v, []byte("https://"))) ||
		!bytes.HasSuffix(v, []byte("/")) {
		return false
	}
	for _, c := range v {
		if c <= 0x20 || c == '"' || c == '<' || c == '>' {
			return false
		}
	}
	return true
}

// Parse validates and parses the configuration file content.
func Parse(data []byte) (*Site, *diag.Error) {
	if off := text.InvalidUTF8(data); off >= 0 {
		return nil, diag.New(diag.BadUTF8, Path, off)
	}
	s := &Site{}
	var haveTitle, haveURL bool
	for _, ln := range text.SplitLines(data) {
		if text.IsBlank(ln.Text) {
			continue
		}
		key, v, ok := text.ParseEntry(ln.Text)
		off := ln.Off()
		switch {
		case ok && string(key) == "title" && !haveTitle:
			if len(v) == 0 {
				return nil, diag.New(diag.BadValue, Path, off)
			}
			s.Title, haveTitle = v, true
		case ok && string(key) == "base_url" && !haveURL:
			if !validBaseURL(v) {
				return nil, diag.New(diag.BadValue, Path, off)
			}
			s.BaseURL, haveURL = v, true
		default:
			return nil, diag.New(diag.Config, Path, off)
		}
	}
	if !haveTitle || !haveURL {
		return nil, diag.New(diag.Config, Path, len(data))
	}
	return s, nil
}
