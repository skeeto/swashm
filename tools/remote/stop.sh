#!/bin/sh
# stop.sh: stop a host's matrix run, by the PID host.sh recorded
#
#   tools/remote/stop.sh HOST...
#
# Kills the run's host.sh (its PID in BASE/WORK/pid, written
# by host.sh itself) and the processes under it, such as a compiler or
# runner, and nothing else: on the XP laptop only processes the scripts
# started may be stopped, and only by PID (~/.claude/test-hosts.md).
# Before it kills, it checks that the PID is still a host.sh, since
# Windows soon reuses a PID. Stop matrix.sh itself on this Mac first
# (Ctrl-C), or it sees the run dead and fetches what there is.
#
# Exit status: 0 when every host answered, whether or not a run was going
# there; 1 when a run may go on, since a host didn't answer, or was just
# starting one, whose host.sh isn't up yet; 2 for a usage error.
#
# This is free and unencumbered software released into the public domain.

HERE=$(cd "$(dirname "$0")" && pwd)
. "$HERE/hosts.sh"
[ $# -gt 0 ] || { echo "usage: stop.sh HOST..." >&2; exit 2; }
rc=0
for h in "$@"; do
    hostinfo "$h" || { echo "stop.sh: unknown host: $h" >&2; exit 2; }
done
for h in "$@"; do
    if out=$(stopscript "$h" | xsh "$h") && [ -n "$out" ]; then
        echo "$out" | sed "s/^/$h: /"
        case $out in *starting:*) rc=1 ;; esac
    else
        echo "$h: no answer: its run may go on"
        rc=1
    fi
done
exit $rc
