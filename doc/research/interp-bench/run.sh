#!/bin/sh
# Build the benchmark kernels for wasm32 and natively, then time a Wasm engine
# against native code. See ../interpreters.md section 4.14.
#
#   OUT=/some/scratch/dir WASM3=/path/to/wasm3 ./run.sh
#   ENGINE='/path/to/wasm3 --gas-limit 1e12 --func run' ./run.sh
#
# Environment (defaults in brackets):
#   WASM_CC  wasm32 C compiler [wasm32-clang]
#   CC       native C compiler [clang]
#   WASM3    wasm3 binary, used for the default ENGINE [wasm3]
#   ENGINE   command run as: $ENGINE KERNEL.wasm N [$WASM3 --func run]
#   OUT      build directory [a new mktemp -d directory]
#   REPS     repetitions, best CPU time wins [3]
# Times are user+sys CPU seconds of the child, measured by timeit.py (run via uv).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
WASM_CC=${WASM_CC:-wasm32-clang}
CC=${CC:-clang}
WASM3=${WASM3:-wasm3}
ENGINE=${ENGINE:-"$WASM3 --func run"}
OUT=${OUT:-$(mktemp -d)}
REPS=${REPS:-3}
mkdir -p "$OUT"
echo "build dir: $OUT"

timeit() { uv run --no-project python "$here/timeit.py" "$REPS" -- "$@"; }

printf '%-9s %8s %9s %9s %7s\n' kernel n native engine ratio
for kn in fib:35 sieve:30 matmul:20 crc32:400 sha256:1000 mandel:1000 \
          heapsort:20 vm:30000 nbody:3000000 memops:2000000; do
    k=${kn%%:*}
    n=${kn##*:}
    "$WASM_CC" -O2 -nostdlib -Wl,--no-entry -o "$OUT/$k.wasm" "$here/kernels/$k.c"
    "$CC" -O2 -DKERNEL="\"$here/kernels/$k.c\"" -o "$OUT/$k.native" "$here/kernels/native.c"
    tn=$(timeit "$OUT/$k.native" "$n")
    # shellcheck disable=SC2086 # ENGINE is intentionally word-split
    te=$(timeit $ENGINE "$OUT/$k.wasm" "$n")
    printf '%-9s %8s %9s %9s %6.1fx\n' "$k" "$n" "$tn" "$te" \
        "$(echo "$te $tn" | awk '{ print ($2 > 0) ? $1 / $2 : 0 }')"
done
