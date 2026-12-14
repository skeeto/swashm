#!/bin/sh
# pack.sh: the matrix tarball, one file for every host (§9.6)
#
#   tools/remote/pack.sh [-r REV | -w] [-s SPEC2DIR] [-t SPEC3DIR] OUT.tgz
#
# Makes one gzipped tarball holding:
#   swashm/      git archive of REV (default HEAD); with -w, of the
#                working tree's tracked files instead (git stash create,
#                which touches neither the stash list nor the tree)
#   json/spec2/  SPEC2DIR's .wast files converted with the 2.0 flags
#   json/spec3/  SPEC3DIR's, with the 3.0 flags, gc/ left out
#                (SWASHM_SPEC_EXCLUDE's default), and the files
#                SWASHM_WASM_TOOLS_FILES names by wasm-tools json-from-wast
#                instead (M9, §9.2); a file a converter refuses is a skip
#                stub, as in any build
#   json/wast/   the archive's tests/wast scripts, converted likewise
#                (types/ and eh/ by wasm-tools)
#   remote/      this directory's scripts, as checked out (not REV's)
#   STAMP        the commit, its date, the time packed and both
#                converters' versions
# The conversion is tests/CMakeLists.txt's own (swashm-spec2-json,
# swashm-spec3-json and swashm-wast-json targets in a build of the
# archived tree), so the hosts without wast2json or wasm-tools (the
# Windows hosts) run exactly the JSON a Unix build would make (§9.2,
# TE §6.5). Every host gets the same JSON, so the digests (G-det)
# compare like with like.
#
# SPEC2DIR defaults to $SWASHM_SPEC2_DIR, else the main checkout's
# ref/spec-2.0/test/core, and SPEC3DIR to $SWASHM_SPEC3_DIR, else
# ref/spec-3.0/test/core. Scratch work goes in OUT.tgz's directory,
# under pack/.
#
# This is free and unencumbered software released into the public domain.
set -e

REV=HEAD
WORKTREE=0
SPEC2=${SWASHM_SPEC2_DIR-}
SPEC3=${SWASHM_SPEC3_DIR-}
USAGE="usage: pack.sh [-r REV | -w] [-s SPEC2DIR] [-t SPEC3DIR] OUT.tgz"
while getopts r:ws:t: opt; do
    case $opt in
    r) REV=$OPTARG ;;
    w) WORKTREE=1 ;;
    s) SPEC2=$OPTARG ;;
    t) SPEC3=$OPTARG ;;
    *) echo "$USAGE" >&2
       exit 2 ;;
    esac
