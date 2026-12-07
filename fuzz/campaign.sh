#!/bin/sh
# campaign.sh: build the fuzz tree and run a fuzzing campaign (§9.5)
#
#   $ fuzz/campaign.sh [options] CPU-HOURS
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
#   -o DIR    the campaign directory (build/campaign-YYYYMMDD-HHMM)
#   -j J      fork workers per target (2)
#   -p P      targets running at once (all); the rest wait their turn
#   -t LIST   targets, separated by commas (every 2.0 target built:
#             fuzz_load fuzz_json fuzz_validdiff fuzz_verify fuzz_run
#             fuzz_resume fuzz_stack fuzz_oom fuzz_chaos fuzz_diff
#             fuzz_api)
#   -k        keep going after a finding (-ignore_crashes and friends);
#             by default a target stops at its first crash (with -fork,
#             libFuzzer records timeouts and OOMs and goes on)
#   -c TEXT   a note for the configuration column
#   -l FILE   the ledger (fuzz/ledger.md), or - for none
#   -n        print the commands instead of running them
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
build=$src/build/fuzz
out=
jobs=2
par=0
targets=
keep=0
note=
ledger=$src/fuzz/ledger.md
dry=0

usage() {
    sed -n '2,/^# Owner/p' "$0" | sed 's/^# \{0,1\}//' >&2
    exit 2
}

while getopts B:o:j:p:t:kc:l:nh opt; do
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
    *) usage ;;
    esac
done
shift $((OPTIND - 1))
[ $# -eq 1 ] || usage
hours=$1
case $hours in
''|*[!0-9.]*|*.*.*) echo "campaign.sh: bad CPU-HOURS: $hours" >&2; exit 2 ;;
esac
case $jobs in ''|*[!0-9]*|0) echo "campaign.sh: bad -j" >&2; exit 2 ;; esac
budget=$(awk -v h="$hours" 'BEGIN { printf "%d", h*3600 }')
seconds=$((budget / jobs))          # the first round's wall time
[ "$seconds" -gt 0 ] || { echo "campaign.sh: budget too small" >&2; exit 2; }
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
    run cmake -S "$src" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_C_COMPILER="$cc" -DCMAKE_CXX_COMPILER="$cxx" \
        -DSWASHM_FUZZ=ON -DSWASHM_FUZZ_WABT=$wabt $spec || exit 1
fi
all="fuzz_load fuzz_json fuzz_validdiff fuzz_verify fuzz_run fuzz_resume
     fuzz_stack fuzz_oom fuzz_chaos fuzz_diff fuzz_api"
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
