package cli

import "testing"

func TestParseArgs(t *testing.T) {
	bad := [][]string{
		{}, {"paint", "s", "--out", "o"},
		{"render"}, {"render", "--out", "x"}, {"render", "s"}, {"render", "s", "--out"},
		{"render", "s", "--out", "a", "--out", "b"},
		{"render", "s", "--out", "a", "--fast", "1"}, {"render", "s", "--out", "a", "--workers", "0"},
		{"render", "s", "--out", "a", "--workers", "65"}, {"render", "s", "--out", "a", "--spp", "1025"}, {"render", "s", "--out", "a", "--spp", "0"},
		{"render", "s", "--out", "a", "--seed", "-1"}, {"render", "s", "--out", "a", "--seed", "18446744073709551616"},
		{"render", "s", "--out", "a", "--seed", "999999999999999999999"}, {"render", "s", "--out", "a", "--depth", "17"},
		{"render", "s", "--out", "a", "--depth", "+1"}, {"render", "s", "--out", "a", "--depth", ""},
		{"render", "s", "--out", "a", "--stats", "--stats"},
		{"build", "s", "--out", "a", "--timings", "--timings"}, {"render", "s", "--out", "a", "--timings", "1"},
		{"build", "s", "--out", "a", "--workers", "2"}, {"build", "s"},
		{"trace", "s", "--out", "a"}, {"trace", "s", "r", "--out", "a", "--mode", "fast"},
		{"trace", "s", "--r", "--out", "a"}, {"trace", "s", "r", "--out", "a", "--mode"},
	}
	for _, a := range bad {
		if _, err := ParseArgs(a); err == nil || err.Code != ExitUsage {
			t.Errorf("%q: want usage error", a)
		}
	}
	a, err := ParseArgs([]string{"render", "s", "--seed", "18446744073709551615", "--stats", "--out", "o", "--workers", "64", "--depth", "16", "--spp", "1"})
	if err != nil || a.Uint["--seed"] != ^uint64(0) || a.Uint["--workers"] != 64 || a.Str["--out"] != "o" || !a.Flag["--stats"] {
		t.Errorf("good args: %+v %v", a, err)
	}
	a, err = ParseArgs([]string{"trace", "s", "r", "--mode", "brute", "--out", "--stats"})
	if err != nil || a.Str["--mode"] != "brute" || a.Str["--out"] != "--stats" || a.Flag["--stats"] {
		t.Errorf("trace args: %+v %v", a, err)
	}
	for _, cmd := range [][]string{{"render", "s"}, {"build", "s"}, {"trace", "s", "r"}} {
		a, err = ParseArgs(append(cmd, "--timings", "--out", "o"))
		if err != nil || !a.Flag["--timings"] || a.Str["--out"] != "o" {
			t.Errorf("%s --timings: %+v %v", cmd[0], a, err)
		}
	}
}
