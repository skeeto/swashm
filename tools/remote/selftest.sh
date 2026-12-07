#!/bin/sh
# selftest.sh: the matrix scripts' own tests, on this machine only
#
#   sh tools/remote/selftest.sh [SCRATCHDIR]
#
# Runs matrix.sh, stop.sh and report.sh against the "mac" profile (the
# local one, with SWR_MACBASE pointing into SCRATCHDIR) and host.sh's
# "stub" profile, whose runner is a shell script, from a tarball made
# here: no host, compiler or spec2 tree is needed. Checks the PID that
# is polled and stopped, BUSY, a stopped run and its children, a PID
# reused by another process, the DONE race in the poll, stderr noise
# around the poll's status line, the deadline of a held start command
# (biron's DETACH=0), a failed pack with an old tarball in a reused
# DIR, report.sh's verdicts, and host.sh's own: its PID file, a
# digest exit status of 77 and an unknown profile, both failures.
# Registered as the CTest remote/selftest (not on Windows). Exits 0
# if every check passes.
#
# This is free and unencumbered software released into the public domain.

HERE=$(cd "$(dirname "$0")" && pwd)
T=${1:-${TMPDIR:-/tmp}/swashm-remote-selftest}
rm -rf "$T"
mkdir -p "$T" || exit 2
T=$(cd "$T" && pwd)
TAB=$(printf '\t')
npass=0
nfail=0

ok() {
    npass=$((npass + 1))
}
fail() {
    nfail=$((nfail + 1))
    echo "FAIL: $*"
}
# check NAME COMMAND...: COMMAND must succeed
check() {
    local name=$1
    shift
    if "$@"; then ok; else fail "$name"; fi
}
alive() { kill -0 "$1" 2>/dev/null; }

# The stub runner: prints a total line for host.sh's spec(), records
# its PIDs, and can sleep (in a child) or exit with a chosen status
cat > "$T/stub.sh" <<'EOF'
#!/bin/sh
[ -n "$SWR_STUB_PIDS" ] && echo $$ > "$SWR_STUB_PIDS.runner"
if [ -n "$SWR_STUB_SLEEP" ]; then
    sleep "$SWR_STUB_SLEEP" &
    [ -n "$SWR_STUB_PIDS" ] && echo $! > "$SWR_STUB_PIDS.sleep"
    wait
fi
[ -n "$SWR_STUB_RC" ] && exit "$SWR_STUB_RC"
for f; do
    case $f in -*) ;; *) echo "$f: summary: ok" ;; esac
done
echo "total: files 2 ran 2 failed 0 swaps 0 x commands 4 passed 4 $*"
# --digest: one total for every mode but --canon, unless the mode is
# SWR_STUB_BADMODE
d=0123456789abcdef
case " $* " in
*" --canon "*) d=fedcba9876543210 ;;
esac
case " $* " in
*" $SWR_STUB_BADMODE "*) d=badbadbadbadbad0 ;;
esac
case " $* " in
*" --digest "*) echo "total: digest $d files 2" ;;
esac
EOF
chmod +x "$T/stub.sh"
SWR_STUB=$T/stub.sh
export SWR_STUB

