import json
import os
import subprocess as sp

from build import command
from common import configs, digest, label, results, root, setup


def capture(cmd):
    return sp.check_output(cmd.split(), text=True, stderr=sp.STDOUT).strip()


setup()
env = {
    k: capture(
        k.replace("+stable", "+" + os.environ.get("RUST_STABLE", "stable"))
        .replace("+nightly", "+" + os.environ.get("RUST_NIGHTLY", "nightly"))
        .replace(
            "--toolchain nightly",
            "--toolchain " + os.environ.get("RUST_NIGHTLY", "nightly"),
        )
    )
    for k in [
        "date -u",
        "uname -a",
        "cat /etc/os-release",
        "lscpu",
        "cat /sys/fs/cgroup/cpu.max",
        "cat /sys/fs/cgroup/memory.max",
        "stat -f -c %T .",
        "blood --version",
        "silk --version --json",
        "rustc +stable -Vv",
        "rustc +nightly -Vv",
        "rustup component list --toolchain nightly --installed",
        "cargo +stable -V",
        "cargo +nightly -V",
        "clang --version",
        "ld --version",
        "strip --version",
        "ldd --version",
        "gcc --version",
        "python3 -V",
        "git --version",
    ]
}
env["affinity"] = sorted(os.sched_getaffinity(0))
env["commands"] = {}
for c in configs:
    cmd, e, _ = command(c)
    env["commands"][label(c)] = dict(
        argv=cmd,
        env={
            k: e[k]
            for k in [
                "XDG_CACHE_HOME",
                "SILK_NO_LLVM_DAEMON",
                "BLOOD_JOBS",
                "BLOOD_CPU",
                "BLOOD_CC",
                "RUSTC",
                "RUSTFLAGS",
                "CARGO_TARGET_DIR",
                "LC_ALL",
                "TZ",
            ]
            if k in e
        },
    )
env["sources"] = {
    str(p.relative_to(root)): digest(p.read_bytes())
    for d in ["blood", "rust", "silk"]
    for p in (root / d).rglob("*")
    if p.is_file()
    and p.suffix in {".rs", ".silk", ".blood", ".lock", ".toml", ""}
    and "target" not in p.parts
    and ".silk-cache" not in p.parts
}
(results / "environment.json").write_text(json.dumps(env, indent=2) + "\n")
