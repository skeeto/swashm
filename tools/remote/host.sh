#!/bin/sh
# host.sh: build and test one host of the matrix (§9.6)
#
#   sh remote/host.sh [-j JOBS] [-b BUILDS] [-e COMMANDS] [-d DIGEST] PROFILE
#
# Runs inside an unpacked matrix tarball (pack.sh), from its top
# directory W, which holds swashm/ (git archive), json/spec2 and
# json/wast (pre-converted, §9.2), remote/ (these scripts) and STAMP.
# matrix.sh starts it detached on each host and polls for W/DONE. Any
# POSIX sh with "local" works: macOS, dash, bash, and w64devkit's
# busybox ash.
#
# PROFILE names the host and its toolchains:
#   mac      clang 23 and GCC 16 from Homebrew, CMake and Ninja
#   ubuntu   the system gcc and clang
#   win      w64devkit GCC 16 (the Windows 11 ARM64 VM: x86-64 code
#            under emulation)
#   biron    w64devkit GCC 16 (Windows 11 x86-64)
#   rat      powerpc-linux-gnu-gcc, static, run by qemu-ppc
#   xp       w64devkit GCC 16 (i686, Windows XP), no CMake: compiles
#            unit, api, api-plain and the two runners directly, with
#            the flags of CMakeLists.txt and tests/CMakeLists.txt
#   stub     selftest.sh's: $SWR_STUB (an absolute path) stands in for
#            both runners, and only spec2, digest and modes run
#
# Options:
#   -j JOBS      parallel jobs for ninja and ctest (default: CPU count)
#   -b BUILDS    build types, "Debug Release" by default
#   -e COMMANDS  each spec2 run must pass exactly COMMANDS commands
#                (--expect-commands and --expect-passed); empty: no check
#   -d DIGEST    the digest step's runner arguments (see DIGEST below)
#
# For each configuration (compiler and build type) the steps are:
#   conf, build  CMake and Ninja; build counts "warning:" lines
#   ctest        every CTest, with the JSON trees for the spec suites
#   spec2        swashm-spectest over all of json/spec2, one process
#   plain        the same, swashm-spectest-test --plain
#   digest       the runner with DIGEST over the same files
# xp replaces conf, build and ctest with build, unit, api, api-plain
# and selftest, and adds modes (xpmodes).
#
# DIGEST is the one place that says how a digest is made: the runner is
# run as "swashm-spectest $DIGEST FILES" and the digest is the SHA-256
# of everything it prints. The default is §9.2's --digest; "none" skips
# the step, and any other runner arguments may stand in (-v, say). A
# runner exit status of 77 means every file was unrunnable, which
# fails the step like any other nonzero status. The output is kept,
# gzipped, so mismatches can be diffed.
#
# The first thing host.sh does is write its own PID to ./pid, the
# PID that matrix.sh polls and stop.sh kills. Results go to W/results:
# summary.tsv (one line per step: host, configuration, step, status
# ok|FAIL|skip, seconds, detail), env.txt, progress, and per
# configuration and step a log. W/DONE, holding the total seconds, is
# written last.
#
# This is free and unencumbered software released into the public domain.

echo $$ > pid

JOBS=
BUILDS="Debug Release"
EXPECT=
DIGEST=--digest
while getopts j:b:e:d: opt; do
    case $opt in
    j) JOBS=$OPTARG ;;
    b) BUILDS=$OPTARG ;;
    e) EXPECT=$OPTARG ;;
    d) DIGEST=$OPTARG ;;
    *) echo "usage: host.sh [-j N] [-b BUILDS] [-e N] [-d DIGEST] PROFILE" >&2
       exit 2 ;;
    esac
done
shift $((OPTIND - 1))
PROFILE=$1
if [ -z "$PROFILE" ]; then
    echo "host.sh: no profile" >&2
    exit 2
fi

W=$(pwd)
R=$W/results
rm -rf "$R" "$W/results.tgz" "$W/DONE"
mkdir -p "$R"
LC_ALL=C
export LC_ALL

if [ -z "$JOBS" ]; then
    JOBS=$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null ||
           echo "${NUMBER_OF_PROCESSORS:-2}")