# The stub tarball: these scripts, two spec2 "files", a STAMP
mkdir -p "$T/pk/remote" "$T/pk/json/spec2"
cp "$HERE"/*.sh "$T/pk/remote/"
echo '{}' > "$T/pk/json/spec2/a.json"
echo '{}' > "$T/pk/json/spec2/b.json"
printf 'commit stub\nsubject selftest\n' > "$T/pk/STAMP"
(cd "$T/pk" && tar czf "$T/stub.tgz" remote json STAMP) || exit 2

SWR_MACBASE=$T/base
SWR_POLL=1
export SWR_MACBASE SWR_POLL
W=$SWR_MACBASE/swashm-remote

# matrix OUT [ENV=VALUE...]: the stub matrix on "mac", quietly
matrix() {
    local out=$1
    shift
    env SWR_PROFILE=stub SWR_TIMEOUT=60 "$@" \
        sh "$HERE/matrix.sh" -k "$T/stub.tgz" -o "$T/$out" -e "" \
        -b Release mac > "$T/$out.log" 2>&1
}
status() { cut -d' ' -f1 "$T/$1/mac/status" 2>/dev/null; }

# 1. A plain run: done, one digest, report passes
matrix run1
check "run1 exits 0" [ $? -eq 0 ]
check "run1 done" [ "$(status run1)" = done ]
check "run1 G-det" grep -q 'G-det: one digest over 1 configurations' \
    "$T/run1/report.txt"
check "run1 pid is host.sh's" grep -q "STARTED $(cat "$W/pid")" \
    "$T/run1/mac/driver.log"

check "run1 modes" grep -q \
    "modes${TAB}ok.*digest=0123456789abcdef canon=fedcba9876543210" \
    "$T/run1/mac/results/summary.tsv"

# 1b. A mode whose digest differs fails the modes step
for m in --alloc --plain --reenter; do
    matrix run1b SWR_STUB_BADMODE=$m
    check "bad mode $m exits 1" [ $? -eq 1 ]
    check "bad mode $m FAIL" grep -q "modes${TAB}FAIL" \
        "$T/run1b/mac/results/summary.tsv"
done

# 2. The digest's exit status 77 fails the step and the run
matrix run2 SWR_STUB_RC=77
check "rc=77 exits 1" [ $? -eq 1 ]
check "rc=77 FAIL" grep -q "digest${TAB}FAIL.*every file unrunnable" \
    "$T/run2/mac/results/summary.tsv"

# 3. A deadline: the run is stopped, runner and children included
for detach in 1 0; do
    rm -f "$T/pids.runner" "$T/pids.sleep"
    t=$(date +%s)
    matrix run3-$detach SWR_STUB_SLEEP=600 SWR_STUB_PIDS="$T/pids" \
        SWR_TIMEOUT=4 SWR_DETACH=$detach
    rc=$?
    check "timeout $detach exits 1" [ $rc -eq 1 ]
    check "timeout $detach status" [ "$(status run3-$detach)" = timeout ]
    check "timeout $detach in time" [ $(( $(date +%s) - t )) -lt 120 ]
    check "timeout $detach stopped" \
        grep -q 'stopping: stopped' "$T/run3-$detach/mac/driver.log"
    sleep 1
    check "timeout $detach runner gone" \
        sh -c '! kill -0 "$(cat "$1")" 2>/dev/null' - "$T/pids.runner"
    check "timeout $detach child gone" \
        sh -c '! kill -0 "$(cat "$1")" 2>/dev/null' - "$T/pids.sleep"
done

# 4. BUSY, then stop.sh, then the first run sees its host.sh dead
rm -f "$T/pids.runner" "$T/pids.sleep"
matrix run4a SWR_STUB_SLEEP=600 SWR_STUB_PIDS="$T/pids" &
m4=$!
i=0
while [ ! -s "$T/pids.sleep" ] && [ $i -lt 60 ]; do sleep 1; i=$((i + 1)); done
hp=$(cat "$W/pid" 2>/dev/null)
check "run4 host.sh up" alive "$hp"
matrix run4b
check "busy" [ "$(status run4b)" = busy ]
check "busy keeps the run" alive "$hp"
out=$(sh "$HERE/stop.sh" mac)
check "stop.sh stopped" [ "$out" = "mac: stopped $hp" ]
wait $m4
check "stopped run dead" [ "$(status run4a)" = dead ]
check "stopped host.sh gone" sh -c '! kill -0 "$1" 2>/dev/null' - "$hp"
check "stopped runner gone" \
    sh -c '! kill -0 "$(cat "$1")" 2>/dev/null' - "$T/pids.runner"
check "stopped child gone" \
    sh -c '! kill -0 "$(cat "$1")" 2>/dev/null' - "$T/pids.sleep"
out=$(sh "$HERE/stop.sh" mac)
check "stop.sh again" [ "$out" = "mac: not running" ]

# 5. A PID reused by another process is neither polled nor killed
. "$HERE/hosts.sh"
sleep 600 &
other=$!
rm -f "$W/DONE"
echo $other > "$W/pid"
out=$(pollscript mac | xsh mac)
check "reused pid DEAD" [ "${out%% *}" = DEAD ]
out=$(stopscript mac | xsh mac)
check "reused pid not stopped" [ "$out" = "not running" ]
rm -f "$SWR_MACBASE/swashm-remote.tgz"
out=$(startscript mac | xsh mac 2>&1)
check "reused pid not BUSY" [ "$out" = "UNPACK FAILED" ]
check "reused pid alive" alive $other
kill $other
wait $other 2>/dev/null

# 5b. Where ps shows no arguments (unabashed's "sh.exe" on win and
# biron), host.sh is an sh.exe at least as old as W/pid
mkdir -p "$T/winbin"
cat > "$T/winbin/ps" <<'EOF'
#!/bin/sh
echo "  PID ELAPSED COMMAND"
echo " 4242 $SWR_FAKE_ETIME sh.exe"
EOF
chmod +x "$T/winbin/ps"
echo 4242 > "$W/pid"
sleep 4
for e in 0:00 0:02 0:30 1h00 2d03; do
    out=$(pollscript mac | PATH="$T/winbin:$PATH" SWR_FAKE_ETIME=$e xsh mac)
    case $e in
    0:00|0:02) check "young sh.exe $e" [ "${out%% *}" = DEAD ] ;;
    *) check "old sh.exe $e" [ "${out%% *}" = RUNNING ] ;;
    esac
done

# 6. host.sh writes DONE and exits between the poll's two checks: a
# ps that writes DONE as it lists no host.sh
mkdir -p "$T/racebin"
cat > "$T/racebin/ps" <<EOF
#!/bin/sh
: > "$W/DONE"
echo "  PID ARGS"
EOF
chmod +x "$T/racebin/ps"
rm -f "$W/DONE"
echo 999999 > "$W/pid"
out=$(pollscript mac | PATH="$T/racebin:$PATH" xsh mac)
check "DONE race" [ "$out" = DONE ]

# 7. Noise on the remote shell's stderr, before the status line (a
# login shell's .profile on biron): a poll still sees DONE
mkdir -p "$T/noisebin"
cat > "$T/noisebin/sh" <<'EOF'
#!/bin/sh
echo ".profile: line 6: nproc: command not found" >&2
exec /bin/sh "$@"
EOF
chmod +x "$T/noisebin/sh"
t=$(date +%s)
PATH="$T/noisebin:$PATH" matrix run7
check "noise exits 0" [ $? -eq 0 ]
check "noise done" [ "$(status run7)" = done ]
check "noise polls" [ "$(grep -c 'poll:' "$T/run7/mac/driver.log")" -eq 0 ]

# 8. A failed pack in a reused DIR: no old tarball is tested
if git -C "$HERE" rev-parse --git-dir > /dev/null 2>&1; then
    mkdir -p "$T/run8"
    cp "$T/stub.tgz" "$T/run8/swashm-remote.tgz"
    SWR_PROFILE=stub sh "$HERE/matrix.sh" -o "$T/run8" -r no-such-rev mac \
        > "$T/run8.log" 2>&1
    check "pack failure exits 1" [ $? -eq 1 ]
    check "pack failure: no tarball" [ ! -f "$T/run8/swashm-remote.tgz" ]
    check "pack failure: no host" [ ! -d "$T/run8/mac" ]
fi

# 9. report.sh's verdicts on made-up results
# mkhost DIR HOST STATUS [STEP STATUS DETAIL]...
mkhost() {
    local d=$1/$2
    mkdir -p "$d"
    echo "$3 10" > "$d/status"
    shift 3
    [ $# -gt 0 ] && mkdir -p "$d/results"
    while [ $# -gt 0 ]; do
        printf '%s\t%s\t%s\t%s\t0\t%s\n' "$(basename "$d")" cfg "$1" "$2" \
               "$3" >> "$d/results/summary.tsv"
        shift 3
    done
}
# report NAME HOSTS DIGEST: report.sh's exit status on T/NAME
report() {
    printf 'hosts: %s\ndigest: %s\n' "$2" "$3" > "$T/$1/run"
    sh "$HERE/report.sh" "$T/$1" > "$T/$1.report" 2>&1
}
mkhost "$T/r1" mac done
mkhost "$T/r1" xp done
report r1 "mac xp" --digest
check "report: done without results" [ $? -eq 1 ]
mkhost "$T/r2" mac done digest skip x
mkhost "$T/r2" xp done digest skip x
report r2 "mac xp" --digest
check "report: no digest made" [ $? -eq 1 ]
mkhost "$T/r3" mac done digest ok "abc lines=1"
mkhost "$T/r3" xp done digest skip x
report r3 "mac xp" --digest
check "report: a host without a digest" [ $? -eq 1 ]
mkhost "$T/r4" mac done digest ok "abc lines=1"
mkhost "$T/r4" xp done digest ok "abc lines=1"
mkhost "$T/r4" rat unreachable
mkhost "$T/r4" old done digest ok "def lines=1"
report r4 "mac xp rat" --digest
check "report: pass" [ $? -eq 0 ]
check "report: old host ignored" sh -c '! grep -q "^old" "$1"' - "$T/r4.report"
check "report: unreachable listed" grep -q 'not run on: rat' "$T/r4.report"
mkhost "$T/r5" mac done digest ok "abc lines=1"
mkhost "$T/r5" xp done digest ok "abd lines=1"
report r5 "mac xp" --digest
check "report: mismatch" [ $? -eq 1 ]
mkhost "$T/r6" mac done digest skip DIGEST=none
report r6 mac none
check "report: digest none" [ $? -eq 0 ]
mkhost "$T/r7" rat unreachable
report r7 rat --digest
check "report: nothing compared" [ $? -eq 1 ]

# 10. host.sh alone: its PID first, an unknown profile fails
mkdir -p "$T/h10/json/spec2"
(cd "$T/h10" || exit
 sh "$HERE/host.sh" nosuch > host.log 2>&1 &
 echo $! > bgpid
 wait)
check "host.sh pid" [ "$(cat "$T/h10/pid")" = "$(cat "$T/h10/bgpid")" ]
check "host.sh DONE" [ -f "$T/h10/DONE" ]
check "unknown profile fails" \
    grep -q "profile${TAB}FAIL" "$T/h10/results/summary.tsv"

echo "remote selftest: $npass passed, $nfail failed"
[ $nfail -eq 0 ]
