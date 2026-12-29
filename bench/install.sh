#!/usr/bin/env bash
# Optional pinned setup on glibc Linux x86-64. Requires rustup, curl, tar and zstd.
set -euo pipefail
cd "$(dirname "$0")/.."
test "$(uname -sm)" = 'Linux x86_64'
command -v rustup >/dev/null
mkdir -p .tools/{blood,silk,llvm}
cd .tools
fetch() {
  if ! echo "$2  $1" | sha256sum -c - >/dev/null 2>&1; then
    curl --retry 3 -fSL "$3" -o "$1"
  fi
  echo "$2  $1" | sha256sum -c -
}
fetch blood.tar.gz 48d8559540831112ae35d5699db990eec5176566eee8e3ac29505fd34e62c1e6 \
  https://github.com/anomalyco/blood/releases/download/v0.0.26/blood-0.0.26-linux-x86_64.tar.gz
tar -xzf blood.tar.gz -C blood
fetch silk.tar.gz 3d9fdafccf0d6164469144e24847e3817e359d4b6d01f5c2ca9d17ed91187858 \
  https://releases.silklang.org/13290-23af84aff411/silk-linux-x86_64.tar.gz
tar -xzf silk.tar.gz -C silk
fetch llvm.tar.zst d14d3b1a4aa77813d489e79ea27c9dd8f9d560f6be416ece307dffaf8e3a4c0b \
  https://github.com/llvm/llvm-project/releases/download/llvmorg-23.1.8/LLVM-23.1.8-Linux-X64.tar.zst
zstd -dc --long=30 llvm.tar.zst | tar -xf - --strip-components=1 -C llvm
rustup toolchain install 1.101.0 --profile minimal
rustup toolchain install nightly-2026-12-28 --profile minimal -c rustc-codegen-cranelift-preview
cd ..
source bench/env.sh
blood --version
silk --version --json
silk warm
clang --version
rustc +"$RUST_STABLE" -Vv
rustc +"$RUST_NIGHTLY" -Vv
