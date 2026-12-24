#!/bin/sh
# matrix.sh: run the six-host matrix (§9.6) from this Mac
#
#   tools/remote/matrix.sh [options] [HOST...]
#
# Packs the tree once (pack.sh), copies the tarball to each host with
# scp, starts host.sh there detached, polls until it finishes, copies
# its logs back and reports (report.sh), including the digest
# comparison of G-det. HOSTs are profile names, by default all six:
#
#   mac     this Mac, locally          clang 23, GCC 16
#   ubuntu  192.168.64.11 (UTM VM)     gcc, clang
#   win     192.168.64.6 (UTM VM)      w64devkit GCC 16, x86-64 emulated
#   biron   biron.local                w64devkit GCC 16 (cmd.exe login)
#   ppc     192.168.64.11 (UTM VM)     ppc32 GCC 15 cross, qemu-ppc
#   xp      192.168.1.106              w64devkit GCC 16, i686, no CMake
#
# Options:
#   -o DIR      results directory (default: $TMPDIR/swashm-matrix/STAMP,
#               a new one)
#   -r REV      the commit to test (default HEAD)
#   -w          test the working tree's tracked files instead of a commit
#   -k TGZ      reuse a tarball from an earlier pack.sh, packing nothing
#   -s DIR      the spec2 .wast tree (pack.sh's default otherwise)
#   -t DIR      the spec3 .wast tree (likewise)
#   -b BUILDS   build types (default "Debug Release")
#   -e N        spec2 runs must pass exactly N commands (default 52893,
#               the 148 files of G-spec2; "" for no check)
#   -E N        spec3 runs likewise (default 63887, the 258 files, gc/'s
#               17 included since M11's integration; "" for no check)
#   -d DIGEST   the digest step's runner arguments (host.sh): default
#               --digest; "none" skips the step
#
# Scheduling: the Mac and its two VMs share the Mac's cores with the
# fuzz campaigns, so mac, ubuntu, ppc and win run one after another
# with 6 jobs each. biron and xp are machines of their own and run
# alongside. A host that doesn't answer is recorded as unreachable and
# skipped: a VM that is down is for the user to start (never a script),
# and the others need the network.
#
# Each host's results land in DIR/HOST: status (one word: done, dead,
# timeout, lost, busy, unreachable, and the seconds), driver.log (this
# script's events) and results/ (host.sh's summary.tsv, env.txt and
# logs). DIR/run names this run's hosts and digest, so that report.sh
# ignores a host left in a reused DIR by an earlier run. A run past
# its host's TIMEOUT is stopped there (stop.sh's way), and its results
# so far fetched; so is biron's, whose start command stays open. A
# host whose results could not be fetched is "lost". Two runs may go at
# once: a host takes one of them, the other finds it "busy", and a run
# never reports what another one tested (RUN, hosts.sh). Ctrl-C ends
# this script, but no run that it started. The rules of
# ~/.claude/test-hosts.md hold throughout: scp only, never an archive
# piped into a remote shell (only the small control scripts go on
# stdin), work in each host's temporary directory, never touch a VM's
# power state, and on the XP laptop stop nothing but the processes of
# the run this script started, by PID (stop.sh).
#
# This is free and unencumbered software released into the public domain.

HERE=$(cd "$(dirname "$0")" && pwd)
OUT=
REV=
WORKTREE=0
TGZ=
SPEC2=
SPEC3=
BUILDS="Debug Release"
EXPECT=52893
EXPECT3=63887
DIGEST=--digest
while getopts o:r:wk:s:t:b:e:E:d: opt; do
    case $opt in
    o) OUT=$OPTARG ;;
    r) REV=$OPTARG ;;
    w) WORKTREE=1 ;;
    k) TGZ=$OPTARG ;;
    s) SPEC2=$OPTARG ;;
    t) SPEC3=$OPTARG ;;
    b) BUILDS=$OPTARG ;;
    e) EXPECT=$OPTARG ;;
    E) EXPECT3=$OPTARG ;;
    d) DIGEST=$OPTARG ;;
    *) sed -n '3,33s/^# \{0,1\}//p' "$0" >&2; exit 2 ;;
    esac
