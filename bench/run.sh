#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
if test -x .tools/silk/bin/silk; then source bench/env.sh; fi
unset CARGO_PROFILE_RELEASE_LTO CARGO_PROFILE_RELEASE_OPT_LEVEL CARGO_INCREMENTAL RUSTC_WRAPPER RUSTC_WORKSPACE_WRAPPER CARGO_ENCODED_RUSTFLAGS
mkdir -p results
# Warm compiler installations with the upstream checks before isolated trials.
(
  cd blood
  blood check
  blood lint
  blood test --release
) 2>&1 | tee results/upstream.log
python3 bench/environment.py
python3 bench/build.py
python3 bench/suite.py
python3 bench/runtime.py
python3 bench/report.py
python3 bench/verify.py
