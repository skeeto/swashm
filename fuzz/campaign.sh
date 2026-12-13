#!/bin/sh
# campaign.sh: build the fuzz tree and run a fuzzing campaign (§9.5)
#
#   $ fuzz/campaign.sh [options] CPU-HOURS
#   $ fuzz/campaign.sh -O [-t LIST] CPU-HOURS
#   $ fuzz/campaign.sh -T
#
# Runs each target for CPU-HOURS of CPU time, in rounds: libFuzzer with
# -fork=J under nice 19 and /usr/bin/time -p, whose user + sys time is
# the CPU time counted. A round's -max_total_time, which is wall time,
# is the CPU time left divided by J, so on a busy machine, where a
# worker gets less than a core, a round falls short and the next one
# resumes the corpus for the rest, until less than 1% of the budget is
# left (at most 50 rounds). Each target fuzzes a corpus of its own,
# DIR/corpus/TARGET, with fuzz/corpus/TARGET and fuzz/regress/TARGET as
# read-only seeds, and writes its findings (crash-, timeout-, oom-,
# leak- and slow-unit files) to DIR/art/TARGET. When the targets are
# done, it appends one row per target to the ledger: date, target,
# configuration (with the commit built), CPU hours, executions,
# coverage and findings, from the time files and the logs. It exits 1
# if any target has a finding (a crash-, timeout-, oom- or leak- file)
# or a round exited nonzero: libFuzzer's own exit status can't tell,
# since with -fork it exits with a child's raw wait status, which the
# shell sees truncated to 0.
#
# Options:
#   -B DIR    the fuzz build tree (build/fuzz), configured with clang
#             ($CXX or Homebrew's LLVM), SWASHM_FUZZ and, where libwabt
#             is installed, SWASHM_FUZZ_WABT, if it has no cache yet;
#             built either way
#   -3 LIB    with -B's configuration, also SWASHM_FUZZ_WASM3: fuzz_diff
#             against wasm3, LIB its libm3.a (built out of tree with
#             -Dd_m3GuardedMemory=0), its headers in $WASM3_SRC
#             (~/src/wasm3/source); the ledger's configuration says
#             "wasm3"
#   -o DIR    the campaign directory (build/campaign-YYYYMMDD-HHMM)
#   -j J      fork workers per target (2)
#   -p P      targets running at once (all); the rest wait their turn
#   -t LIST   targets, separated by commas (every 2.0 target built:
#             fuzz_load fuzz_json fuzz_validdiff fuzz_verify fuzz_run
#             fuzz_resume fuzz_stack fuzz_oom fuzz_chaos fuzz_diff
#             fuzz_api), or "owed", those -O finds owing the budget
#   -k        keep going after a finding (-ignore_crashes and friends);
#             by default a target stops at its first crash (with -fork,
#             libFuzzer records timeouts and OOMs and goes on)
#   -c TEXT   a note for the configuration column of every target's row:
#             a feature it says was generated must be one each target
#             configures (the ledger's M9 rows once claimed otherwise)
#   -l FILE   the ledger (fuzz/ledger.md), or - for none
#   -n        print the commands instead of running them
#   -s DIR    the source tree, a git checkout (the script's own)
#   -O        build and run nothing: check G-fuzz (§9.5, §17) from the
#             ledger and git. A target owes its budget unless the ledger
#             has a clean row for it, at least 99% of CPU-HOURS, "exit 0"
#             and findings "none", at a commit since which none of the
#             files its binary is built from changed, the working tree
#             included: the library (src/, swashm.h, swashm_test.h),
#             fuzz/main_fuzz.cpp, fuzz/CMakeLists.txt, its own source
#             and what that includes (smith.cpp and each smith_*.cpp it
#             #includes, slowverify.cpp, or the spec runner for
#             fuzz_json). Prints a line per target; exits 1
#             if any owes, 3 outside a git checkout
#   -T        self-test -O on a fixture repository (exit 77 without git)
#
# CPU time is the campaign's own: other jobs on the machine slow it in
# wall time, and add rounds, but not in the budget. The script never
# stops, pauses or signals any process, its own or another campaign's:
# a paused libFuzzer job trips its -timeout. Run it under nohup for a
# long campaign, e.g. 2 CPU-hours per target, the G-fuzz budget (§9.5,
# §17), or 24 when the machine is idle:
#
#   $ nohup fuzz/campaign.sh -j 2 -p 3 2 > campaign.out 2>&1 &
#
# Owner: M4 fuzz.
#
# This is free and unencumbered software released into the public domain.
set -u