done
shift $((OPTIND - 1))
if [ $# -ne 1 ]; then
    echo "$USAGE" >&2
    exit 2
fi

HERE=$(cd "$(dirname "$0")" && pwd)
TOP=$(git -C "$HERE" rev-parse --show-toplevel)
OUT=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
common=$(cd "$TOP" && cd "$(git rev-parse --git-common-dir)" && pwd)
if [ -z "$SPEC2" ]; then
    SPEC2=$(dirname "$common")/ref/spec-2.0/test/core
fi
if [ -z "$SPEC3" ]; then
    SPEC3=$(dirname "$common")/ref/spec-3.0/test/core
fi
if [ ! -d "$SPEC2" ]; then
    echo "pack.sh: no spec2 tree at $SPEC2 (set -s or SWASHM_SPEC2_DIR)" >&2
    exit 1
fi
if [ ! -d "$SPEC3" ]; then
    echo "pack.sh: no spec3 tree at $SPEC3 (set -t or SWASHM_SPEC3_DIR)" >&2
    exit 1
fi

W2J=$(command -v wast2json || true)
if [ -z "$W2J" ] && [ -x /opt/homebrew/opt/wabt/bin/wast2json ]; then
    W2J=/opt/homebrew/opt/wabt/bin/wast2json
fi
if [ -z "$W2J" ]; then
    echo "pack.sh: wast2json not found" >&2
    exit 1
fi
WT=$(command -v wasm-tools || true)
if [ -z "$WT" ] && [ -x /opt/homebrew/bin/wasm-tools ]; then
    WT=/opt/homebrew/bin/wasm-tools
fi
if [ -z "$WT" ]; then
    echo "pack.sh: wasm-tools not found" >&2
    exit 1
fi

DIRTY=
if [ $WORKTREE -eq 1 ]; then
    DIRTY=$(git -C "$TOP" stash create)
    if [ -n "$DIRTY" ]; then
        REV=$DIRTY
    fi
fi
COMMIT=$(git -C "$TOP" rev-parse "$REV^{commit}")

P=$(dirname "$OUT")/pack
S=$P/stage
rm -rf "$S"
mkdir -p "$S/json" "$S/remote"
git -C "$TOP" archive --format=tar --prefix=swashm/ "$COMMIT" |
    tar -xf - -C "$S"
cp "$HERE"/*.sh "$S/remote/"
{
    echo "commit $COMMIT"
    git -C "$TOP" log -1 --format='date %cI%nsubject %s' "$COMMIT"
    if [ -n "$DIRTY" ]; then
        echo "worktree $(git -C "$TOP" rev-parse HEAD) plus tracked changes"
    fi
    echo "packed $(date -u '+%Y-%m-%dT%H:%M:%SZ')"
    echo "spec2 $SPEC2"
    echo "spec3 $SPEC3"
    echo "wast2json $("$W2J" --version)"
    echo "$("$WT" --version)"
} > "$S/STAMP"

# Convert with the archived tree's own CMake rules. The build directory
# persists, so a repeated pack of the same spec tree converts nothing;
# tests/wast, which changes with REV, is always converted afresh.
B=$P/build
rm -rf "$B/tests/wast"
cmake -G Ninja -S "$S/swashm" -B "$B" -DCMAKE_BUILD_TYPE=Release \
      -DSWASHM_SPEC2_DIR="$SPEC2" -DSWASHM_SPEC3_DIR="$SPEC3" \
      -DSWASHM_SPEC3_JSON_DIR= -DSWASHM_SPEC_EXCLUDE='^gc/' \
      -DSWASHM_WAST2JSON="$W2J" -DSWASHM_WASM_TOOLS="$WT" \
      > "$P/conf.log" 2>&1 ||
    { echo "pack.sh: cmake failed, see $P/conf.log" >&2; exit 1; }
ninja -C "$B" swashm-spec2-json swashm-spec3-json swashm-wast-json \
      > "$P/convert.log" 2>&1 ||
    { echo "pack.sh: conversion failed, see $P/convert.log" >&2; exit 1; }
cp -R "$B/tests/spec2" "$S/json/spec2"
cp -R "$B/tests/spec3" "$S/json/spec3"
cp -R "$B/tests/wast" "$S/json/wast"
# Stubs mean a file a converter refused: every host would skip it
if grep -l swashm_skip "$S"/json/spec2/*.json 2>/dev/null; then
    echo "pack.sh: warning: spec2 files above are skip stubs" >&2
fi
# spec3 has some by design (tests/CMakeLists.txt): count them
n=$(find "$S/json/spec3" -name '*.json' | wc -l | tr -d ' ')
nstub=$(find "$S/json/spec3" -name '*.json' -exec grep -l swashm_skip {} + |
        wc -l | tr -d ' ')
echo "spec3 json $n files, $nstub skip stubs" >> "$S/STAMP"
echo "pack.sh: spec3: $n files, $nstub of them skip stubs"

# No AppleDouble files (._X) or extended attributes from macOS tar
COPYFILE_DISABLE=1 tar --no-xattrs --no-acls --no-fflags --no-mac-metadata \
    -czf "$OUT.tmp" -C "$S" swashm json remote STAMP
mv "$OUT.tmp" "$OUT"
rm -rf "$S"
echo "pack.sh: $OUT ($(wc -c < "$OUT" | tr -d ' ') bytes), $COMMIT"
