import csv
import json
import os
import random
import re
import shlex
import subprocess as sp

from common import configs, digest, label, measure, record, results, run, setup, work
from suite import bins, case_env, extra, fixture, workloads


def audit():
    # Trace a compact but mixed fixture outside all timed runs.
    dst = results / "syscalls.csv"
    dst.write_text("")
    for c in configs:
        if c[2] != "release":
            continue
        for cmd in [
            "edge",
            "-la edge",
            "--json edge",
            "--tree edge",
            "--color always --icon always edge",
        ]:
            log = work / "syscalls"
            calls = [
                "getdents64",
                "statx",
                "newfstatat",
                "readlinkat",
                "llistxattr",
                "listxattr",
                "write",
            ]
            run(
                "strace",
                "-qq",
                "-o",
                log,
                "-e",
                "trace=" + ",".join(calls),
                bins / label(c),
                *shlex.split(cmd),
                env=case_env(),
                cwd=fixture,
                stdout=sp.DEVNULL,
            )
            lines = log.read_text(errors="replace").splitlines()
            counts = {k: sum(l.startswith(k + "(") for l in lines) for k in calls}
            record(dst, dict(build=label(c), command=cmd, **counts))


def main():
    setup()
    rows = list(csv.DictReader((results / "checks.csv").open()))
    assert len(rows) == len(configs) * (len(workloads) + len(extra)) and all(
        r["ok"] == "True" for r in rows
    )
    binary = {
        r["language"] + "-" + r["backend"] + "-" + r["profile"]: r["sha256"]
        for r in csv.DictReader((results / "build.csv").open())
        if r["edit"] == "cold"
    }
    for c in configs:
        assert digest((bins / label(c)).read_bytes()) == binary[label(c)]
    # One guest CPU for every CLI. Disable user configuration and fix locale/time zone.
    os.sched_setaffinity(0, [max(os.sched_getaffinity(0))])
    env = case_env()
    data = results / "runtime.csv"
    alloc = results / "allocations.csv"
    for p in data, alloc:
        p.write_text("")
    (results / "workloads.json").write_text(
        json.dumps(
            [dict(workload=k, entries=n, command=cmd) for k, n, cmd in workloads],
            indent=2,
        )
        + "\n"
    )
    rng = random.Random(7751)
    cases = workloads.copy()
    order = configs.copy()
    for rep in range(10):
        rng.shuffle(cases)
        for name, n, cmd in cases:
            rng.shuffle(order)
            for c in order:
                args = [bins / label(c), *shlex.split(cmd)]
                metric, err = measure(args, fixture, env)
                assert not err, err
                if rep:
                    record(
                        data,
                        dict(
                            language=c[0],
                            backend=c[1],
                            profile=c[2],
                            rep=rep,
                            workload=name,
                            entries=n,
                            **metric,
                            entries_s=n * 1e9 / metric["ns"],
                        ),
                    )
        print("completed runtime pass", rep, flush=True)
    for rep in range(1, 4):
        rng.shuffle(cases)
        for name, n, cmd in cases:
            rng.shuffle(order)
            for c in order:
                args = [bins / label(c), *shlex.split(cmd)]
                _, err = measure(
                    args, fixture, dict(env, COUNT_LIB=str(work / "count.so"))
                )
                match = re.fullmatch(rb"alloc (\d+) (\d+)\n", err)
                assert match, (args, err)
                record(
                    alloc,
                    dict(
                        language=c[0],
                        backend=c[1],
                        profile=c[2],
                        rep=rep,
                        workload=name,
                        calls=int(match[1]),
                        requested_bytes=int(match[2]),
                    ),
                )
        print("completed allocation pass", rep, flush=True)
    audit()


if __name__ == "__main__":
    main()