src=$(cd "$(dirname "$0")/.." && pwd)
build=
out=
jobs=2
par=0
targets=
keep=0
note=
wasm3=
ledger=
dry=0
owed=0
selftest=0

usage() {
    sed -n '2,/^# Owner/p' "$0" | sed 's/^# \{0,1\}//' >&2
    exit 2
}

while getopts B:o:j:p:t:kc:l:ns:3:OTh opt; do
    case $opt in
    B) build=$OPTARG ;;
    o) out=$OPTARG ;;
    j) jobs=$OPTARG ;;
    p) par=$OPTARG ;;
    t) targets=$(printf %s "$OPTARG" | tr , ' ') ;;
    k) keep=1 ;;
    c) note=$OPTARG ;;
    l) ledger=$OPTARG ;;
    n) dry=1 ;;
    s) src=$(cd "$OPTARG" && pwd) || exit 2 ;;
    3) wasm3=$OPTARG ;;
    O) owed=1 ;;
    T) selftest=1 ;;
    *) usage ;;
    esac
done
shift $((OPTIND - 1))
[ -n "$build" ] || build=$src/build/fuzz
[ -n "$ledger" ] || ledger=$src/fuzz/ledger.md
all="fuzz_load fuzz_json fuzz_validdiff fuzz_verify fuzz_run fuzz_resume
     fuzz_stack fuzz_oom fuzz_chaos fuzz_diff fuzz_api"

