"""Assemble the offline report, validating sample and parity coverage."""

import csv
import json
from collections import defaultdict
from pathlib import Path
from statistics import median, stdev

from common import configs, digest, label, results, root


def load(name):
    return list(csv.DictReader((results / (name + ".csv")).open()))


def config(r):
    return (r["language"], r["backend"], r["profile"])


def stats(values):
    ordered = sorted(values)
    return [median(values), ordered[0], ordered[-1], stdev(values)]


def summarize(rows, key, metrics, n):
    groups = defaultdict(list)
    for row in rows:
        groups[config(row), row[key]].append(row)
    out = {}
    for c in configs:
        out[label(c)] = {}
        for k in dict.fromkeys(r[key] for r in rows):
            g = groups[c, k]
            assert sorted(int(x["rep"]) for x in g) == list(range(1, n + 1)), (
                c,
                k,
                len(g),
            )
            out[label(c)][k] = {m: stats([float(x[m]) for x in g]) for m in metrics}
    return out


build = load("build")
runtime = load("runtime")
alloc = load("allocations")
checks = load("checks")
assert all(x["ok"] == "True" for x in checks)
assert len({(x["build"], x["command"]) for x in checks}) == len(checks)
machine = json.loads((results / "environment.json").read_text())
for path, h in machine["sources"].items():
    assert digest(Path(path).read_bytes()) == h, path
workloads = json.loads((results / "workloads.json").read_text())
assert {w["workload"] for w in workloads} == {x["workload"] for x in runtime}
assert (
    len(build) == len(configs) * 9 * 3
    and len(runtime) == len(configs) * len(workloads) * 9
)
assert len(alloc) == len(configs) * len(workloads) * 3
B = summarize(build, "edit", ["ns", "rss_KiB", "bytes", "stripped"], 3)
R = summarize(runtime, "workload", ["ns", "rss_KiB", "entries_s"], 9)
A = summarize(alloc, "workload", ["calls", "requested_bytes"], 3)
for c in R:
    for k in R[c]:
        R[c][k].update(A[c][k])
files = {
    f.name: f.read_text()
    for f in sorted(results.iterdir())
    if f.suffix in (".csv", ".json")
}
data = dict(
    B=B,
    R=R,
    configs=configs,
    workloads=workloads,
    checks=len(checks),
    files=files,
    env=machine,
)
template = Path("bench/report.html").read_text()
payload = json.dumps(data, ensure_ascii=False, separators=(",", ":")).replace(
    "<", r"\u003c"
)
assert template.count("/*DATA*/") == 1
(root / "report.html").write_text(template.replace("/*DATA*/", payload))
