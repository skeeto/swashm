#!/bin/sh
# report.sh: summarize a matrix run and compare its digests (G-det)
#
#   tools/remote/report.sh DIR
#
# DIR is matrix.sh's results directory: DIR/run (this run's hosts and
# digest arguments), and DIR/HOST/status and DIR/HOST/results/
# summary.tsv for each host. Only the hosts DIR/run names count, so a
# reused DIR's leftovers don't; without DIR/run (an older run), every
# DIR/HOST with a status. Prints each host's status and steps, every
# step that failed, and the digest comparisons: G-det (§9.7) holds for
# a suite when every digest made of it is the same, on every host and
# configuration. The suites are spec2 (host.sh's digest step) and,
# from M6, spec3 (spec3-digest), each compared on its own.
#
# Exit status 0 only when every host finished with its results and
# every step ok or skipped, and, unless the run's digest was "none",
# every finished host made a digest of each suite and they all agree,
# suite by suite. A host that was unreachable makes nothing fail, but
# it is listed, and so is the gap it leaves in G-det; a suite that no
# host made a digest of fails, so G-det never passes vacuously (and a
# run from before M6, without spec3, fails it).
#
# This is free and unencumbered software released into the public domain.

DIR=${1:?usage: report.sh DIR}
rc=0
TAB=$(printf '\t')

HOSTS=
DIGEST=--digest
if [ -f "$DIR/run" ]; then
    HOSTS=$(sed -n 's/^hosts: //p' "$DIR/run")
    DIGEST=$(sed -n 's/^digest: //p' "$DIR/run")
else
    for d in "$DIR"/*/; do
        [ -f "$d/status" ] && HOSTS="$HOSTS $(basename "$d")"
    done
fi

# allsteps: the summary.tsv lines of this run's hosts
allsteps() {
    for h in $HOSTS; do
        [ -f "$DIR/$h/results/summary.tsv" ] &&
            cat "$DIR/$h/results/summary.tsv"
    done
}

if [ -f "$DIR/STAMP" ]; then
    sed -n 's/^commit /commit: /p; s/^subject /subject: /p' "$DIR/STAMP"
fi
echo
echo "host     status       seconds  steps ok/failed/skipped"
finished=
for h in $HOSTS; do
    d=$DIR/$h
    if [ -f "$d/status" ]; then
        set -- $(cat "$d/status")
    else
        set -- missing ""
    fi
    s=$d/results/summary.tsv
    note=
    if [ -f "$s" ]; then
        nok=$(awk -F"$TAB" '$4 == "ok"' "$s" | wc -l | tr -d ' ')
        nfail=$(awk -F"$TAB" '$4 == "FAIL"' "$s" | wc -l | tr -d ' ')
        nskip=$(awk -F"$TAB" '$4 == "skip"' "$s" | wc -l | tr -d ' ')
    else
        nok=0 nfail=0 nskip=0
        [ "$1" = done ] && note="  FAILED: no results"
    fi
    printf '%-8s %-12s %7s  %s/%s/%s%s\n' \
           "$h" "$1" "$2" "$nok" "$nfail" "$nskip" "$note"
    case $1 in
    done) [ "$nfail" -eq 0 ] && [ -z "$note" ] || rc=1
          finished="$finished $h" ;;
    unreachable) ;;
    *) rc=1 ;;
    esac
done

echo
echo "steps (host config step status seconds detail):"
allsteps | awk -F"$TAB" '{ printf "  %-7s %-14s %-12s %-4s %6s  %s\n",
                           $1, $2, $3, $4, $5, $6 }'

fails=$(allsteps | awk -F"$TAB" '$4 == "FAIL"')
if [ -n "$fails" ]; then
    echo
    echo "FAILED:"
    echo "$fails" |
        awk -F"$TAB" '{ printf "  %s %s %s: %s\n", $1, $2, $3, $6 }'
fi


# gdet SUITE STEP: G-det over SUITE, from the ok STEP steps, the first
# word of whose detail is the digest; sets rc=1 when it fails
gdet() {
    local suite=$1 step=$2 digests n hosts configs h nodigest= missing=
    digests=$(allsteps | awk -F"$TAB" -v s="$step" '$3 == s && $4 == "ok" {
                                       split($6, w, " "); print w[1], $1, $2 }')
    if [ -z "$digests" ]; then
        rc=1
        echo "G-det $suite: FAILED, no digest was made"
        return
    fi
    n=$(echo "$digests" | awk '{ print $1 }' | sort -u | wc -l | tr -d ' ')
    hosts=$(echo "$digests" | awk '{ print $2 }' | sort -u | tr '\n' ' ')
    configs=$(echo "$digests" | wc -l | tr -d ' ')
    if [ "$n" -eq 1 ]; then
        echo "G-det $suite: one digest over $configs configurations on:" \
             "$hosts"
        echo "  $(echo "$digests" | awk 'NR == 1 { print $1 }')"
    else
        rc=1
        echo "G-det $suite: FAILED, $n different digests:"
        echo "$digests" | sort | awk '{ printf "  %s  %s %s\n", $1, $2, $3 }'
    fi
    for h in $finished; do
        awk -F"$TAB" -v s="$step" '$3 == s && $4 == "ok" { f = 1 }
                                  END { exit !f }' \
            "$DIR/$h/results/summary.tsv" 2>/dev/null ||
            nodigest="$nodigest $h"
    done
    if [ -n "$nodigest" ]; then
        rc=1
        echo "  FAILED: finished with no digest:$nodigest"
    fi
    for h in $HOSTS; do
        case " $hosts $nodigest " in
        *" $h "*) ;;
        *) missing="$missing $h" ;;
        esac
    done
    if [ -n "$missing" ]; then
        echo "  not run on:$missing"
    fi
}

echo
if [ "$DIGEST" = none ]; then
    echo "G-det: not checked (digest none)"
else
    gdet spec2 digest
    gdet spec3 spec3-digest
fi
exit $rc