# -T: -O's verdicts on a fixture repository, through a ledger whose
# rows take campaign.sh's format, step by step. Prints each failure.
selftest() {
    command -v git >/dev/null 2>&1 ||
        { echo "campaign.sh: -T needs git" >&2; exit 77; }
    dir=$(mktemp -d "${TMPDIR:-/tmp}/campaign-T.XXXXXX") || exit 1
    GIT_CEILING_DIRECTORIES=$dir    # step 15 must find no repository
    export GIT_CEILING_DIRECTORIES
    trap 'rm -rf "$dir"' EXIT
    repo=$dir/repo
    led=$dir/ledger.md
    mkdir -p "$repo/src" "$repo/fuzz" "$repo/tests"
    for f in src/xlat.cpp swashm.h fuzz/smith.cpp fuzz/slowverify.cpp \
             fuzz/smith_tail.cpp fuzz/smith_notes.cpp fuzz/fuzz_load.cpp \
             tests/json.cpp README; do
        echo 1 > "$repo/$f"
    done
    echo '#include "smith_tail.cpp"' >> "$repo/fuzz/smith.cpp"
    g() {
        git -C "$repo" -c user.name=t -c user.email=t@t \
            -c commit.gpgsign=false -c core.hooksPath=/dev/null "$@" ||
            exit 1
    }
    commit() {
        g add -A
        g commit -q -m "$1"
        g rev-parse --short=7 HEAD
    }
    ledrow() {      # target commit cpu exit findings
        echo "| 2026-12-08 | $1 | Darwin arm64, clang++ 23 libFuzzer -O1" \
             "ASan+UBSan, -fork=2, nice 19, $2, exit $4, 1 rounds, a note" \
             "at 0123abc | $3 | 1000 | cov 1, ft 1, corpus 1 | $5 |"
    }
    fails=0
    expect() {      # step status owed-targets [-O options]
        step=$1 want=$2 wanted=$3
        shift 3
        got=$(sh "$0" -s "$repo" -l "$led" -O "$@" 2 >"$dir/out" 2>&1
              echo $?)
        owing=$(sed -n 's/: owed.*//p' "$dir/out" | tr '\n' ' ')
        owing=$(echo $owing)
        if [ "$got" != "$want" ] || [ "$owing" != "$wanted" ]; then
            echo "campaign.sh -T: step $step: exit $got, owed" \
                 "'$owing'; want exit $want, owed '$wanted'"
            sed 's/^/    /' "$dir/out"
            fails=$((fails + 1))
        fi
    }
    smith="fuzz_run fuzz_resume fuzz_stack fuzz_oom fuzz_chaos fuzz_diff"
    smith="$smith fuzz_api"

    g init -q
    a=$(commit a)
    [ -n "$a" ] || exit 1
    printf '| Date | Target | Configuration | CPU h | Executions |' > "$led"
    printf ' Coverage | Findings |\n|---|---|---|---|---|---|---|\n' >> "$led"
    expect 1 1 "$(echo $all)"                   # an empty ledger
    for t in $all; do
        ledrow $t $a 2.00 0 none >> "$led"
    done
    expect 2 0 ""                               # every target clean
    echo 2 > "$repo/README"
    expect 3 0 ""                               # not a dependency
    echo 2 > "$repo/src/xlat.cpp"
    expect 4 1 "$(echo $all)"                   # the library, uncommitted
    b=$(commit b)
    [ -n "$b" ] || exit 1
    expect 5 1 "$(echo $all)"                   # and committed
    ledrow fuzz_load $b 1.98 0 none >> "$led"
    ledrow fuzz_json $b 1.97 0 none >> "$led"   # short of 99%
    ledrow fuzz_validdiff $b 2.00 0 "1 in art: crash-1" >> "$led"
    ledrow fuzz_verify $b 2.00 1 none >> "$led"
    ledrow fuzz_run "$b+dirty" 2.00 0 none >> "$led"
    ledrow fuzz_resume $b 2.02 0 none >> "$led"
    ledrow fuzz_stackx $b 2.00 0 none >> "$led" # another target's row
    expect 6 1 "fuzz_json fuzz_validdiff fuzz_verify fuzz_run fuzz_stack \
fuzz_oom fuzz_chaos fuzz_diff fuzz_api"
    expect 7 0 "" -t fuzz_load,fuzz_resume
    expect 8 1 "fuzz_verify" -t fuzz_load,fuzz_verify
    for t in $all; do
        ledrow $t $b 2.00 0 none >> "$led"
    done
    expect 9 0 ""
    echo 2 > "$repo/fuzz/smith_notes.cpp"
    expect 10 0 ""                              # not #included by smith
    echo 2 > "$repo/fuzz/smith_tail.cpp"
    expect 11 1 "$smith"                        # #included by smith
    g checkout -q -- fuzz/smith_tail.cpp fuzz/smith_notes.cpp
    echo 2 > "$repo/tests/json.cpp"
    commit c > /dev/null
    expect 12 1 "fuzz_json"
    echo 2 > "$repo/fuzz/smith.cpp"
    expect 13 1 "fuzz_json $smith"
    echo 2 > "$repo/fuzz/slowverify.cpp"
    echo 2 > "$repo/fuzz/fuzz_load.cpp"
    expect 14 1 "fuzz_load fuzz_json fuzz_verify $smith"
    rm -rf "$repo/.git"
    expect 15 3 ""                              # no git checkout
    [ $fails -eq 0 ] || exit 1
    echo "campaign.sh -T: 15 steps pass"
    exit 0
}

[ $selftest -eq 1 ] && [ $# -eq 0 ] && selftest
[ $# -eq 1 ] || usage
hours=$1
case $hours in
''|*[!0-9.]*|*.*.*) echo "campaign.sh: bad CPU-HOURS: $hours" >&2; exit 2 ;;
esac
case $jobs in ''|*[!0-9]*|0) echo "campaign.sh: bad -j" >&2; exit 2 ;; esac
budget=$(awk -v h="$hours" 'BEGIN { printf "%d", h*3600 }')
seconds=$((budget / jobs))          # the first round's wall time
[ "$seconds" -gt 0 ] || { echo "campaign.sh: budget too small" >&2; exit 2; }
min=$(awk -v h="$hours" 'BEGIN { printf "%.4f", h*0.99 }')

