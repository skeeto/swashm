# hosts.sh: the matrix's hosts and how to reach them (§9.6)
#
# Sourced by matrix.sh and stop.sh. hostinfo NAME sets, for one host:
#   DEST      ssh destination, or "local" for this Mac
#   SHELLCMD  the remote command that reads a script on stdin
#   PREFIX    shell lines the scripts start with (biron's PATH)
#   BASE      the host's temporary directory, as its shell spells it
#   SCPDIR    the same directory as scp addresses it
#   WORK      the run's name: the work directory is BASE/WORK; two
#             profiles on one host (ubuntu, ppc) need different names
#   TARBALL   the tarball's name in BASE, WORK-RUN.tgz
#   JOBS      parallel jobs for host.sh
#   GROUP     "mac" for hosts on this Mac's cores (run in sequence)
#   DETACH    1: the start command returns at once and host.sh runs on
#             alone; 0: the start command waits for host.sh
#   POLL, TIMEOUT, FAILMAX, TRIES
#             seconds between polls, seconds before giving up, failed
#             polls in a row before giving up, attempts per copy;
#             SWR_POLL, SWR_TIMEOUT and SWR_DETACH, when set, override
#             POLL, TIMEOUT and DETACH for every host, and SWR_PROFILE
#             the profile host.sh runs (selftest.sh); SWR_WORKSUFFIX,
#             when set, is appended to every WORK, so that two
#             milestones' runs on one host keep apart (M9: "-m9")
# Edit this file when a host's address or toolchain changes
# (~/.claude/test-hosts.md is the authority).
#
# RUN names one run of matrix.sh, which sets it. Another run may want the
# same host at any time, so each copies its tarball under a name of its
# own, and the work directory's file "run" says whose it is, as WORK.start's
# does while a start is under way. With RUN empty (stop.sh), any run will
# do.
#
# This is free and unencumbered software released into the public domain.

RUN=

SSHOPTS="-o BatchMode=yes -o ConnectTimeout=20 -o ServerAliveInterval=30
         -o ServerAliveCountMax=6"

hostinfo() {
    PREFIX=
    SHELLCMD="sh -s"
    POLL=30
    FAILMAX=20
    TRIES=3
    GROUP=own
    DETACH=1
    WORK=swashm-remote
    case $1 in
    mac)
        DEST=local
        BASE=${SWR_MACBASE:-${TMPDIR:-/tmp}}
        BASE=${BASE%/}
        SCPDIR=$BASE
        JOBS=6
        GROUP=mac
        TIMEOUT=14400 ;;
    ubuntu)
        DEST=192.168.64.11
        BASE=/tmp
        SCPDIR=/tmp
        JOBS=6
        GROUP=mac
        TIMEOUT=14400 ;;
    win)
        # The user's own sshd; its shell is already w64devkit's sh
        DEST=192.168.64.6
        BASE='$TMP'
        SCPDIR=AppData/Local/Temp
        JOBS=6
        GROUP=mac
        TIMEOUT=21600 ;;
    biron)
        # OpenSSH with a cmd.exe login: the script form of test-hosts.md
        DEST=biron.local
        SHELLCMD='w64devkit\bin\sh.exe -l -s'
        PREFIX='export PATH="$HOME/w64devkit/bin:$PATH"'
        # Whether Win32-OpenSSH lets a background job outlive the session
        # is untested, so the start command stays until host.sh ends.
        BASE='$TMP'
        SCPDIR=AppData/Local/Temp
        JOBS=12
        DETACH=0
        TIMEOUT=14400 ;;
    ppc)
        # ppc32 big-endian on the Ubuntu VM: its cross GCC and qemu-ppc.
        # In /tmp, as test-hosts.md says, under a name of its own so
        # that its work directory is not the ubuntu row's.
        DEST=192.168.64.11
        BASE=/tmp
        SCPDIR=/tmp
        WORK=swashm-remote-ppc
        JOBS=6
        GROUP=mac
        TIMEOUT=14400 ;;
    rat)
        # Retired: the ppc host does its work on the Ubuntu VM
        echo "hosts.sh: rat.local is retired; use the ppc host" >&2
        return 1 ;;
    xp)
        # One core on Wi-Fi: stalls of a minute or two are normal
        DEST=192.168.1.106
        BASE='$TMP'
        SCPDIR=/C:/DOCUME~1/wellons/LOCALS~1/Temp
        JOBS=1
        POLL=120
        FAILMAX=15
        TRIES=6
        TIMEOUT=43200 ;;
    *)
        return 1 ;;
    esac
    # selftest.sh's overrides, for every host
    POLL=${SWR_POLL:-$POLL}
    TIMEOUT=${SWR_TIMEOUT:-$TIMEOUT}
    DETACH=${SWR_DETACH:-$DETACH}
    WORK=$WORK${SWR_WORKSUFFIX-}
    TARBALL=$WORK${RUN:+-$RUN}.tgz
}

# retry N CMD...: run CMD up to N times, a minute apart
retry() {
    local n=$1 i=1
    shift
    while :; do
        "$@" && return 0
        [ $i -ge "$n" ] && return 1
        i=$((i + 1))
        sleep 60
    done
}

