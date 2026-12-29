import os
import random
import shlex
import shutil
import subprocess as sp

from common import configs, digest, label, record, results, run, work

fixture = work / "fixture"
bins = work / "bin"


def case_env():
    return dict(
        HOME=str(fixture / "home"),
        XDG_CONFIG_HOME=str(fixture / "home"),
        LC_ALL="C",
        TZ="UTC",
        PATH=os.environ["PATH"],
        GIT_CONFIG_NOSYSTEM="1",
    )


def generate():
    if fixture.exists():
        shutil.rmtree(fixture)
    fixture.mkdir()
    for name, n in [("tiny", 20), ("flat", 12000), ("large", 50000), ("styled", 2000)]:
        d = fixture / name
        d.mkdir()
        seq = list(range(n))
        random.Random(120).shuffle(seq)
        for i in seq:
            f = (
                d
                / f"{'ABcd' if i % 2 else 'aBcD'}-{i:06}.{['zip', 'rs', 'c', 'md', 'py', 'txt', 'json'][i % 7]}"
            )
            f.touch()
            if i % 5 == 0:
                os.truncate(f, (i * 1237) % 10000000)
            if i % 37 == 0:
                f.chmod(0o755)
            os.utime(f, (1600000000 + i,) * 2)
    for j in range(64):
        p = fixture / "broad" / f"dir-{j:02}"
        p.mkdir(parents=True)
        for i in range(128):
            (p / f"item-{127 - i}.rs").touch()
    p = fixture / "deep"
    p.mkdir()
    for j in range(60):
        p = p / "more"
        p.mkdir()
        (p / "leaf").touch()
    p = fixture / "edge"
    p.mkdir()
    for name in [
        "A",
        "a",
        "b",
        "z",
        "x2",
        "x02",
        "x10",
        "x2~",
        "dot.",
        ".hidden",
        "z.py",
        "a.C",
        "x.zip",
        "two words",
        'quote"',
        "x\\y",
        "single'",
        "n\nl",
        "t\tb",
        "e\u0301",
        "😊",
        "中",
        "Ø",
        "ø",
        "run",
    ]:
        (p / name).write_text("abc")
    (p / "run").chmod(0o755)
    (p / "sub").mkdir()
    (p / "sub" / "foo.txt").touch()
    (p / "dirlink").symlink_to("sub")
    (p / "dangling").symlink_to("gone")
    (p / "link").symlink_to("a")
    (p / ".gitignore").write_text("*.zip\nx*\n!x2\n")
    os.mkfifo(p / "fifo")
    os.link(p / "A", p / "hardlink")
    try:
        os.setxattr(p / "a", "user.test", b"1")
    except OSError:
        pass
    for f in p.iterdir():
        os.utime(f, ns=(1600000000123456789,) * 2, follow_symlinks=False)
    p = fixture / "repo"
    run("git", "init", "-q", p)
    (p / "abc").touch()
    (p / "dir").mkdir()
    (p / "dir" / "new").touch()
    (fixture / "opts.yaml").write_text(
        "sorting:\n  column: extension\n  reverse: true\nblocks: [size, name]\nsize: bytes\n"
    )
    (fixture / "loop").mkdir()
    (fixture / "loop" / "back").symlink_to(".")


workloads = [
    ("Startup", 20, "tiny"),
    ("Names", 12000, "flat"),
    ("Large names", 50000, "large"),
    ("Unsorted", 50002, "-f large"),
    ("Version", 12000, "-v flat"),
    ("Grid", 12000, "--grid -w 120 flat"),
    ("Long", 12002, "-la flat"),
    ("Size sort", 12000, "-S flat"),
    ("JSON", 12000, "--json flat"),
    ("Styled", 2000, "--color always --icon always -l styled"),
    ("Recursive", 8256, "-R broad"),
    ("Tree", 8257, "--tree broad"),
    ("Deep", 121, "--tree deep"),
]
extra = [
    "-l --icon always --color always edge",
    "--help",
    "--version",
    "--generate-config",
    "--bad",
    "-Rd edge",
    "--sort bad edge",
    "missing",
    "edge/a edge/b",
    "tiny edge/sub",
    "-H edge/dirlink",
    "-L --tree loop",
    "--tree -d edge",
    "--tree --depth 1 --max-shown 3 edge",
    "--tree --tree-filter *.txt edge",
    "--gitignore edge",
    "--git -l repo",
    "--config-file opts.yaml -l edge",
    "-ld --total-size edge",
    "--grid -w 91 --blocks name,size edge",
    "--color always --icon always --icon-theme unicode --grid -w 100 edge",
    "--blocks permission,links,user,group,size,date,inode,name edge",
    "--blocks git,name repo",
    "--hyperlink always edge",
    "--json edge/a",
    "--json -R edge",
    "--json -a edge",
    "--tree -l edge",
    "-laR edge",
    "--tree edge/sub",
    "-a --group-dirs first edge",
    "-al --date iso edge",
    "--date +%F -l edge",
    "-al --date relative edge",
    "-al --ftime btime edge",
    "--blocks allocated_size,size_value,name --size iec edge",
    "--permission attributes -l edge",
    "--permission octal -l edge",
    "--size si -l edge",
    "-l --header --color=always edge",
    "-a -I x* edge",
    "--sort Name edge",
    "--sort Extension edge",
    "--sort extension edge",
    "--sort time edge",
    "--sort size edge",
    "-v edge",
    "-f edge",
    "--icon always edge",
    "--color always edge",
    "--file-type edge",
    "-p edge",
    "-F edge",
    "-nlisZ edge",
    "-l --classic edge",
    "-l --no-symlink edge",
    "-al --no-xattr edge",
    "-a edge",
    "-A edge",
    "edge",
]


def check(selected, output=None):
    ref = bins / "Blood-LLVM-release"
    failures = []
    if output:
        output.write_text("")
    for cmd in extra + [w[2] for w in workloads]:
        env = case_env()
        if cmd == extra[0]:
            env["HOME"] = str(fixture / "custom")

        def observe(exe):
            p = sp.run(
                [exe, *shlex.split(cmd)],
                cwd=fixture,
                env=env,
                capture_output=True,
                timeout=30,
            )
            return p.returncode, p.stdout, p.stderr

        expected = observe(ref)
        for c in selected:
            actual = observe(bins / label(c))
            ok = expected == actual
            if output:
                record(
                    output,
                    dict(
                        build=label(c),
                        command=cmd,
                        ok=ok,
                        exit=actual[0],
                        stdout_bytes=len(actual[1]),
                        stdout_sha256=digest(actual[1]),
                        stderr_sha256=digest(actual[2]),
                    ),
                )
            if not ok:
                failures.append((label(c), cmd))
                print(
                    label(c),
                    cmd,
                    expected[0],
                    actual[0],
                    expected[2][:100],
                    actual[2][:100],
                    flush=True,
                )
                if expected[1] != actual[1]:
                    i = next(
                        (
                            i
                            for i, (a, b) in enumerate(zip(expected[1], actual[1]))
                            if a != b
                        ),
                        min(len(expected[1]), len(actual[1])),
                    )
                    print(
                        "at",
                        i,
                        expected[1][max(0, i - 20) : i + 60],
                        actual[1][max(0, i - 20) : i + 60],
                        flush=True,
                    )
    print(len(failures), "failures", flush=True)
    if failures:
        raise ValueError(failures)


if __name__ == "__main__":
    generate()
    check(configs, results / "checks.csv")