# The paths a target's binary is built from, as -O counts them. The
# smith targets take smith.cpp's own #include "smith_*.cpp" list, so a
# new generator file counts as soon as smith.cpp includes it.
deps() {
    d="src swashm.h swashm_test.h fuzz/main_fuzz.cpp fuzz/CMakeLists.txt"
    d="$d fuzz/$1.cpp"
    case $1 in
    fuzz_json)   d="$d tests/spectest.cpp tests/json.cpp tests/features.inc" ;;
    fuzz_verify) d="$d fuzz/slowverify.cpp" ;;
    fuzz_load|fuzz_validdiff) ;;
    *)           d="$d fuzz/smith.cpp $(sed -n \
                     's|^#include "\(smith_[A-Za-z0-9_]*\.cpp\)".*|fuzz/\1|p' \
                     "$src/fuzz/smith.cpp" 2>/dev/null)" ;;
    esac
    echo $d
}

# The commits of a target's clean, full-budget ledger rows, in ledger
# order: CPU hours at least $min (a campaign stops with under 1% of the
# budget left), "exit 0" and findings "none". A dirty build ("+dirty")
# names no commit, so its rows never count.
budgetrows() {
    awk -F'|' -v t="$1" -v min="$min" '
        function trim(s) { gsub(/^[ \t]+|[ \t]+$/, "", s); return s }
        NF >= 9 && trim($3) == t && trim($5)+0 >= min+0 &&
        trim($8) == "none" {
            n = split($4, part, ",")
            c = ""
            ok = 0
            for (i = 1; i <= n; i++) {
                p = trim(part[i])
                if (p == "exit 0") ok = 1
                if (c == "" && p ~ /^[0-9a-f]+$/ && length(p) >= 7) c = p
            }
            if (ok && c != "") print c
        }' "$ledger"
}

# Print whether a target owes its budget (-O); return 1 if it does.
owes() {
    paths=$(deps "$1")
    last=
    for c in $(budgetrows "$1"); do
        git -C "$src" rev-parse -q --verify "$c^{commit}" >/dev/null ||
            continue
        last=$c
        if git -C "$src" diff --quiet "$c" -- $paths 2>/dev/null; then
            echo "$1: clean, $hours CPU-hours at $c, unchanged since"
            return 0
        fi
    done
    if [ -z "$last" ]; then
        echo "$1: owed, no clean $hours CPU-hour row in $ledger"
    else
        n=$(git -C "$src" diff --name-only "$last" -- $paths | wc -l)
        echo "$1: owed, $(echo $n) of its files changed since $last"
    fi
    return 1
}

if [ $owed -eq 1 ]; then
    [ "$ledger" != "-" ] && [ -f "$ledger" ] ||
        { echo "campaign.sh: -O needs the ledger" >&2; exit 2; }
    git -C "$src" rev-parse -q --verify HEAD >/dev/null 2>&1 ||
        { echo "campaign.sh: -O needs a git checkout: $src" >&2; exit 3; }
    [ -n "$targets" ] || targets=$all
    status=0
    for t in $targets; do
        owes "$t" || status=1
    done
    exit $status
fi
if [ "$(echo $targets)" = owed ]; then
    git -C "$src" rev-parse -q --verify HEAD >/dev/null 2>&1 ||
        { echo "campaign.sh: -t owed needs a git checkout" >&2; exit 3; }
    targets=
    for t in $all; do
        owes "$t" >/dev/null || targets="$targets $t"
    done
    [ -n "$targets" ] || { echo "campaign.sh: no target owes" >&2; exit 0; }
fi
[ -n "$out" ] || out=$src/build/campaign-$(date +%Y%m%d-%H%M)

run() {
    if [ $dry -eq 1 ]; then
        echo "$@"
    else
        "$@"
    fi
}

