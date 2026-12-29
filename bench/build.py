import os
import random
import shutil
import subprocess as sp
import sys
from pathlib import Path

from common import configs, digest, label, measure, record, results, run, setup, work


def port_edits(lang):
    rust = lang == "Rust"
    render = "render.rs" if rust else "main.silk"
    scan = "scan.rs" if rust else "main.silk"
    table = "tables.rs" if rust else "tables.silk"
    return [
        (render, "fn indicator", "// Append a file type suffix.\nfn indicator"),
        (
            render,
            '=> "*"' if rust else 'return "*"',
            '=> "+"' if rust else 'return "+"',
        ),
        (
            render,
            "w: usize, n: usize) -> usize",
            "w: usize, n: usize, gap: usize) -> usize",
            "saturating_add(2) / (w + 2)"
            if rust
            else "(min(available, ~0usize - 2) + 2) / (w + 2)",
            "saturating_add(gap) / (w + gap)"
            if rust
            else "(min(available, ~0usize - gap) + gap) / (w + gap)",
            ", w, v.len())" if rust else ", w, v.n)",
            ", w, v.len(), 2)" if rust else ", w, v.n, 2)",
        ),
        (
            scan,
            "marker: bool",
            "spare: bool, pub marker: bool" if rust else "spare: bool, marker: bool",
        ),
        (scan, "fn digit", "pub fn digit"),
        (table, r"zip \nzon", r"zip Z\nzon"),
        (scan, "[0; 4096]", "[0; 4097]")
        if rust
        else (scan, "[4096]u8", "[4097]u8", "&mut a[0], 4096", "&mut a[0], 4097"),
    ]


base = work / "trial"
snap = work / "snapshot"
bins = work / "bin"
bins.mkdir(exist_ok=True)


def edits(lang):
    if lang == "Blood":
        return [
            (
                "src/render.blood",
                "priv fn indicator",
                "// Append a file type suffix.\npriv fn indicator",
            ),
            ("src/render.blood", '=> "*"', '=> "+"'),
            (
                "src/grid.blood",
                "n: u64) -> u64",
                "n: u64,gap: u64) -> u64",
                "add(2)/(w+2)",
                "add(gap)/(w+gap)",
                "w,order.len())",
                "w,order.len(),2)",
            ),
            (
                "src/entry.blood",
                "marker: bool",
                "spare: bool = false\n    marker: bool",
            ),
            ("src/sort.blood", "priv fn digit", "pub fn digit"),
            ("src/icons.blood", "zip \nzon", "zip Z\nzon"),
            ("src/scan.blood", "[u8;4096] = [0;4096]", "[u8;4097] = [0;4097]"),
        ]
    return port_edits(lang)


def command(c):
    l, b, m = c
    opt = "2" if m == "release" else "0"
    env = dict(
        os.environ,
        XDG_CACHE_HOME=str(base / "cache"),
        SILK_NO_LLVM_DAEMON="1",
        BLOOD_JOBS="4",
        BLOOD_CPU="generic",
        BLOOD_CC=shutil.which("clang"),
        LC_ALL="C",
        TZ="UTC",
    )
    out = base / "app"
    if l == "Blood":
        cmd = [
            "blood",
            "build",
            "blsd.main",
            "--release" if opt == "2" else "--dev",
            "--opt",
            opt,
            "--lto",
            "off",
            "-o",
            str(out),
        ]
    elif l == "Silk":
        cmd = [
            "silk",
            "--backend=" + b.lower(),
            "-O" + opt,
            "-fbounds-checks",
            "-L/lib/x86_64-linux-gnu",
            "-l:libc.so.6",
            "--cache-dir",
            str(base / "cache"),
            "-o",
            str(out),
            "main.silk",
        ]
    else:
        rustbin = Path(
            sp.check_output(
                [
                    "rustup",
                    "which",
                    "--toolchain",
                    os.environ.get("RUST_STABLE", "stable")
                    if b == "LLVM"
                    else os.environ.get("RUST_NIGHTLY", "nightly"),
                    "rustc",
                ],
                text=True,
            ).strip()
        ).parent
        env.update(
            RUSTC=str(rustbin / "rustc"),
            RUSTFLAGS="-Zcodegen-backend=cranelift" if b == "Cranelift" else "",
            CARGO_TARGET_DIR=str(base / "cache"),
        )
        cmd = [str(rustbin / "cargo"), "build", "--frozen", "--offline", "-j4"] + (
            ["--release"] if opt == "2" else []
        )
        out = base / "cache" / m / "blsd"
    return cmd, env, out


names = [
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


def trial(c, rep, dest):
    lang = c[0]
    cmd, env, out = command(c)
    for d in base, snap:
        if d.exists():
            shutil.rmtree(d)
    src = base / "src"
    shutil.copytree(
        lang.lower(),
        src,
        ignore=shutil.ignore_patterns("target", ".silk-cache", "*.elfstate"),
    )
    steps = list(range(1, 9))
    random.Random(rep * 17 + configs.index(c)).shuffle(steps)
    for step in [0] + steps:
        if step:
            shutil.rmtree(base)
            shutil.copytree(snap, base, symlinks=True)
            # Reconcile mtime/inode-sensitive manifests after restoring the snapshot.
            measure(cmd, src, env)
            check(out, 0)
        if step >= 2:
            f, *pairs = edits(lang)[step - 2]
            path = src / f
            s = path.read_text()
            for old, new in zip(pairs[::2], pairs[1::2]):
                assert s.count(old) == 1, (old, s.count(old))
                s = s.replace(old, new)
            path.write_text(s)
        metric, err = measure(cmd, src, env)
        if b"ignoring" in err or b"warning:" in err:
            raise RuntimeError(err)
        if step == 0:
            shutil.copytree(base, snap, symlinks=True)
            shutil.copy2(out, bins / label(c))
        # Run an observable probe after every build to reject stale cache hits.
        check(out, step)
        stripped = work / "stripped"
        run("strip", "-o", stripped, out)
        row = dict(
            language=lang,
            backend=c[1],
            profile=c[2],
            rep=rep,
            edit=names[step],
            **metric,
            bytes=out.stat().st_size,
            stripped=stripped.stat().st_size,
            sha256=digest(out.read_bytes()),
        )
        print(
            rep,
            label(c),
            names[step],
            round(metric["ns"] / 1e6, 2),
            metric["rss_KiB"],
            flush=True,
        )
        record(dest, row)


def check(exe, step):
    d = work / "probe"
    d.mkdir(exist_ok=True)
    (d / "x.zip").touch()
    (d / "x.zip").chmod(0o755)

    def output(*args):
        return sp.check_output([exe, "--ignore-config", *args], cwd=d)

    assert output("-F") == (b"x.zip+\n" if step == 3 else b"x.zip*\n")
    assert (
        output("--icon=always") == (("Z" if step == 7 else "") + " x.zip\n").encode()
    )
    assert b"list files" in output("--help")
    assert output("--grid", "-w80") == b"x.zip\n"


if __name__ == "__main__":
    setup()
    selected = [c for c in configs if len(sys.argv) < 2 or sys.argv[1] in label(c)]
    dest = results / ("pilot.csv" if len(sys.argv) > 1 else "build.csv")
    dest.write_text("")
    for rep in range(1, 1 + (1 if len(sys.argv) > 1 else 3)):
        random.Random(830 + rep).shuffle(selected)
        for c in selected:
            trial(c, rep, dest)
