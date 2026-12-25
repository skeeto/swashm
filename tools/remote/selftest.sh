#!/bin/sh
# selftest.sh: the matrix scripts' own tests, on this machine only
#
#   sh tools/remote/selftest.sh [SCRATCHDIR]
#
# Runs matrix.sh, stop.sh and report.sh against the "mac" profile (the
# local one, with SWR_MACBASE pointing into SCRATCHDIR) and host.sh's
# "stub" profile, whose runner is a shell script, from a tarball made
# here: no host, compiler or spec tree is needed. Checks the PID that is
# polled and stopped, BUSY, a stopped run and its children, matrix.sh
# interrupted, two runs at once, two starts that replace a dead one or
# whose mkdir both succeed, the tarballs left behind, stop.sh without an
# answer or during a start, an option's value with a command in it, a
# results directory that can't be made, a PID reused by another process,
# a program that only seems to be under host.sh, the DONE race in the
# poll, stderr noise around the poll's status line, the deadline of a
# held start command (biron's DETACH=0), a start or a fetch that fails,
# a failed pack with an old tarball in a reused DIR, report.sh's
# verdicts (spec2's and spec3's G-det each on its own), and host.sh's
# own: its PID file, both suites' steps and modes, a digest exit status
# of 77 and an unknown profile, both failures, its XP flags against
# CMakeLists.txt's, and hosts.sh's work directories (the ppc row's in
# /tmp, apart).
# Registered as the CTest remote/selftest (not on Windows). Exits 0
# if every check passes.
#
# This is free and unencumbered software released into the public domain.

HERE=$(cd "$(dirname "$0")" && pwd)
# The checks expect hosts.sh's own work directories: a matrix run with
# SWR_WORKSUFFIX (hosts.sh) passes it down to this test through host.sh
unset SWR_WORKSUFFIX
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
# For the tests where a copy or a host fails: no minute between tries
mkdir -p "$T/quickbin"
printf '#!/bin/sh\n[ "$1" = 60 ] || exec /bin/sleep "$@"\n' \
    > "$T/quickbin/sleep"
chmod +x "$T/quickbin/sleep"