# Configure and build
if [ ! -f "$build/CMakeCache.txt" ]; then
    cxx=${CXX:-/opt/homebrew/opt/llvm/bin/clang++}
    cc=${CC:-$(dirname "$cxx")/clang}
    wabt=OFF
    for d in /opt/homebrew/opt/wabt /usr/local/opt/wabt /usr; do
        [ -f "$d/include/wabt/validator.h" ] && wabt=ON
    done
    spec=
    [ -d "$src/ref/spec-2.0/test/core" ] &&
        spec=-DSWASHM_SPEC2_DIR=$src/ref/spec-2.0/test/core
    w3=-DSWASHM_FUZZ_WASM3=OFF
    [ -n "$wasm3" ] &&
        w3="-DSWASHM_FUZZ_WASM3=ON -DSWASHM_WASM3_LIB=$wasm3
            -DSWASHM_WASM3_INCLUDE=${WASM3_SRC:-$HOME/src/wasm3/source}"
    run cmake -S "$src" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_C_COMPILER="$cc" -DCMAKE_CXX_COMPILER="$cxx" \
        -DSWASHM_FUZZ=ON -DSWASHM_FUZZ_WABT=$wabt $w3 $spec || exit 1
fi
grep -q '^SWASHM_FUZZ_WASM3:BOOL=ON' "$build/CMakeCache.txt" 2>/dev/null &&
    note="wasm3${note:+, $note}"
if [ -z "$targets" ]; then
    for t in $all; do
        if grep -q "^$t:" "$build/build.ninja" 2>/dev/null ||
           grep -q "fuzz/$t:" "$build/build.ninja" 2>/dev/null; then
            targets="$targets $t"
        fi
    done
fi
[ -n "$(echo $targets)" ] || { echo "campaign.sh: no targets" >&2; exit 1; }
for t in $targets; do
    run cmake --build "$build" --target "$t" || exit 1
done
# The commit built, for the ledger: the checkout may move on meanwhile
commit=$(git -C "$src" rev-parse --short HEAD 2>/dev/null)
git -C "$src" diff --quiet HEAD 2>/dev/null || commit="$commit+dirty"

# Per-target libFuzzer flags. fuzz_oom sweeps a module input (G-oom),
# which takes over a minute for one of 8 KiB under ASan on a busy
# machine. fuzz_api runs some 20 inputs a second, too slow for
# libFuzzer's length control to ever reach smith-sized inputs.
flags() {
    case $1 in
    fuzz_load|fuzz_json|fuzz_validdiff|fuzz_verify)
              echo -max_len=65536 -timeout=25 ;;
    fuzz_oom) echo -max_len=8192 -timeout=600 ;;
    fuzz_api) echo -max_len=8192 -timeout=25 -len_control=0 ;;
    *)        echo -max_len=8192 -timeout=25 ;;
    esac
}

# The CPU seconds the time files of a target's rounds record so far.
cpuof() {
    cat "$out/$1".time.* 2>/dev/null |
        awk '$1=="user"||$1=="sys" { s += $2 } END { printf "%d", s }'
}

# The number of findings in a target's artifacts.
findings() {
    ls "$out/art/$1" 2>/dev/null | grep -cE '^(crash|timeout|oom|leak)-'
}

# Fuzz one target to its budget in rounds, then record it. Logs and
# time files, one per round, and a done line per target go in the
# campaign directory.
fuzz() {
    t=$1
    mkdir -p "$out/corpus/$t" "$out/art/$t"
    seeds=
    for d in "$src/fuzz/corpus/$t" "$src/fuzz/regress/$t"; do
        [ -d "$d" ] && seeds="$seeds $d"
    done
    extra=
    [ $keep -eq 1 ] &&
        extra="-ignore_crashes=1 -ignore_timeouts=1 -ignore_ooms=1"
    round=0
    rc=0
    used=0
    while [ $round -lt 50 ]; do
        left=$((budget - used))
        [ $left -gt 0 ] && [ $((left * 100)) -ge "$budget" ] || break
        secs=$((left / jobs))
        [ $secs -gt 0 ] || secs=1
        round=$((round + 1))
        ASAN_OPTIONS=detect_container_overflow=0 \
        /usr/bin/time -p -o "$out/$t.time.$round" nice -n 19 \
            "$build/fuzz/$t" -fork="$jobs" -max_total_time="$secs" \
            -rss_limit_mb=4096 $(flags "$t") $extra \
            -artifact_prefix="$out/art/$t/" "$out/corpus/$t" $seeds \
            > "$out/$t.log.$round" 2>&1
        rc=$?
        before=$used
        used=$(cpuof "$t")
        if [ $rc -ne 0 ] || [ "$used" -le "$before" ] ||
           { [ $keep -eq 0 ] && [ "$(findings "$t")" -gt 0 ]; }; then
            break
        fi
    done
    echo "$t rc=$rc found=$(findings "$t") rounds=$round" >> "$out/done.txt"
}

