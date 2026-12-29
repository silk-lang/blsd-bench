package site

import "strconv"

// Stats are the work counters of spec m3 section 6.
type Stats struct {
	FilesDiscovered int
	BytesRead       int
	PagesParsed     int
	PagesRendered   int
	OutputsWritten  int
	OutputsDeleted  int
	LinksResolved   int
	IndexTerms      int
	TermsChanged    int
	CacheUsed       int
	CacheBytes      int64
}

// Format returns the --stats file content.
func (s *Stats) Format() []byte {
	var b []byte
	add := func(name string, v int) {
		b = append(b, name...)
		b = append(b, ' ')
		b = strconv.AppendInt(b, int64(v), 10)
		b = append(b, '\n')
	}
	add("files_discovered", s.FilesDiscovered)
	add("bytes_read", s.BytesRead)
	add("pages_parsed", s.PagesParsed)
	add("pages_rendered", s.PagesRendered)
	add("outputs_written", s.OutputsWritten)
	add("outputs_deleted", s.OutputsDeleted)
	add("links_resolved", s.LinksResolved)
	add("index_terms", s.IndexTerms)
	add("terms_changed", s.TermsChanged)
	add("cache_used", s.CacheUsed)
	add("cache_bytes", int(s.CacheBytes))
	return b
}