fi

now() { date +%s; }

# progress MESSAGE: one line for matrix.sh's poll
progress() {
    echo "$(date '+%H:%M:%S') $PROFILE $*" >> "$R/progress"
}

# record CONFIG STEP STATUS START DETAIL
record() {
    printf '%s\t%s\t%s\t%s\t%s\t%s\n' "$PROFILE" "$1" "$2" "$3" \
           "$(( $(now) - $4 ))" "$5" >> "$R/summary.tsv"
    progress "$1 $2 $3 $5"
}

sha() {
    if command -v sha256sum >/dev/null 2>&1; then
        sha256sum | cut -d' ' -f1
    elif command -v shasum >/dev/null 2>&1; then
        shasum -a 256 | cut -d' ' -f1
    else
        openssl dgst -sha256 | sed 's/.* //'
    fi
}

# The spec2 files, in one order on every host: the order is part of the
# runner's output, and so of the digest. A dotfile is never a test.
(cd "$W/json" && find spec2 -name '*.json' ! -name '.*' | sort) \
    > "$W/files.txt"
NFILES=$(wc -l < "$W/files.txt" | tr -d ' ')
SPECARGS=
if [ -n "$EXPECT" ]; then
    SPECARGS="--expect-commands $EXPECT --expect-passed $EXPECT"
fi

# spec CONFIG STEP RUNNER ARGS...: one runner over every spec2 file
spec() {
    local cfg=$1 step=$2 runner=$3 t log rc total
    shift 3
    t=$(now)
    log=$R/$cfg.$step.log
    (cd "$W/json" && "$runner" "$@" $(cat "$W/files.txt")) > "$log" 2>&1
    rc=$?
    n='\([0-9]*\)'
    total=$(grep '^total:' "$log" | head -1 |
            sed "s/.* failed $n swaps $n .* commands $n passed $n.*/\
failed=\\1 swaps=\\2 commands=\\3 passed=\\4/")
    # Keep the failures and the totals, not 150 summary lines
    grep -v ': summary: ' "$log" > "$log.tmp" && mv "$log.tmp" "$log"
    if [ $rc -eq 0 ] && [ -n "$total" ]; then
        record "$cfg" "$step" ok "$t" "$total"
    else
        record "$cfg" "$step" FAIL "$t" "rc=$rc $total"
    fi
}

# digest CONFIG RUNNER: the G-det digest (DIGEST above)
digest() {
    local cfg=$1 runner=$2 t out rc d lines
    t=$(now)
    if [ "$DIGEST" = none ]; then
        record "$cfg" digest skip "$t" "DIGEST=none"
        return
    fi
    out=$R/$cfg.digest.out
    (cd "$W/json" && "$runner" $DIGEST $(cat "$W/files.txt")) > "$out" 2>&1
    rc=$?
    d=$(sha < "$out")
    lines=$(wc -l < "$out" | tr -d ' ')
    gzip -9 -f "$out"
    if [ $rc -eq 77 ]; then
        record "$cfg" digest FAIL "$t" "rc=77 (every file unrunnable) $d"
    elif [ $rc -ne 0 ]; then
        record "$cfg" digest FAIL "$t" "rc=$rc $d"
    else
        record "$cfg" digest ok "$t" "$d lines=$lines args=$DIGEST"
    fi
}

# ctest CONFIG BUILDDIR
runctest() {
    local cfg=$1 b=$2 t log rc line failed
    t=$(now)
    log=$R/$cfg.ctest.log
    (cd "$b" && ctest -j "$JOBS" --output-on-failure) > "$log" 2>&1
    rc=$?
    line=$(grep -E 'tests passed' "$log" | tail -1)
    if [ $rc -eq 0 ]; then
        record "$cfg" ctest ok "$t" "$line"
    else
        failed=$(grep -E '^[[:space:]]*[0-9]+ - .*\([A-Z]' "$log" |
                 sed 's/^[[:space:]]*[0-9]* - //; s/ (.*//' | head -20 |
                 tr '\n' ' ')
        record "$cfg" ctest FAIL "$t" "rc=$rc $line: $failed"
    fi
}

