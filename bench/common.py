import csv
import hashlib
import os
import subprocess as sp
from pathlib import Path

root = Path(__file__).resolve().parents[1]
os.chdir(root)
work = root / ".work"
work.mkdir(exist_ok=True)
results = root / "results"
results.mkdir(exist_ok=True)


def run(*args, **kw):
    return sp.run(args, check=True, **kw)


def setup():
    run("gcc", "-O2", "bench/meter.c", "-o", work / "meter")
    run("gcc", "-O2", "-shared", "-fPIC", "bench/count.c", "-o", work / "count.so")
    os.sched_setaffinity(0, sorted(os.sched_getaffinity(0))[:4])


def measure(cmd, cwd, env):
    m = work / "time"
    p = sp.run(
        [work / "meter", *cmd],
        env=dict(env, METER_FILE=str(m)),
        cwd=cwd,
        stdout=sp.DEVNULL,
        stderr=sp.PIPE,
    )
    if p.returncode:
        raise RuntimeError((cmd, p.returncode, p.stderr.decode(errors="replace")))
    ns, rss, user, sys_us = map(int, m.read_text().split())
    return dict(ns=ns, rss_KiB=rss, user_us=user, system_us=sys_us), p.stderr


def record(file, row):
    with file.open("a") as f:
        w = csv.DictWriter(f, row.keys())
        if not f.tell():
            w.writeheader()
        w.writerow(row)


configs = [
    (l, b, m)
    for l, b in [
        ("Blood", "LLVM"),
        ("Silk", "LLVM"),
        ("Silk", "Direct"),
        ("Rust", "LLVM"),
        ("Rust", "LLVM-nightly"),
        ("Rust", "Cranelift"),
    ]
    for m in ["debug", "release"]
]


def label(c):
    return "-".join(c)


def digest(buf):
    return hashlib.sha256(buf).hexdigest()
