#!/bin/sh
# stop.sh: stop a host's matrix run, by the PID host.sh recorded
#
#   tools/remote/stop.sh HOST...
#
# Kills the run's host.sh (its PID in BASE/swashm-remote/pid, written
# by host.sh itself) and the processes under it, such as a compiler or
# runner, and nothing else: on the XP laptop only processes the scripts
# started may be stopped, and only by PID (~/.claude/test-hosts.md).
# Before it kills, it checks that the PID is still a host.sh, since
# Windows soon reuses a PID. Stop matrix.sh itself on this Mac first
# (Ctrl-C), or it sees the run dead and fetches what there is.
#
# This is free and unencumbered software released into the public domain.

HERE=$(cd "$(dirname "$0")" && pwd)
. "$HERE/hosts.sh"
for h in "$@"; do
    hostinfo "$h" || { echo "stop.sh: unknown host: $h" >&2; continue; }
    stopscript "$h" | xsh "$h" | sed "s/^/$h: /"
done