# The ledger row for a finished target.
row() {
    t=$1
    cpu=$(awk -v s="$(cpuof "$t")" 'BEGIN { printf "%.2f", s/3600 }')
    execs=0
    stats=
    for log in "$out/$t".log.*; do
        [ -f "$log" ] || continue
        last=$(grep -E '^#[0-9]+: cov: ' "$log" | tail -1)
        [ -n "$last" ] ||
            last=$(grep -E '^#[0-9]+[[:space:]]+(DONE|pulse|NEW|INITED)' \
                   "$log" | tail -1)
        n=$(printf %s "$last" | sed -n 's/^#\([0-9]*\).*/\1/p')
        execs=$((execs + ${n:-0}))
        [ -n "$last" ] && stats=$last
    done
    cov=$(printf %s "$stats" | sed -n 's/.*cov: \([0-9]*\).*/\1/p')
    ft=$(printf %s "$stats" | sed -n 's/.*ft: \([0-9]*\).*/\1/p')
    corp=$(printf %s "$stats" | sed -n 's/.*corp: \([0-9]*\).*/\1/p')
    found=$(ls "$out/art/$t" 2>/dev/null |
            grep -E '^(crash|timeout|oom|leak)-' | tr '\n' ' ')
    slow=$(ls "$out/art/$t" 2>/dev/null | grep -c '^slow-unit-')
    if [ -z "$found" ]; then
        findings=none
    else
        findings="$(echo $found | wc -w | tr -d ' ') in $out/art/$t: $found"
    fi
    [ "$slow" -gt 0 ] && findings="$findings ($slow slow units)"
    rc=$(sed -n "s/^$t rc=\([0-9]*\).*/\1/p" "$out/done.txt" | tail -1)
    rounds=$(sed -n "s/^$t rc=.* rounds=//p" "$out/done.txt" | tail -1)
    compiler=$(sed -n 's/^CMAKE_CXX_COMPILER:[A-Z]*=//p' "$build/CMakeCache.txt")
    version=$("$compiler" --version 2>/dev/null | head -1 |
              sed 's/.*version \([0-9]*\).*/\1/')
    config="$(uname -s) $(uname -m), $(basename "$compiler") $version"
    config="$config libFuzzer -O1 ASan+UBSan, -fork=$jobs, nice 19,"
    config="$config $commit, exit $rc, $rounds rounds${note:+, $note}"
    [ "$execs" -gt 0 ] || execs=
    echo "| $(date +%Y-%m-%d) | $t | $config | $cpu | ${execs:-?} |" \
         "cov ${cov:-?}, ft ${ft:-?}, corpus ${corp:-?} | $findings |"
}

if [ $dry -eq 1 ]; then
    for t in $targets; do
        echo "fuzz $t: $build/fuzz/$t -fork=$jobs" \
             "-max_total_time=$seconds $(flags $t) -> $out" \
             "(rounds until $budget CPU-s)"
    done
    exit 0
fi

mkdir -p "$out"
echo "campaign: $hours CPU-hours per target, -fork=$jobs, $commit," \
     "rounds from $seconds s wall: $(echo $targets)" > "$out/README"
n=0
for t in $targets; do
    fuzz "$t" &
    n=$((n + 1))
    if [ "$par" -gt 0 ] && [ $((n % par)) -eq 0 ]; then
        wait
    fi
done
wait

for t in $targets; do
    row "$t"
done > "$out/ledger-rows.md"
cat "$out/ledger-rows.md"
if [ "$ledger" != "-" ]; then
    # After the campaign table's last row
    awk -v rows="$out/ledger-rows.md" '
        !done && intable && !/^\|/ {
            while ((getline line < rows) > 0) print line
            done = 1
        }
        { print }
        !done && /^\|/ { intable = 1 }' "$ledger" > "$ledger.tmp" &&
        mv "$ledger.tmp" "$ledger"
fi
grep -Eq 'rc=[^0]|found=[^0]' "$out/done.txt" && exit 1
exit 0