# The stub tarball: these scripts, two spec2 and two spec3 "files", a
# STAMP
mkdir -p "$T/pk/remote" "$T/pk/json/spec2" "$T/pk/json/spec3"
cp "$HERE"/*.sh "$T/pk/remote/"
for s in spec2 spec3; do
    echo '{}' > "$T/pk/json/$s/a.json"
    echo '{}' > "$T/pk/json/$s/b.json"
done
printf 'commit stub\nsubject selftest\n' > "$T/pk/STAMP"
(cd "$T/pk" && tar czf "$T/stub.tgz" remote json STAMP) || exit 2

SWR_MACBASE=$T/base
SWR_POLL=1
export SWR_MACBASE SWR_POLL
W=$SWR_MACBASE/swashm-remote

# matrix OUT [ENV=VALUE...]: the stub matrix on "mac", quietly, from
# T/$tgz
tgz=stub.tgz
matrix() {
    local out=$1
    shift
    env SWR_PROFILE=stub SWR_TIMEOUT=60 "$@" \
        sh "$HERE/matrix.sh" -k "$T/$tgz" -o "$T/$out" -e "" -E "" \
        -b Release mac > "$T/$out.log" 2>&1
}
status() { cut -d' ' -f1 "$T/$1/mac/status" 2>/dev/null; }

# 1. A plain run: done, one digest, report passes
matrix run1
check "run1 exits 0" [ $? -eq 0 ]
check "run1 done" [ "$(status run1)" = done ]
check "run1 G-det spec2" \
    grep -q 'G-det spec2: one digest over 1 configurations' \
    "$T/run1/report.txt"
check "run1 G-det spec3" \
    grep -q 'G-det spec3: one digest over 1 configurations' \
    "$T/run1/report.txt"
check "run1 pid is host.sh's" grep -q "STARTED $(cat "$W/pid")" \
    "$T/run1/mac/driver.log"

for s in modes spec3-modes; do
    check "run1 $s" grep -q \
        "${TAB}$s${TAB}ok.*digest=0123456789abcdef canon=fedcba9876543210" \
        "$T/run1/mac/results/summary.tsv"
done
for s in spec2 plain spec3 spec3-plain; do
    check "run1 $s" grep -q "${TAB}$s${TAB}ok${TAB}" \
        "$T/run1/mac/results/summary.tsv"
done
check "run1 spec3 level" grep -q \
    "${TAB}spec3-digest${TAB}ok${TAB}.*args=--level 3.0 --digest" \
    "$T/run1/mac/results/summary.tsv"
check "run1 spec3 files" grep -q "spec3/a.json spec3/b.json" \
    "$T/run1/mac/results/stub-Release.spec3.log"

# 1b. A mode whose digest differs fails the modes steps
for m in --alloc --plain --reenter; do
    matrix run1b SWR_STUB_BADMODE=$m
    check "bad mode $m exits 1" [ $? -eq 1 ]
    for s in modes spec3-modes; do
        check "bad mode $m $s FAIL" grep -q "${TAB}$s${TAB}FAIL" \
            "$T/run1b/mac/results/summary.tsv"
    done
done

# 2. The digest's exit status 77 fails the step and the run
matrix run2 SWR_STUB_RC=77
check "rc=77 exits 1" [ $? -eq 1 ]
for s in digest spec3-digest; do
    check "rc=77 $s FAIL" \
        grep -q "${TAB}$s${TAB}FAIL.*every file unrunnable" \
        "$T/run2/mac/results/summary.tsv"
done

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
while [ ! -s "$T/pids.sleep" ] || [ -d "$W.start" ]; do
    [ $i -lt 60 ] || break
    sleep 1
    i=$((i + 1))
done
hp=$(cat "$W/pid" 2>/dev/null)
check "run4 host.sh up" alive "$hp"
matrix run4b
check "busy" [ "$(status run4b)" = busy ]
check "busy, by its PID" grep -q "start: BUSY $hp\$" "$T/run4b/mac/driver.log"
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

# 4a. A signal ends matrix.sh and its loops, but not the run. SIGTERM
# stands in for Ctrl-C, which a background job here ignores. The loop of
# xp, out of reach here, ended before: its PID may be another program's
# by then, so it must get no signal (kill is a builtin: sh -x shows it).
mkdir -p "$T/awaybin"
printf '#!/bin/sh\necho "no route to host" >&2\nexit 255\n' \
    > "$T/awaybin/ssh"
chmod +x "$T/awaybin/ssh"
rm -f "$T/pids.runner" "$T/pids.sleep"
env PATH="$T/awaybin:$T/quickbin:$PATH" SWR_PROFILE=stub SWR_TIMEOUT=60 \
    SWR_STUB_SLEEP=600 SWR_STUB_PIDS="$T/pids" \
    sh -x "$HERE/matrix.sh" -k "$T/stub.tgz" -o "$T/run4sig" \
    -e "" -E "" -b Release mac xp > "$T/run4sig.log" 2>&1 &
m4=$!
i=0
while [ ! -s "$T/pids.sleep" ] || [ ! -s "$T/run4sig/xp/status" ]; do
    [ $i -lt 60 ] || break
    sleep 1
    i=$((i + 1))
done
sleep 1
loop=$(ps -A -o pid,ppid | awk -v p=$m4 '$2 == p { print $1 }')
check "signal, one loop up" alive "$loop"
kill $m4
wait $m4
check "signal exits 130" [ $? -eq 130 ]
sleep 1
check "signal ends the loop" sh -c '! kill -0 "$1" 2>/dev/null' - "$loop"
check "signal, to that loop alone" \
    [ "$(sed -n 's/^+* kill //p' "$T/run4sig.log" | xargs)" = "$loop" ]
check "signal keeps the run" alive "$(cat "$W/pid")"
sh "$HERE/stop.sh" mac > /dev/null

# 4b. Two runs of two commits at once: the host tests one of them, and
# only that run reports it
printf 'commit other\nsubject selftest\n' > "$T/pk/STAMP"
(cd "$T/pk" && tar czf "$T/other.tgz" remote json STAMP) || exit 2
(matrix run4c SWR_STUB_SLEEP=0.3) &
(tgz=other.tgz; matrix run4d SWR_STUB_SLEEP=0.3) &
wait
check "two at once" [ "$( (status run4c; status run4d) | sort | xargs)" = \
    "busy done" ]
for r in "run4c stub" "run4d other"; do
    set -- $r
    [ "$(status $1)" = done ] || continue
    check "two at once, own commit" \
        grep -q "^stamp: commit $2\$" "$T/$1/mac/results/env.txt"
done
# Another run takes the host as the first one copies its results back,
# and is done before that copy: this cp runs all of it
mkdir -p "$T/latebin"
cat > "$T/latebin/cp" <<EOF
#!/bin/sh
case \$1 in
"$W"/*)
    mkdir "$T/late" 2>/dev/null && PATH="$PATH" sh "$HERE/matrix.sh" \\
        -k "$T/other.tgz" -o "$T/run4other" -e "" -E "" -b Release mac \\
        > "$T/run4other.log" 2>&1 ;;
esac
exec /bin/cp "\$@"
EOF
chmod +x "$T/latebin/cp"
matrix run4late PATH="$T/latebin:$T/quickbin:$PATH"
check "taken before the copy, by a run" [ "$(status run4other)" = done ]
check "taken before the copy: lost" [ "$(status run4late)" = lost ]
check "taken before the copy: nothing" [ ! -d "$T/run4late/mac/results" ]

# 4c. Step by step. No run so far has left its tarball behind. One that
# another run copies between a run's copy and its start isn't the one that
# it starts. One a day old, whose start never came, goes at that start
check "no tarball left" sh -c '! ls "$1"*.tgz 2>/dev/null' - "$W"
. "$HERE/hosts.sh"
(RUN=a; xput mac "$T/stub.tgz"; RUN=b; xput mac "$T/other.tgz")
for r in 20200101-000000-1 20200101-000000-2; do
    (RUN=$r; xput mac "$T/stub.tgz")
done
touch -t 202001010000 "$W-20200101-000000-1.tgz"
out=$(RUN=a BUILDS=Release DIGEST=none SWR_PROFILE=stub
      startscript mac | xsh mac 2>&1)
check "own tarball starts" [ "${out%% *}" = STARTED ]
check "own tarball" grep -q '^commit stub$' "$W/STAMP"
check "tarballs, but a day old" [ "$(cd "$SWR_MACBASE" && echo *.tgz)" = \
    "swashm-remote-20200101-000000-2.tgz swashm-remote-b.tgz" ]
rm -f "$W-20200101-000000-2.tgz"
i=0
while [ ! -f "$W/DONE" ] && [ $i -lt 60 ]; do sleep 1; i=$((i + 1)); done
# Once another run has the directory, the first one neither takes its
# results nor stops it
check "own run DONE" [ "$(RUN=a; pollscript mac | xsh mac)" = DONE ]
out=$(RUN=b BUILDS=Release DIGEST=none SWR_PROFILE=stub SWR_STUB_SLEEP=600
      export SWR_STUB_SLEEP
      startscript mac | xsh mac 2>&1)
hp=${out#STARTED }
check "taken" [ "$(RUN=a; pollscript mac | xsh mac | cut -c1-20)" = \
    "TAKEN by another run" ]
check "taken not fetched" sh -c '. "$1/hosts.sh"; RUN=a
    ! xfetch mac "$2"' - "$HERE" "$T/taken.tgz"
check "taken not stopped" [ "$(RUN=a; stopscript mac | xsh mac)" = \
    "not running" ]
check "taken, the other goes on" alive "$hp"
check "stopped by its own" [ "$(RUN=b; stopscript mac | xsh mac)" = \
    "stopped $hp" ]
# Another start under way is waited out, but not one that died
mkdir "$W.start"
echo junk > "$W.tgz"
out=$(startscript mac | xsh mac 2>&1)
check "BUSY starting" [ "$out" = "BUSY starting" ]
check "BUSY keeps no tarball" [ ! -e "$W.tgz" ]
rm -f "$W/DONE" "$W/pid"
check "poll of a start" [ "$(pollscript mac | xsh mac)" = \
    "RUNNING its start" ]
out=$(sh "$HERE/stop.sh" mac)
check "stop.sh during a start: status" [ $? -eq 1 ]
check "stop.sh during a start" [ "$out" = \
    "mac: starting: try again in a minute" ]
touch -t 202001010000 "$W.start"
out=$(pollscript mac | xsh mac)
check "poll of a dead start" [ "${out%% *}" = DEAD ]
echo junk > "$W.tgz"
out=$(startscript mac | xsh mac 2>&1)
check "dead start" [ "$out" = "UNPACK FAILED" ]
check "bad tarball gone" [ ! -e "$W.tgz" ]
check "start done" [ ! -d "$W.start" ]
# Two starts that find a dead one's directory at once: only one gets it.
# In this rm the first waits for the second, and the second until the
# first has made its own directory
mkdir -p "$T/takebin" "$T/x.start"
touch -t 202001010000 "$T/x.start"
cat > "$T/takebin/rm" <<EOF
#!/bin/sh
if mkdir "$T/take1" 2>/dev/null; then
    i=0
    while [ ! -d "$T/take2" ] && [ \$i -lt 10 ]; do
        sleep 0.1
        i=\$((i + 1))
    done
else
    mkdir "$T/take2"
    sleep 1
fi
exec "/bin/\${0##*/}" "\$@"
EOF
cp "$T/takebin/rm" "$T/takebin/rmdir"
chmod +x "$T/takebin/rm" "$T/takebin/rmdir"
for r in 1 2; do
    (eval "$(procfuncs)"
     PATH="$T/takebin:$PATH"
     claim "$T/x" && : > "$T/took$r") &
