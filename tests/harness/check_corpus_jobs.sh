#!/usr/bin/env bash
#
# check_corpus_jobs.sh - the corpus memory admission
# (scripts/lib/corpus_jobs_default.sh), without a game process.
#
# Classification: cj_leg_mib prices a leg from its game, --lod and the
# launch tokens that follow it (a later --lod, --lod=, --no-lod; the last
# OPENPETE_TERRAIN_CACHE_FORCE among the environment and the tokens), and
# falls back to the class's dearest game for an unknown game and to
# CJ_LEG_PEAK_MIB for an unknown LOD mode.
#
# Admission: jobs of known prices are queued through cj_admit under a budget
# and a core cap; each job writes its start and end time. The interval
# record proves that the running prices never summed past the budget (a lone
# job excepted), that the core cap held, that two or more jobs ran at once
# (the queue was not serialised) and that memory held a start back
# (engagement).
#
# Exit 0 pass, 1 fail.
set -u
cd "$(dirname "${BASH_SOURCE[0]}")/../.." || exit 1
# shellcheck source=scripts/lib/corpus_jobs_default.sh
source scripts/lib/corpus_jobs_default.sh

fail=0
expect() {  # label want got
    if [[ "$2" == "$3" ]]; then echo "  ok   $1 = $3"
    else echo "  FAIL $1: want $2, got $3"; fail=1; fi
}

echo "[corpus-jobs] classification"
unset OPENPETE_TERRAIN_CACHE_FORCE
# Distinct synthetic prices, so every class and game is told apart whatever
# the measured table holds.
CJ_PEAK_MIB=(
    [spyro-1:original:walk]=11 [spyro-1:extended:walk]=12
    [spyro-1:original:cache]=13 [spyro-1:extended:cache]=14
    [spyro-2:original:walk]=21 [spyro-2:extended:walk]=22
    [spyro-2:original:cache]=23 [spyro-2:extended:cache]=24
    [spyro-3:original:walk]=31 [spyro-3:extended:walk]=32
    [spyro-3:original:cache]=33 [spyro-3:extended:cache]=34
)
CJ_LEG_PEAK_MIB=99
w1="${CJ_PEAK_MIB[spyro-1:original:walk]}" x1="${CJ_PEAK_MIB[spyro-1:extended:walk]}"
c1="${CJ_PEAK_MIB[spyro-1:original:cache]}" xc1="${CJ_PEAK_MIB[spyro-1:extended:cache]}"
expect "original, no tokens" "$w1" "$(cj_leg_mib spyro-1 original "")"
expect "extended, no tokens" "$x1" "$(cj_leg_mib spyro-1 extended "")"
expect "row forces the cache" "$c1" "$(cj_leg_mib spyro-1 original "--no-card OPENPETE_TERRAIN_CACHE_FORCE=1 OPENPETE_TC_BAKE_BUDGET_US=off")"
expect "force=0 is the walk" "$w1" "$(cj_leg_mib spyro-1 original "OPENPETE_TERRAIN_CACHE_FORCE=0")"
expect "force empty is the walk" "$w1" "$(cj_leg_mib spyro-1 original "OPENPETE_TERRAIN_CACHE_FORCE=")"
expect "row --lod extended" "$x1" "$(cj_leg_mib spyro-1 original "--skip-to-level artisans --lod extended")"
expect "row --lod=extended" "$x1" "$(cj_leg_mib spyro-1 original "--lod=extended")"
expect "row --no-lod" "$xc1" "$(cj_leg_mib spyro-1 original "--no-lod OPENPETE_TERRAIN_CACHE_FORCE=yes")"
expect "row name ignored" "$w1" "$(cj_leg_mib spyro-1 original "docs:tcforce@lodext")"
expect "environment forces" "$c1" "$(OPENPETE_TERRAIN_CACHE_FORCE=1 cj_leg_mib spyro-1 original "")"
expect "row overrides environment" "$w1" "$(OPENPETE_TERRAIN_CACHE_FORCE=1 cj_leg_mib spyro-1 original "OPENPETE_TERRAIN_CACHE_FORCE=0")"
expect "game keys the price" 22 "$(cj_leg_mib spyro-2 extended "")"
expect "unknown game: dearest game" 34 "$(cj_leg_mib spyro-9 extended "OPENPETE_TERRAIN_CACHE_FORCE=1")"
expect "unknown LOD: dearest class" "$CJ_LEG_PEAK_MIB" "$(cj_leg_mib spyro-1 sideways "")"
expect "budget" 6144 "$(cj_mem_budget_mib $(( 8 * 1024 * 1024 )))"
expect "budget floor" 0 "$(cj_mem_budget_mib 1024)"

echo "[corpus-jobs] admission"
log="$(mktemp -t check-corpus-jobs.XXXXXX)"
trap 'rm -f "${log:?}"' EXIT
CORPUS_JOBS=3 CJ_BUDGET_MIB=1000
job() {  # mib
    local t0="$EPOCHREALTIME"
    sleep 0.4
    echo "$t0 $EPOCHREALTIME $1" >>"$log"
}
for mib in 600 300 600 300 100 900 100 100 1500 200; do
    cj_admit "$mib"
    job "$mib" &
    cj_admitted "$!" "$mib"
done
wait
read -r maxsum maxn alone < <(awk '
    { s[NR] = $1; e[NR] = $2; m[NR] = $3 }
    END {
        for (i = 1; i <= NR; i++) {
            sum = 0; n = 0
            for (j = 1; j <= NR; j++) if (s[j] <= s[i] && e[j] > s[i]) { sum += m[j]; n++ }
            if (n > 1 && sum > ms) ms = sum
            if (n > mn) mn = n
            if (m[i] > 1000 && n == 1) al++
        }
        print ms + 0, mn + 0, al + 0
    }' "$log")
expect "jobs recorded" 10 "$(wc -l <"$log")"
(( maxsum <= CJ_BUDGET_MIB )) && echo "  ok   shared running sum $maxsum <= $CJ_BUDGET_MIB" ||
    { echo "  FAIL shared running sum $maxsum > $CJ_BUDGET_MIB"; fail=1; }
(( maxn >= 2 && maxn <= CORPUS_JOBS )) && echo "  ok   concurrency peaked at $maxn of $CORPUS_JOBS" ||
    { echo "  FAIL concurrency peaked at $maxn (want 2..$CORPUS_JOBS)"; fail=1; }
expect "over-budget job ran alone" 1 "$alone"
(( _cj_held > 0 )) && echo "  ok   memory held $_cj_held start(s)" ||
    { echo "  FAIL memory held no start (admission not engaged)"; fail=1; }
cj_admission_note

(( fail )) && { echo "[corpus-jobs] FAIL"; exit 1; }
echo "[corpus-jobs] PASS"