# cmakeconfig NAME BUILDTYPE CMAKEARGS...: conf, build, ctest, spec2,
# plain and digest in build/NAME-BUILDTYPE
cmakeconfig() {
    local cfg=$1-$2 bt=$2 b t rc nw
    shift 2
    b=$W/build/$cfg
    rm -rf "$b"
    t=$(now)
    cmake -G Ninja -S "$W/swashm" -B "$b" -DCMAKE_BUILD_TYPE="$bt" \
          -DSWASHM_SPEC2_JSON_DIR="$W/json/spec2" \
          -DSWASHM_WAST_JSON_DIR="$W/json/wast" \
          "$@" > "$R/$cfg.conf.log" 2>&1
    rc=$?
    if [ $rc -ne 0 ]; then
        record "$cfg" conf FAIL "$t" "rc=$rc"
        return
    fi
    record "$cfg" conf ok "$t" ""
    t=$(now)
    ninja -C "$b" -j "$JOBS" > "$R/$cfg.build.log" 2>&1
    rc=$?
    nw=$(grep -c 'warning:' "$R/$cfg.build.log")
    if [ $rc -eq 0 ] && [ "$nw" -eq 0 ]; then
        record "$cfg" build ok "$t" "warnings=0"
    else
        record "$cfg" build FAIL "$t" "rc=$rc warnings=$nw"
        [ $rc -ne 0 ] && return
    fi
    runctest "$cfg" "$b"
    spec "$cfg" spec2 "$b/tests/swashm-spectest" $SPECARGS
    spec "$cfg" plain "$b/tests/swashm-spectest-test" --plain $SPECARGS
    digest "$cfg" "$b/tests/swashm-spectest"
}

# xpmodes CONFIG DIR: what CTest's spec2-digest tests check elsewhere
# (tests/CMakeLists.txt, G-modes): --strict-text --strict-swaps, and
# the runner's total digest the same under --plain, --chunk 1, 7 and
# 1000, --reenter, --alloc and --reenter --chunk 7, and --canon's under
# --canon --plain
xpmodes() {
    local cfg=$1 o=$2 t log m r a d ref= cref= bad= rc
    t=$(now)
    log=$R/$cfg.modes.log
    : > "$log"
    for m in default plain chunk1 chunk7 chunk1000 reenter alloc \
             reenter-chunk7 canon canon-plain; do
        r=$o/swashm-spectest.exe
        case $m in
        default) a= ;;
        plain) a=--plain; r=$o/swashm-spectest-test.exe ;;
        chunk1) a="--chunk 1" ;;
        chunk7) a="--chunk 7" ;;
        chunk1000) a="--chunk 1000" ;;
        reenter) a=--reenter ;;
        alloc) a=--alloc ;;
        reenter-chunk7) a="--reenter --chunk 7" ;;
        canon) a=--canon ;;
        canon-plain) a="--canon --plain"; r=$o/swashm-spectest-test.exe ;;
        esac
        echo "+ $m: $a" >> "$log"
        (cd "$W/json" && "$r" --level 2.0 --strict-text --strict-swaps \
             $SPECARGS $a --digest $(cat "$W/files.txt")) > "$log.out" 2>&1
        rc=$?
        grep -v -e ': digest: ' -e ': summary: ' "$log.out" >> "$log"
        d=$(sed -n 's/^total: digest \([0-9a-f]*\) .*/\1/p' "$log.out")
        rm -f "$log.out"
        if [ $rc -ne 0 ] || [ -z "$d" ]; then
            bad="$bad $m:rc=$rc"
            continue
        fi
        case $m in
        default) ref=$d ;;
        canon) cref=$d ;;
        canon-plain) [ "$d" = "$cref" ] || bad="$bad $m:$d" ;;
        *) [ "$d" = "$ref" ] || bad="$bad $m:$d" ;;
        esac
    done
    if [ -z "$bad" ]; then
        record "$cfg" modes ok "$t" "digest=$ref canon=$cref"
    else
        record "$cfg" modes FAIL "$t" "digest=$ref canon=$cref$bad"
    fi
}