done
wait
check "a dead start replaced once" [ "$(ls "$T" | grep -c '^took')" -eq 1 ]
# Another start may have replaced it since the first look: this mkdir
# says so. And one may have died as it did
mkdir -p "$T/lookbin" "$T/y.start" "$T/z.start" "$T/z.start.start"
touch -t 202001010000 "$T/y.start" "$T/z.start" "$T/z.start.start"
cat > "$T/lookbin/mkdir" <<EOF
#!/bin/sh
[ "\$1" = "$T/y.start.start" ] && touch "$T/y.start"
exec /bin/mkdir "\$@"
EOF
chmod +x "$T/lookbin/mkdir"
check "a start replaced meanwhile" sh -c '. "$1/hosts.sh"
    eval "$(procfuncs)"
    PATH="$2/lookbin:$PATH"
    ! claim "$2/y"' - "$HERE" "$T"
check "a start that died replacing one" sh -c '. "$1/hosts.sh"
    eval "$(procfuncs)"
    claim "$2/z" && starting "$2/z" && [ ! -d "$2/z.start.start" ]' - \
    "$HERE" "$T"

# A mkdir that says it made what another did, as uutils' may
mkdir -p "$T/twobin"
printf '#!/bin/sh\n/bin/mkdir "$@" 2>/dev/null\nexit 0\n' > "$T/twobin/mkdir"
chmod +x "$T/twobin/mkdir"
check "one start of two, whatever mkdir says" sh -c '. "$1/hosts.sh"
    eval "$(procfuncs)"
    PATH="$2/twobin:$PATH"
    claim "$2/v" && ! claim "$2/v"' - "$HERE" "$T"

