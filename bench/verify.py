"""Offline checks on published evidence. Does not compile or run any lister."""

import csv
import json
import math
from collections import Counter, defaultdict
from pathlib import Path

from common import configs, digest, label, results


def rows(name):
    with (results / (name + ".csv")).open() as f:
        return list(csv.DictReader(f))


def group(r):
    return (r["language"], r["backend"], r["profile"])


def read_json(name):
    return json.loads((results / (name + ".json")).read_text())


def evidence():
    data = read_json("environment")
    sources = data["sources"]
    for p, h in sources.items():
        assert digest(Path(p).read_bytes()) == h, (p, h)
    assert set(data["commands"]) == {label(c) for c in configs}
    cases = read_json("workloads")
    names = [w["workload"] for w in cases]
    checks = rows("checks")
    seen = defaultdict(set)
    for r in checks:
        assert r["ok"] == "True"
        seen[r["command"]].add(
            (r["stdout_sha256"], r["stderr_sha256"], r["exit"], r["stdout_bytes"])
        )
    assert all(len(x) == 1 for x in seen.values())
    assert Counter((r["build"], r["command"]) for r in checks) == Counter(
        (label(c), cmd) for c in configs for cmd in seen
    )
    for w in cases:
        (x,) = seen[w["command"]]
        assert int(x[2]) == 0 and int(x[3]) > 0 and x[1] == digest(b"")
    print("Parity:", len(seen), "cases across", len(configs), "configurations")
    builds = rows("build")
    edits = [
        "cold",
        "no-op",
        "comment",
        "body",
        "signature",
        "struct",
        "public API",
        "module",
        "compile-time",
    ]
    for name, records, field, keys, n in [
        ("build", builds, "edit", edits, 3),
        ("runtime", rows("runtime"), "workload", names, 9),
        ("allocations", rows("allocations"), "workload", names, 3),
    ]:
        assert Counter((group(r), int(r["rep"]), r[field]) for r in records) == Counter(
            (c, i, k) for i in range(1, n + 1) for k in keys for c in configs
        )
        for r in records:
            if name == "allocations":
                assert int(r["calls"]) > 0 and int(r["requested_bytes"]) > 0
            else:
                assert int(r["ns"]) > 0 and int(r["rss_KiB"]) > 0
            if name == "build":
                assert int(r["bytes"]) >= int(r["stripped"]) > 0
                assert len(r["sha256"]) == 64
            if name == "runtime":
                w = cases[names.index(r[field])]
                assert int(r["entries"]) == w["entries"] and math.isclose(
                    float(r["entries_s"]), w["entries"] * 1e9 / int(r["ns"])
                )
        print(name, len(records), "measurements, complete and unique")
    assert len(rows("syscalls")) == 5 * len(configs) // 2
    report = Path("report.html").read_text()
    payload = json.loads(
        report.split("const data=", 1)[1].split(";\nconst {B,R,configs", 1)[0]
    )
    for p in results.iterdir():
        if p.suffix in (".csv", ".json"):
            assert payload["files"][p.name] == p.read_text()
    print("All embedded CSV and JSON contents verified")


if __name__ == "__main__":
    evidence()
