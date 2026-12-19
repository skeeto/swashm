#!/bin/sh
# build.sh: rebuild the tests' .wasm files, which are committed so that
# testing needs no Wasm toolchain
#
# Needs clang with the wasm32 target and a wasi-libc sysroot (Homebrew's
# llvm and wasi-libc by default), and wabt's wat2wasm.
set -e
cd "$(dirname "$0")"
CC="${CC:-/opt/homebrew/opt/llvm/bin/clang}"
SYSROOT="${SYSROOT:-/opt/homebrew/share/wasi-sysroot}"
for c in *.c; do
    "$CC" --target=wasm32-wasip1 --sysroot="$SYSROOT" -O2 -Wall -Wextra \
          -o "${c%.c}.wasm" "$c"
done
for w in *.wat; do
    wat2wasm --debug-names -o "${w%.wat}.wasm" "$w"
done