# 4d. stop.sh says so when it could not reach a host
mkdir -p "$T/deadbin"
printf '#!/bin/sh\n[ "$1" = -s ] && exit 255\nexec /bin/sh "$@"\n' \
    > "$T/deadbin/sh"
chmod +x "$T/deadbin/sh"
out=$(PATH="$T/deadbin:$PATH" /bin/sh "$HERE/stop.sh" mac)
check "stop.sh, no answer: status" [ $? -eq 1 ]
check "stop.sh, no answer" [ "$out" = \
    "mac: no answer: its run may go on" ]
sh "$HERE/stop.sh" 2>/dev/null
check "stop.sh, no host: usage" [ $? -eq 2 ]
sh "$HERE/stop.sh" nosuch 2>/dev/null
check "stop.sh, unknown host" [ $? -eq 2 ]

# 4e. The host's shell runs nothing that an option's value holds
for v in "--digest \$(touch '$T/oops')" '`id`' 'a"b' 'a\b'; do
    env SWR_PROFILE=stub SWR_TIMEOUT=60 sh "$HERE/matrix.sh" \
        -k "$T/stub.tgz" -o "$T/run4e" -e "" -E "" -b Release -d "$v" mac \
        > "$T/run4e.log" 2>&1
    check "matrix.sh -d $v: usage" [ $? -eq 2 ]