# The XP laptop: no CMake, one slow core. Only what the gate needs:
# unit, api, api-plain, the runner's self-test, spec2 both ways, the
# digest and the modes. The flags mirror CMakeLists.txt (SWASHM_BASEFLAGS with
# SWASHM_I686, SWASHM_WARNINGS, swashm_flags' Debug and Release flags)
# and tests/CMakeLists.txt (apiflags with CMake's own C flags for each
# build type; the runners CRT-free and -nostdlib++). As in cmakeconfig,
# any "warning:" fails the build, the linker's included.
xpconfig() {
    local cfg=gcc-$1 o base opt copt s log t rc step nw prog last
    o=$W/build/$cfg
    rm -rf "$o"
    mkdir -p "$o"
    base="-std=c++20 -fno-exceptions -fno-rtti -fno-threadsafe-statics
          -fno-stack-protector -ffp-contract=off -fno-math-errno
          -msse2 -mfpmath=sse
          -Wall -Wextra -Wconversion -Wno-sign-conversion -Wvla -Werror"
    if [ "$1" = Debug ]; then
        opt="-Og -g3 -fsanitize=undefined -fsanitize-trap=undefined
             -fno-sanitize=alignment -DSWASHM_CHECKED"
        copt=-g
    else
        opt=-O2
        copt="-O3 -DNDEBUG"
    fi
    s=$W/swashm
    log=$R/$cfg.build.log
    : > "$log"
    t=$(now)
    rc=0
    for step in \
        "g++ $base $opt -c $s/src/swashm.cpp -o $o/swashm.o" \
        "g++ $base $opt -DSWASHM_TEST -c $s/src/swashm.cpp -o $o/testlib.o" \
        "g++ $base $opt $s/tests/unit.cpp -o $o/swashm-unit.exe" \
        "gcc -std=c99 -Wall -Wextra -pedantic -Werror $copt -I$s
             $s/tests/api.c $o/swashm.o -o $o/swashm-api.exe" \
        "gcc -std=c99 -Wall -Wextra -pedantic -Werror $copt -I$s
             -DSWASHM_API_PLAIN=1 $s/tests/api.c $o/testlib.o
             -o $o/swashm-api-plain.exe" \
        "g++ $base $opt -I$s $s/tests/main_win32.cpp $o/swashm.o
             -nostartfiles -static-libgcc -lkernel32 -nostdlib++
             -o $o/swashm-spectest.exe" \
        "g++ $base $opt -DSWASHM_TEST -I$s $s/tests/main_win32.cpp
             $o/testlib.o -nostartfiles -static-libgcc -lkernel32
             -nostdlib++ -o $o/swashm-spectest-test.exe"
    do
        echo "+ $step" >> "$log"
        progress "$cfg build: $(echo "$step" | sed 's/.* -o //')"
        $step >> "$log" 2>&1 || { rc=$?; break; }
    done
    nw=$(grep -c 'warning:' "$log")
    if [ $rc -ne 0 ]; then
        record "$cfg" build FAIL "$t" "rc=$rc warnings=$nw"
        return
    elif [ "$nw" -ne 0 ]; then
        record "$cfg" build FAIL "$t" "rc=0 warnings=$nw"
    else
        record "$cfg" build ok "$t" "warnings=0"
    fi
    for prog in unit api api-plain; do
        t=$(now)
        "$o/swashm-$prog.exe" > "$R/$cfg.$prog.log" 2>&1
        rc=$?
        last=$(tail -1 "$R/$cfg.$prog.log")
        if [ $rc -eq 0 ]; then
            record "$cfg" "$prog" ok "$t" "$last"
        else
            record "$cfg" "$prog" FAIL "$t" "rc=$rc $last"
        fi
    done
    t=$(now)
    "$o/swashm-spectest.exe" --self-test > "$R/$cfg.selftest.log" 2>&1
    rc=$?
    if [ $rc -eq 0 ]; then
        record "$cfg" selftest ok "$t" "$(tail -1 "$R/$cfg.selftest.log")"
    else
        record "$cfg" selftest FAIL "$t" "rc=$rc"
    fi
    spec "$cfg" spec2 "$o/swashm-spectest.exe" $SPECARGS
    spec "$cfg" plain "$o/swashm-spectest-test.exe" --plain $SPECARGS
    digest "$cfg" "$o/swashm-spectest.exe"
    xpmodes "$cfg" "$o"
}