done
shift $((OPTIND - 1))
# These end up between double quotes in a script for the host's shell
case $BUILDS$EXPECT$EXPECT3$DIGEST in
*[\"\$\`\\]*)
    echo 'matrix.sh: no ", $, ` or \ in -b, -d, -e or -E' >&2
    exit 2 ;;
esac
HOSTS=${*:-mac ubuntu ppc win biron xp}

. "$HERE/hosts.sh"
for h in $HOSTS; do
    hostinfo "$h" || { echo "matrix.sh: unknown host: $h" >&2; exit 2; }
done

STAMP=$(date '+%Y%m%d-%H%M%S')
RUN=$STAMP-$$
if [ -z "$OUT" ]; then
    OUT=${TMPDIR:-/tmp}/swashm-matrix/$STAMP
    mkdir -p "$(dirname "$OUT")"
    mkdir "$OUT" 2>/dev/null || OUT=$OUT-$$     # a run of the same second
fi
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd) || exit 2

log() { echo "$(date '+%H:%M:%S') $*" | tee -a "$OUT/matrix.log"; }

# A reused DIR: this run's hosts only, and never an old tarball
rm -f "$OUT/run" "$OUT/report.txt" "$OUT/pack.rc"
printf 'hosts: %s\ndigest: %s\n' "$(echo $HOSTS)" "$DIGEST" > "$OUT/run"

if [ -z "$TGZ" ]; then
    TGZ=$OUT/swashm-remote.tgz
    rm -f "$TGZ"
    set --
    [ -n "$REV" ] && set -- "$@" -r "$REV"
    [ $WORKTREE -eq 1 ] && set -- "$@" -w
    [ -n "$SPEC2" ] && set -- "$@" -s "$SPEC2"
    [ -n "$SPEC3" ] && set -- "$@" -t "$SPEC3"
    t=$(date +%s)
    log "packing"
    { sh "$HERE/pack.sh" "$@" "$TGZ"; echo $? > "$OUT/pack.rc"; } 2>&1 |
        tee -a "$OUT/matrix.log"
    if [ "$(cat "$OUT/pack.rc" 2>/dev/null)" != 0 ] || [ ! -f "$TGZ" ]; then
        log "pack failed"
        exit 1
    fi
    log "packed in $(( $(date +%s) - t ))s"
fi
TGZ=$(cd "$(dirname "$TGZ")" && pwd)/$(basename "$TGZ")
tar -xOzf "$TGZ" STAMP > "$OUT/STAMP"
log "testing $(head -1 "$OUT/STAMP") on: $HOSTS"
log "results in $OUT"

