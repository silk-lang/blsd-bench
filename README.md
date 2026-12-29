# blsd across Blood, Silk and Rust

Open [report.html](report.html) directly in a browser with JavaScript enabled. The report works offline and embeds all CSV and JSON files in [results](results). Switch profiles, backends, metrics and workloads using the controls.

## Downloads

- [Source, benchmark scripts, raw results and offline HTML report](downloads/blsd-study.zip)
- [All 12 tested Linux x86-64 executables and their checksums](downloads/blsd-linux-x86_64.zip)
- [SHA-256 checksums for both archives](downloads/SHA256SUMS)

The archives preserve the original benchmark snapshot at commit `789166f`. To view the interactive report, extract the study archive and open `blsd-study/report.html` in your browser.

## Contents

- [blood](blood) contains the original source, manifest and both upstream license files from [stolinski/blsd at 74ac3e258143ca48e1bbe8d625f668f3d75c143d](https://github.com/stolinski/blsd/tree/74ac3e258143ca48e1bbe8d625f668f3d75c143d).
- [silk/main.silk](silk/main.silk) implements the CLI, configuration, reader, ordering, renderer and traversal. [silk/tables.silk](silk/tables.silk) holds immutable tables.
- [rust](rust) is a dependency-free Cargo binary. Its CLI, scan and render modules share the same division of responsibilities. Both ports use the Linux x86-64 glibc ABI for directory and account access. The small C programs in [bench](bench) only measure executions.
- [bench/build.py](bench/build.py) specifies every edit and compiler command. [bench/suite.py](bench/suite.py) builds fixtures and compares output. [bench/runtime.py](bench/runtime.py) measures elapsed time, RSS and throughput, profiles allocations separately and audits system calls. [bench/report.py](bench/report.py) generates the HTML.
- [results/environment.json](results/environment.json) records versions, source digests, command arguments, relevant environment variables and host details. [results/channels.json](results/channels.json) records the release channels observed when the compilers were selected. The pins preserve this experiment as those channels move. The release manifests were rechecked at 00:19 UTC on 29 December 2026. The measured toolchains still matched the latest stable and nightly channels identified in [channels.json](results/channels.json).

## Rebuild the report from saved samples

Run from the repository root with Python 3.11 or later. No compiler, network access or third-party Python packages are needed.

~~~sh
python3 bench/report.py
python3 bench/verify.py
~~~

The optional UI smoke test needs Python Playwright and Chromium. Run it with `python3 bench/ui_test.py`.

## Repeat the experiment

Use a fresh copy to retain the supplied evidence. The full run overwrites measurements and the report. Use Linux x86-64 glibc with at least four available CPUs, a filesystem supporting symlinks, hard links and FIFOs, and room for 75,000 directory entries. This run used Debian 13 with a four-core quota and 16 GiB of RAM. The installer needs about 15 GiB free for toolchains and archives. Blood requires an x86-64-v3 capable host even though generated code requests a generic CPU.

Have Python 3.11+, GCC, libc development headers, binutils, Git, strace, Bash, tar, zstd, curl, sha256sum and rustup on PATH. Allow strace for your own children. Installation downloads pinned public toolchains, verifies archive hashes and installs both Rust revisions using rustup. It does not change your default Rust toolchain. If matching tools are already on PATH, skip installation and set RUST_STABLE and RUST_NIGHTLY to your rustup names. These default to stable and nightly.

~~~sh
bash bench/install.sh
bash bench/run.sh
~~~

The experiment runs serially and can take many minutes. Avoid other heavy work. No privileged cache flush or governor changes are attempted. Use an ordinary user and a fresh Cargo configuration. The harness creates .work with disposable inputs, snapshots, binaries and helper programs. Keep unrelated files out of that directory. To run stages separately after installation, source bench/env.sh, then follow bench/run.sh in order. Runtime depends on the final build outputs and passing parity checks. Run from a real path with no symlinks in the Blood package.

## Run a port directly

From the project root after installation, build the release versions as follows. The benchmark redirects caches to trial-specific directories. These manual commands use your current caches.

~~~sh
source bench/env.sh
mkdir -p .work
(cd blood && BLOOD_CPU=generic BLOOD_JOBS=4 BLOOD_CC="$(command -v clang)" blood build blsd.main --release --opt 2 --lto off -o ../.work/blsd-blood)
SILK_NO_LLVM_DAEMON=1 silk --backend=direct -O2 -fbounds-checks -L/lib/x86_64-linux-gnu -l:libc.so.6 -o .work/blsd-silk silk/main.silk
cargo +"$RUST_STABLE" build --manifest-path rust/Cargo.toml --release --frozen --offline -j4
.work/blsd-blood -la blood
.work/blsd-silk -la blood
rust/target/release/blsd -la blood
~~~

Switch Silk to `--backend=llvm` to use LLVM. In a separate Cargo target directory run `RUSTFLAGS=-Zcodegen-backend=cranelift cargo +"$RUST_NIGHTLY" build --manifest-path rust/Cargo.toml --release --frozen --offline -j4` for Cranelift. The nightly LLVM control uses the same toolchain without that RUSTFLAGS setting.

## Review record and limitations

One author performed three review passes, each using a different check. The report includes their findings.

1. Compare data flow and externally visible behavior. Both ports use lazy stat collection, a flat filename arena with per-row offsets, separate metadata columns, indirect sorting, cached account lookups, field-width passes, explicit traversal frames, bounded retention and buffered output. The release Blood binary is the oracle. Paths with control characters, a loop, symlinks, a FIFO, hard links, xattrs where supported, a Git repository and configuration files exercise behavior outside the timed suite.
2. Check optimization settings, target CPUs and installed backends. Compare Blood and Silk with stable Rust for common LLVM. Use matching nightly Rust builds for the LLVM versus Cranelift pair. Native profiles keep different safety semantics. Rust retains safe indexing, Blood checks arithmetic overflow even in release, and Silk is passed -fbounds-checks but uses raw pointers at the FFI and storage boundaries. Blood uses an installed standard library store, Rust links prebuilt standard library code, and Silk uses explicit libc bindings. Emitted and offline stripped sizes are reported separately.
3. Audit sampling, invalidation and measurement overhead. A snapshot alone caused Blood to redo work on unchanged files. Every restored baseline therefore gets an untimed rebuild and output probe. Each edit starts independently. The final cold build for each configuration is verified against the runtime binary digest. A native meter isolates the parent RSS. Standalone interposition passes report successful libc allocation calls and cumulative bytes requested. They cannot capture all allocator internals. Timing excludes probes, tracing, instrumentation and data generation.

The fixed symlink-buffer edit changes an array length known at compile time. Public visibility changes are measured without an external consumer. A cold build clears local project artifacts but retains the operating-system file cache and installed compiler state. Release means the O2 profile with LTO off, including Rust incremental compilation. No-op times include driver startup. These are end-to-end project results.

The ports are Linux-focused and have known gaps. The YAML readers support common nested keys, lists and themes, with less complete escaping, inline mappings, diagnostics and prefix rules. Git and ignore handling differ for nested repositories, inherited excludes and advanced patterns. Silk uses a sparse ordered target list and simple status lookups. Rust uses hash maps. Some invalid argument encodings, date flags, UTF-8 errors, time-zone and file-race paths differ. The tests cover piped output and forced styling, without interactive PTY timing. Cache hits, loader mappings, account databases, filesystem layout and scheduling vary by host. Runtime command hashes can differ across machines because inode numbers, owners, paths and times are real. Each run compares all builds on the exact same fixtures.

## Data format

Wall times use nanoseconds, user and system CPU times use microseconds, RSS uses KiB and executable sizes use bytes. Throughput is emitted entries per second. Allocation data is a separate three-pass sample. Raw files contain individual observations without outlier removal. The HTML shows medians, ranges, sample standard deviations and relative ratios.

## Attribution

Both ports adapt the upstream blsd code and tables under Apache-2.0. The icon mappings derive from lsd-rs/lsd at 84aee40. See [LICENSE](blood/LICENSE) and [LICENSE-lsd](blood/LICENSE-lsd). The added ports and benchmark tooling are also provided under Apache-2.0.
