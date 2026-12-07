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
# step that failed, and the digest comparison: G-det (§9.7) holds when
# every digest made is the same, on every host and configuration.
#
# Exit status 0 only when every host finished with its results and
# every step ok or skipped, and, unless the run's digest was "none",
# every finished host made a digest and they all agree. A host that was
# unreachable makes nothing fail, but it is listed, and so is the gap
# it leaves in G-det; a run that compared no digest at all fails.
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
nodigest=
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
        ndig=$(awk -F"$TAB" '$3 == "digest" && $4 == "ok"' "$s" |
               wc -l | tr -d ' ')
    else
        nok=0 nfail=0 nskip=0 ndig=0
        [ "$1" = done ] && note="  FAILED: no results"
    fi
    printf '%-8s %-12s %7s  %s/%s/%s%s\n' \
           "$h" "$1" "$2" "$nok" "$nfail" "$nskip" "$note"
    case $1 in
    done) [ "$nfail" -eq 0 ] && [ -z "$note" ] || rc=1
          [ "$ndig" -eq 0 ] && nodigest="$nodigest $h" ;;
    unreachable) ;;
    *) rc=1 ;;
    esac
done

echo
echo "steps (host config step status seconds detail):"
allsteps | awk -F"$TAB" '{ printf "  %-7s %-14s %-8s %-4s %6s  %s\n",
                           $1, $2, $3, $4, $5, $6 }'

fails=$(allsteps | awk -F"$TAB" '$4 == "FAIL"')
if [ -n "$fails" ]; then
    echo
    echo "FAILED:"
    echo "$fails" |
        awk -F"$TAB" '{ printf "  %s %s %s: %s\n", $1, $2, $3, $6 }'
fi

# G-det: the first word of each ok digest step's detail is its digest
echo
digests=$(allsteps | awk -F"$TAB" '$3 == "digest" && $4 == "ok" {
                                   split($6, w, " "); print w[1], $1, $2 }')
if [ "$DIGEST" = none ]; then
    echo "G-det: not checked (digest none)"
elif [ -z "$digests" ]; then
    rc=1
    echo "G-det: FAILED, no digest was made"
else
    n=$(echo "$digests" | awk '{ print $1 }' | sort -u | wc -l | tr -d ' ')
    hosts=$(echo "$digests" | awk '{ print $2 }' | sort -u | tr '\n' ' ')
    configs=$(echo "$digests" | wc -l | tr -d ' ')
    if [ "$n" -eq 1 ]; then
        echo "G-det: one digest over $configs configurations on: $hosts"
        echo "  $(echo "$digests" | awk 'NR == 1 { print $1 }')"
    else
        rc=1
        echo "G-det: FAILED, $n different digests:"
        echo "$digests" | sort | awk '{ printf "  %s  %s %s\n", $1, $2, $3 }'
    fi
    if [ -n "$nodigest" ]; then
        rc=1
        echo "  FAILED: finished with no digest:$nodigest"
    fi
    missing=
    for h in $HOSTS; do
        case " $hosts $nodigest " in
        *" $h "*) ;;
        *) missing="$missing $h" ;;
        esac
    done
    if [ -n "$missing" ]; then
        echo "  not run on:$missing"
    fi
fi
exit $rc