# runhost HOST: the whole cycle for one host; its status file last
runhost() {
    local h=$1 d t0 out st n fails state= spid= i last=
    hostinfo "$h"
    d=$OUT/$h
    rm -rf "$d"
    mkdir -p "$d"
    t0=$(date +%s)
    hlog() { echo "$(date '+%H:%M:%S') $h: $*" | tee -a "$d/driver.log"; }
    finish() {
        echo "$1 $(( $(date +%s) - t0 ))" > "$d/status"
        hlog "$1 after $(( $(date +%s) - t0 ))s"
    }

    if ! retry "$TRIES" xreach "$h" > "$d/reach.log" 2>&1; then
        hlog "unreachable: $(tail -1 "$d/reach.log")"
        finish unreachable
        return
    fi
    hlog "copying $(wc -c < "$TGZ" | tr -d ' ') bytes"
    if ! retry "$TRIES" xput "$h" "$TGZ" >> "$d/driver.log" 2>&1; then
        hlog "copy failed"
        finish lost
        return
    fi

    startscript "$h" > "$d/start.sh"
    if [ "$DETACH" = 0 ]; then
        # The start command stays until host.sh ends: hold it in the
        # background, so that the deadline below still holds
        hostinfo "$h"
        if [ "$DEST" = local ]; then
            cat "$d/start.sh" | sh -s > "$d/start.out" 2>&1 &
        else
            ssh $SSHOPTS "$DEST" "$SHELLCMD" \
                < "$d/start.sh" > "$d/start.out" 2>&1 &
        fi
        spid=$!
        while kill -0 $spid 2>/dev/null &&
              ! grep -qE 'STARTED|BUSY|FAILED|NOPID' "$d/start.out" &&
              [ $(( $(date +%s) - t0 )) -le "$TIMEOUT" ]; do
            sleep 1
        done
        out=$(cat "$d/start.out")
    else
        out=$(xsh "$h" < "$d/start.sh" 2>&1)
    fi
    hlog "start: $out"
    # No answer means that the connection was lost, perhaps after the
    # start was: only polls can tell
    case $out in
    *STARTED*) ;;
    *BUSY*) state=busy ;;
    *FAILED*|*NOPID*) state=dead ;;
    esac
    if [ -n "$state" ]; then
        endstart
        finish "$state"
        return
    fi

    fails=0
    while :; do
        if [ $(( $(date +%s) - t0 )) -gt "$TIMEOUT" ]; then
            state=timeout
            break
        fi
        sleep "$POLL"
        # The status line alone: a login shell's stderr (biron's
        # .profile) comes first or after, as ssh's channels fall
        if out=$(pollscript "$h" | xsh "$h" 2>"$d/poll.err"); then
            fails=0
        else
            fails=$((fails + 1))
        fi
        st=$(echo "$out" | grep -E '^(DONE|DEAD|RUNNING|TAKEN)' | tail -1)
        case $st in
        DONE*) state="done"; break ;;
        DEAD*) state=dead; hlog "$st"; break ;;
        TAKEN*) state=lost; hlog "$st"; break ;;
        RUNNING*)
            n=${st#RUNNING }
            [ "$n" != "$last" ] && hlog "$n"
            last=$n ;;
        *)
            hlog "poll: $(cat "$d/poll.err") $out"
            if [ $fails -ge "$FAILMAX" ]; then
                state=lost
                break
            fi ;;
        esac
    done

    if [ "$state" = timeout ]; then
        hlog "stopping: $(stopscript "$h" | xsh "$h" 2>/dev/null | tail -1)"
    fi
    endstart
    if [ "${st#TAKEN}" != "$st" ]; then
        finish "$state"
        return
    fi
    if retry "$TRIES" xfetch "$h" "$d/fetch.tgz" >> "$d/driver.log" 2>&1 &&
       tar -xzf "$d/fetch.tgz" -C "$d"; then
        rm -f "$d/fetch.tgz"
    else
        hlog "fetching results failed"
        [ "$state" = done ] && state=lost
    fi
    finish "$state"
}

# endstart: a held start command (DETACH=0) ends with host.sh, or with
# ssh's keepalive if the host is gone; give it 5 minutes, then close it
endstart() {
    [ -n "$spid" ] || return 0
    i=0
    while kill -0 $spid 2>/dev/null && [ $i -lt 300 ]; do
        sleep 1
        i=$((i + 1))
    done
    if kill -0 $spid 2>/dev/null; then
        hlog "closing the start command"
        kill $spid
    fi
    wait $spid 2>/dev/null
    spid=
}

# Hosts on the Mac's cores in sequence, the rest in parallel. A script's
# background jobs ignore Ctrl-C, so it is passed on to them: they would
# poll on, unseen, for hours. Only to those that still run, by ps this
# script's children: the PID of one that has ended may be another
# program's by now.
loops=
interrupted() {
    trap - INT TERM HUP
    for p in $loops; do
        [ "$(ps -o ppid= -p "$p" | tr -d ' ')" = $$ ] && kill "$p"
    done
    wait $loops 2>/dev/null
    log "stopped; runs on the hosts go on: stop one with stop.sh HOST"
    exit 130
}
trap interrupted INT TERM HUP
macgroup=
for h in $HOSTS; do
    hostinfo "$h"
    if [ "$GROUP" = mac ]; then
        macgroup="$macgroup $h"
    else
        runhost "$h" &
        loops="$loops $!"
    fi
done
if [ -n "$macgroup" ]; then
    (for h in $macgroup; do runhost "$h"; done) &
    loops="$loops $!"
fi
wait
trap - INT TERM HUP

log "all hosts finished"
sh "$HERE/report.sh" "$OUT" > "$OUT/report.txt"
rc=$?
cat "$OUT/report.txt"
exit $rc