# xsh HOST: run the script on stdin in the host's shell
xsh() {
    hostinfo "$1"
    if [ "$DEST" = local ]; then
        # A pipe, never a file: bash -s with a seekable stdin loses its
        # place in the script when a background job forks
        cat | sh -s
    else
        ssh $SSHOPTS "$DEST" "$SHELLCMD"
    fi
}

# xreach HOST: does the host answer?
xreach() {
    echo 'echo ok' | xsh "$1" | grep -q '^ok'
}

# xput HOST FILE: copy the tarball to BASE/TARBALL
xput() {
    hostinfo "$1"
    if [ "$DEST" = local ]; then
        mkdir -p "$SCPDIR" && cp "$2" "$SCPDIR/$TARBALL"
    else
        scp -q $SSHOPTS "$2" "$DEST:$SCPDIR/$TARBALL"
    fi
}

# xfetch HOST FILE: bundle this run's results and host.log, copy it here
xfetch() {
    hostinfo "$1"
    { echo "$PREFIX"; procfuncs; cat <<EOF; } | xsh "$1" || return 1
cd "$BASE/$WORK" && ours . "$RUN" && tar czf "$RUN.tgz" results host.log
EOF
    if [ "$DEST" = local ]; then
        cp "$SCPDIR/$WORK/$RUN.tgz" "$2"
    else
        scp -q $SSHOPTS "$DEST:$SCPDIR/$WORK/$RUN.tgz" "$2"
    fi
}