done
check "matrix.sh -d runs nothing" [ ! -e "$T/oops" ]

# 4f. A results directory that can't be made: nothing is deleted, as
# "$OUT/run" and "$OUT/mac" would be with an empty OUT
mkdir -p "$T/rmbin"
printf '#!/bin/sh\necho "$@" >> "%s"\n' "$T/removed" > "$T/rmbin/rm"
chmod +x "$T/rmbin/rm"
env PATH="$T/rmbin:$PATH" SWR_PROFILE=stub SWR_TIMEOUT=60 \
    sh "$HERE/matrix.sh" -k "$T/stub.tgz" -o /dev/null/x mac \
    > "$T/run4f.log" 2>&1
check "matrix.sh -o, not to be made: status" [ $? -eq 2 ]
check "matrix.sh -o, not to be made" [ ! -e "$T/removed" ]

# 5. A PID reused by another process is neither polled nor killed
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

# 5c. Windows keeps a dead parent's PID in its child, and gives it to a
# new process, here host.sh: such a child is older than host.sh, and
# stopping the run must leave it alone
run=$(sleep 600 > /dev/null 2>&1 & echo $!)
kid=$(sleep 600 > /dev/null 2>&1 & echo $!)
other=$(sleep 600 > /dev/null 2>&1 & echo $!)
mkdir -p "$T/treebin"
cat > "$T/treebin/ps" <<EOF
#!/bin/sh
case "\$*" in
*args*)
    echo "  PID ELAPSED COMMAND"
    echo " $run 0:40 sh remote/host.sh" ;;
*)
    echo "  PID  PPID ELAPSED"
    echo " $other $run 2d03"
    echo " $run 1 0:40"
    echo " $kid $run 0:39" ;;
esac
EOF
chmod +x "$T/treebin/ps"
echo $run > "$W/pid"
out=$(stopscript mac | PATH="$T/treebin:$PATH" xsh mac)
sleep 1
check "tree stopped" [ "$out" = "stopped $run" ]
check "tree host.sh gone" sh -c '! kill -0 "$1" 2>/dev/null' - $run
check "tree child gone" sh -c '! kill -0 "$1" 2>/dev/null' - $kid
check "tree older program alive" alive $other
kill $other 2>/dev/null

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

# 7b. The connection drops as the run starts, so the start command's
# answer is lost, and at the first poll the host still deletes the last
# run's tree: the run is followed all the same
mkdir -p "$T/dropbin" "$T/slowbin"
cat > "$T/dropbin/sh" <<EOF
#!/bin/sh
[ "\$1" = -s ] || exec /bin/sh "\$@"
s=\$(cat)
case \$s in
*"host.sh -j"*)
    (printf '%s\n' "\$s" |
     PATH="$T/slowbin:\$PATH" /bin/sh -s > /dev/null 2>&1 &)
    exit 255 ;;