{
    echo "profile: $PROFILE"
    echo "stamp: $(cat "$W/STAMP" 2>/dev/null)"
    echo "uname: $(uname -a 2>&1)"
    echo "jobs: $JOBS"
    echo "builds: $BUILDS"
    echo "digest: $DIGEST"
    echo "spec2 files: $NFILES"
    command -v cmake >/dev/null 2>&1 && cmake --version | head -1
} > "$R/env.txt"
START=$(now)
progress "start: jobs $JOBS, builds $BUILDS, $NFILES files"

case $PROFILE in
mac)
    LLVM=/opt/homebrew/opt/llvm/bin
    HB=/opt/homebrew/bin
    "$LLVM/clang++" --version | head -1 >> "$R/env.txt"
    "$HB/g++-16" --version | head -1 >> "$R/env.txt"
    for bt in $BUILDS; do
        cmakeconfig clang "$bt" -DSWASHM_BENCH=ON \
            -DCMAKE_C_COMPILER="$LLVM/clang" \
            -DCMAKE_CXX_COMPILER="$LLVM/clang++"
        cmakeconfig gcc "$bt" -DSWASHM_BENCH=ON \
            -DCMAKE_C_COMPILER="$HB/gcc-16" -DCMAKE_CXX_COMPILER="$HB/g++-16"
    done
    ;;
ubuntu)
    gcc --version | head -1 >> "$R/env.txt"
    clang --version | head -1 >> "$R/env.txt"
    for bt in $BUILDS; do
        cmakeconfig gcc "$bt" -DSWASHM_BENCH=ON \
            -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++
        cmakeconfig clang "$bt" -DSWASHM_BENCH=ON \
            -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
    done
    ;;
win|biron)
    g++ --version | head -1 >> "$R/env.txt"
    for bt in $BUILDS; do
        cmakeconfig gcc "$bt" -DSWASHM_BENCH=ON \
            -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++
    done
    ;;
rat)
    powerpc-linux-gnu-g++ --version | head -1 >> "$R/env.txt"
    cat > "$W/ppc.cmake" <<'EOF'
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR powerpc)
set(CMAKE_C_COMPILER powerpc-linux-gnu-gcc)
set(CMAKE_CXX_COMPILER powerpc-linux-gnu-g++)
set(CMAKE_EXE_LINKER_FLAGS_INIT -static)
EOF
    # The runners are ppc binaries: spec() and digest() go through QEMU
    # by binfmt, as ctest's do through the emulator setting.
    for bt in $BUILDS; do
        cmakeconfig ppc "$bt" -DCMAKE_TOOLCHAIN_FILE="$W/ppc.cmake" \
            -DCMAKE_CROSSCOMPILING_EMULATOR=qemu-ppc
    done
    ;;
xp)
    g++ --version | head -1 >> "$R/env.txt"
    for bt in $BUILDS; do
        xpconfig "$bt"
    done
    ;;
stub)
    for bt in $BUILDS; do
        o=$W/build/stub-$bt
        mkdir -p "$o"
        ln -s "$SWR_STUB" "$o/swashm-spectest.exe"
        ln -s "$SWR_STUB" "$o/swashm-spectest-test.exe"
        spec "stub-$bt" spec2 "$SWR_STUB" $SPECARGS
        digest "stub-$bt" "$SWR_STUB"
        xpmodes "stub-$bt" "$o"
    done
    ;;
*)
    echo "host.sh: unknown profile: $PROFILE" >&2
    record - profile FAIL "$START" "unknown profile $PROFILE"
    ;;
esac

TOTAL=$(( $(now) - START ))
echo "seconds: $TOTAL" >> "$R/env.txt"
progress "finished in ${TOTAL}s"
echo "$TOTAL" > "$W/DONE"