# procfuncs: shell functions for the control scripts, which run on the
# hosts. Every host's ps (procps, macOS, busybox-w32) takes "-A -o".
#   age FILE    prints how long ago FILE was last written, in seconds
#   ours W RUN  succeeds if W is RUN's work directory, or RUN is empty;
#               likewise W.start, for the start under way
#   starting W  succeeds if a start into W is under way: it holds the
#               directory W.start. A start that died leaves that behind,
#               so it counts for 15 minutes, longer than any start takes.
#   take D      makes the directory D, for one of two at once. mkdir
#               alone doesn't do: uutils' (0.10, Ubuntu 26.04) may tell
#               both that they made it. So the shell makes a file in it,
#               which only one can under set -C.
#   claim W     takes W.start, or fails if a start is under way: only
#               one of two starts at once gets W. If both find a dead
#               one's W.start there, the later could remove what the
#               earlier has just made in its place. So replacing it needs
#               a claim too, on W.start itself, and a second look.
#   hostpid W   prints the PID in W/pid if that process is still the
#               run's host.sh, else fails. host.sh writes its own $$
#               there first thing: busybox-w32's $! names the
#               forkshell, a process between the shell and host.sh
#               that may exit while host.sh runs on (the XP laptop).
#               Windows soon reuses a PID, so a PID alone proves
#               nothing: its process must show "remote/host.sh" in its
#               arguments, or, where busybox's ps can't read them (the
#               win and biron shell, unabashed, shows as "sh.exe"), be
#               an sh.exe at least as old as W/pid, as a process that
#               took a dead host.sh's PID can't be. busybox writes a
#               long etime as 1h05 or 2d03, which counts here as the
#               most it may mean.
#   killtree P  kills P, then every process under it, as listed before
#               the kill: on XP, kill -9 ends one process, not its
#               children. A process older than its parent is not its
#               child: Windows keeps the PID of a parent that has
#               exited, and gives that PID to a new process, so any
#               program whose parent is gone (Explorer, always) may
#               seem to be under P.
procfuncs() {
    cat <<'EOF'
SECS='
    function secs(e,  a, b, n, i, s, d) {
        if (e ~ /d/) {
            split(e, a, "d")
            return a[1]*86400 + a[2]*3600 + 3599
        }
        if (e ~ /h/) {
            split(e, a, "h")
            return a[1]*3600 + a[2]*60 + 59
        }
        d = 0
        if (split(e, a, "-") == 2) { d = a[1]; e = a[2] }
        n = split(e, b, ":")
        s = 0
        for (i = 1; i <= n; i++) s = s*60 + b[i]
        return d*86400 + s
    }'
age() {
    t=$(date -r "$1" +%s 2>/dev/null || stat -f %m "$1" 2>/dev/null) &&
        echo $(( $(date +%s) - t ))
}
ours() {
    [ -z "$2" ] || [ "$(cat "$1/run" 2>/dev/null)" = "$2" ]
}
starting() {
    a=$(age "$1.start") && [ "$a" -le 900 ]
}
take() {
    mkdir "$1" 2>/dev/null && (set -C; : > "$1/taken") 2>/dev/null
}
claim() {
    take "$1.start" && return 0
    starting "$1" && return 1
    claim "$1.start" || return 1
    ! starting "$1" && rm -rf "$1.start" && take "$1.start"
    set -- "$1" $?
    rm -rf "$1.start.start"
    return $2
}
hostpid() {
    p=$(cat "$1/pid" 2>/dev/null) && [ -n "$p" ] || return 1
    a=$(age "$1/pid") || return 1
    ps -A -o pid,etime,args 2>/dev/null |
        awk -v p="$p" -v age="$a" "$SECS"'
            $1 != p { next }
            / remote\/host\.sh( |$)/ { f = 1 }
            $3 == "sh.exe" && NF == 3 && secs($2) + 1 >= age { f = 1 }
            END { exit !f }' &&
    echo "$p"
}
killtree() {
    kill -9 $(ps -A -o pid,ppid,etime 2>/dev/null | awk -v r="$1" "$SECS"'
        NR > 1 && $1 != $2 {
            kid[$2] = kid[$2] " " $1
            age[$1] = secs($3)
        }
        END {
            q = r
            while (q != "") {
                n = split(q, a, " ")
                q = ""
                for (i = 1; i <= n; i++) {
                    if (seen[a[i]]++) continue
                    print a[i]
                    m = split(kid[a[i]], k, " ")
                    for (j = 1; j <= m; j++)
                        if (age[k[j]] <= age[a[i]] + 1) q = q " " k[j]
                }
            }
        }') 2>/dev/null
}
EOF
}

# startscript HOST: unpack the tarball in a fresh work directory and
# start host.sh detached; prints STARTED and host.sh's own PID once
# host.sh has recorded it. Refuses while a host.sh runs there, or
# another start is under way (BUSY). Whatever happens it deletes its
# tarball, and also any a day old: those whose start never came, since
# the connection was lost or matrix.sh stopped after the copy.
# Uses matrix.sh's JOBS, BUILDS, EXPECT, EXPECT3 and DIGEST.
startscript() {
    hostinfo "$1"
    echo "$PREFIX"
    procfuncs
    cat <<EOF
B="$BASE"
W="\$B/$WORK"
T="\$B/$TARBALL"
if ! claim "\$W"; then
    rm -f "\$T"
    echo "BUSY starting"
    exit 3
fi
echo "$RUN" > "\$W.start/run"
if [ ! -f "\$W/DONE" ] && p=\$(hostpid "\$W"); then
    rm -rf "\$T" "\$W.start"
    echo "BUSY \$p"
    exit 3
fi
for f in "\$B/$WORK"-[0-9]*.tgz; do
    a=\$(age "\$f") && [ "\$a" -gt 86400 ] && rm -f "\$f"
done
rm -rf "\$W" && mkdir -p "\$W" && cd "\$W" && echo "$RUN" > run &&
    tar xzf "\$T" 2>unpack.log && rm -f "\$T" ||
    { rm -rf "\$T" "\$W.start"; echo "UNPACK FAILED"; exit 4; }
sh remote/host.sh -j "$JOBS" -b "$BUILDS" -e "$EXPECT" -E "$EXPECT3" \\
    -d "$DIGEST" \\
    ${SWR_PROFILE:-$1} \\
    > host.log 2>&1 < /dev/null &
i=0
while [ ! -s pid ] && [ \$i -lt 120 ]; do
    sleep 1
    i=\$((i + 1))
done
rm -rf "\$W.start"
if [ -s pid ]; then
    echo "STARTED \$(cat pid)"
else
    echo "NOPID: host.sh recorded no PID"
    exit 5
fi
EOF
    if [ "$DETACH" = 0 ]; then
        echo 'wait'
    fi
}

# pollscript HOST: prints DONE, RUNNING and the last progress line, or
# that the start is under way, DEAD (no DONE and no host.sh) with the end
# of host.log, or TAKEN when the work directory isn't this run's: it is
# another's by now, or the start never came. The start comes first, since
# W names the last run until the start has deleted that one's tree. DONE
# is checked again after the PID: host.sh may write it and exit between.
pollscript() {
    hostinfo "$1"
    echo "$PREFIX"
    procfuncs
    cat <<EOF
W="$BASE/$WORK"
if starting "\$W" && ours "\$W.start" "$RUN"; then
    echo "RUNNING its start"
elif ! ours "\$W" "$RUN"; then
    echo "TAKEN by another run, or never started"
elif [ -f "\$W/DONE" ]; then
    echo DONE
elif hostpid "\$W" >/dev/null; then
    echo "RUNNING \$(tail -1 "\$W/results/progress" 2>/dev/null)"
elif [ -f "\$W/DONE" ]; then
    echo DONE
else
    echo "DEAD \$(tail -3 "\$W/host.log" 2>/dev/null | tr '\n' ' ')"
fi
EOF
}

# stopscript HOST: if the run's host.sh still runs, kill it and the
# processes under it; prints "stopped PID", "not running", or "starting"
# while a start is under way, whose host.sh isn't up yet
stopscript() {
    hostinfo "$1"
    echo "$PREFIX"
    procfuncs
    cat <<EOF
W="$BASE/$WORK"
if ours "\$W" "$RUN" && [ ! -f "\$W/DONE" ] && p=\$(hostpid "\$W"); then
    killtree "\$p"
    echo "stopped \$p"
elif starting "\$W" && ours "\$W.start" "$RUN"; then
    echo "starting: try again in a minute"
else
    echo "not running"
fi
EOF
}