esac
printf '%s\n' "\$s" | /bin/sh -s
EOF
cat > "$T/slowbin/rm" <<'EOF'
#!/bin/sh
case $* in */swashm-remote) sleep 3 ;; esac
exec /bin/rm "$@"
EOF
chmod +x "$T/dropbin/sh" "$T/slowbin/rm"
matrix run7b PATH="$T/dropbin:$PATH"
check "lost answer exits 0" [ $? -eq 0 ]
check "lost answer done" [ "$(status run7b)" = done ]
check "lost answer polled" grep -q 'mac: its start$' "$T/run7b/mac/driver.log"

# 7c. Results that cannot be copied back, or be unpacked, are not
# reported as a pass
mkdir -p "$T/cpbin" "$T/tarbin"
cat > "$T/cpbin/cp" <<EOF
#!/bin/sh
case \$1 in "$W"/*.tgz) exit 1 ;; esac
exec /bin/cp "\$@"
EOF
cat > "$T/tarbin/tar" <<'EOF'
#!/bin/sh
case " $* " in *fetch.tgz" -C "*) exit 1 ;; esac
exec /usr/bin/tar "$@"
EOF
chmod +x "$T/cpbin/cp" "$T/tarbin/tar"
for d in cpbin tarbin; do
    matrix run7c PATH="$T/$d:$T/quickbin:$PATH"
    check "bad fetch, $d: exits 1" [ $? -eq 1 ]
    check "bad fetch, $d: lost" [ "$(status run7c)" = lost ]
    check "bad fetch, $d: said" \
        grep -q 'fetching results failed' "$T/run7c/mac/driver.log"
done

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
# mkboth DIR HOST D2 D3: a finished host with digests D2 (spec2) and D3
mkboth() {
    mkhost "$1" "$2" done digest ok "$3 lines=1" spec3-digest ok "$4 lines=1"
}
mkhost "$T/r1" mac done
mkhost "$T/r1" xp done
report r1 "mac xp" --digest
check "report: done without results" [ $? -eq 1 ]
mkhost "$T/r2" mac done digest skip x spec3-digest skip x
mkhost "$T/r2" xp done digest skip x spec3-digest skip x
report r2 "mac xp" --digest
check "report: no digest made" [ $? -eq 1 ]
mkboth "$T/r3" mac abc s3
mkhost "$T/r3" xp done digest skip x spec3-digest ok "s3 lines=1"
report r3 "mac xp" --digest
check "report: a host without a digest" [ $? -eq 1 ]
mkboth "$T/r4" mac abc s3
mkboth "$T/r4" xp abc s3
mkhost "$T/r4" ppc unreachable
mkboth "$T/r4" old def s4
report r4 "mac xp ppc" --digest
check "report: pass" [ $? -eq 0 ]
check "report: old host ignored" sh -c '! grep -q "^old" "$1"' - "$T/r4.report"
check "report: unreachable listed" grep -q 'not run on: ppc' "$T/r4.report"
check "report: spec2 G-det" grep -q 'G-det spec2: one digest' "$T/r4.report"
check "report: spec3 G-det" grep -q 'G-det spec3: one digest' "$T/r4.report"
mkboth "$T/r5" mac abc s3
mkboth "$T/r5" xp abd s3
report r5 "mac xp" --digest
check "report: mismatch" [ $? -eq 1 ]
mkhost "$T/r6" mac done digest skip DIGEST=none spec3-digest skip DIGEST=none
report r6 mac none
check "report: digest none" [ $? -eq 0 ]
mkhost "$T/r7" ppc unreachable
report r7 ppc --digest
check "report: nothing compared" [ $? -eq 1 ]
# spec3's G-det on its own: a mismatch, a host without one, none at all
mkboth "$T/r8" mac abc s3
mkboth "$T/r8" xp abc s4
report r8 "mac xp" --digest
check "report: spec3 mismatch" [ $? -eq 1 ]
check "report: spec3 mismatch named" \
    grep -q 'G-det spec3: FAILED, 2 different digests' "$T/r8.report"
mkboth "$T/r9" mac abc s3
mkhost "$T/r9" xp done digest ok "abc lines=1"
report r9 "mac xp" --digest
check "report: a host without spec3" [ $? -eq 1 ]
check "report: a host without spec3 named" \
    grep -q 'FAILED: finished with no digest: xp' "$T/r9.report"
mkhost "$T/r10" mac done digest ok "abc lines=1"
mkhost "$T/r10" xp done digest ok "abc lines=1"
report r10 "mac xp" --digest
check "report: no spec3 at all" [ $? -eq 1 ]
check "report: no spec3 at all named" \
    grep -q 'G-det spec3: FAILED, no digest was made' "$T/r10.report"
# 10. host.sh alone: its PID first, an unknown profile fails
mkdir -p "$T/h10/json/spec2" "$T/h10/json/spec3"
(cd "$T/h10" || exit
 sh "$HERE/host.sh" nosuch > host.log 2>&1 &
 echo $! > bgpid
 wait)
check "host.sh pid" [ "$(cat "$T/h10/pid")" = "$(cat "$T/h10/bgpid")" ]
check "host.sh DONE" [ -f "$T/h10/DONE" ]
check "unknown profile fails" \
    grep -q "profile${TAB}FAIL" "$T/h10/results/summary.tsv"

# 10b. The XP laptop has no CMake, so host.sh has CMakeLists.txt's flags
# by hand: the unconditional ones, and i686's
cm=$HERE/../../CMakeLists.txt
if [ -f "$cm" ]; then
    xp=$(sed -n '/^xpconfig() {/,/^}/p' "$HERE/host.sh" | tr -s ' "\n' ' ')
    n=0
    for f in $(sed -n '/^set(SWASHM_BASEFLAGS$/,/)$/p
                       /^set(SWASHM_WARNINGS /,/)$/p
                       /APPEND SWASHM_BASEFLAGS -msse2/p' "$cm" |
               grep -o -e ' -[^ )]*'); do
        n=$((n + 1))
        case $xp in *" $f "*) ;; *) fail "xp flags lack $f" ;; esac
    done
    check "xp flags compared" [ $n -ge 10 ]         # the lists were found
fi

# 11. hosts.sh: test-hosts.md's directories. The ppc row shares the
# Ubuntu VM with the ubuntu row, so it works in /tmp under a name of
# its own; every script it sends names that directory and tarball.
hostdirs() {
    (. "$HERE/hosts.sh" && hostinfo "$1" && echo "$DEST $BASE $WORK")
}
check "hosts: ubuntu in /tmp" \
    [ "$(hostdirs ubuntu)" = "192.168.64.11 /tmp swashm-remote" ]
check "hosts: ppc in /tmp, apart" \
    [ "$(hostdirs ppc)" = "192.168.64.11 /tmp swashm-remote-ppc" ]
check "hosts: ppc's scripts" sh -c '
    . "$1/hosts.sh" &&
    startscript ppc | grep -q "^W=\"\\\$B/swashm-remote-ppc\"" &&
    startscript ppc | grep -q "swashm-remote-ppc\.tgz" &&
    pollscript ppc | grep -q "^W=\"/tmp/swashm-remote-ppc\"" &&
    stopscript ppc | grep -q "^W=\"/tmp/swashm-remote-ppc\"" &&
    ! { startscript ppc; pollscript ppc; stopscript ppc; } |
        grep -q /var/tmp' sh "$HERE"
check "hosts: rat retired" \
    sh -c '. "$1/hosts.sh" && ! hostinfo rat 2>/dev/null' sh "$HERE"
# The README's per-host table names only profiles that exist
check "README names no rat profile" sh -c '
    ! grep -q "(not rat)" "$1/README.md" &&
    ! grep "^| [^|]* | \`rat\`" "$1/README.md" | grep -q .' sh "$HERE"

echo "remote selftest: $npass passed, $nfail failed"
[ $nfail -eq 0 ]
