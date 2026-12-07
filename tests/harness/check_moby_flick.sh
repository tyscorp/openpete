#!/usr/bin/env bash
# check_moby_flick.sh - sub-tick presence of every moby kind: a moby the
# native view draws on consecutive presents stays drawn on every present
# between them.
#
# The defect class is a moby drawn on the sub-tick presents before and after a
# run of one to three presents and absent on that run: the presents show it,
# drop it for an interval and show it again, where neither tick it lies
# between left it undrawn. A static moby the extended-LOD reveal draws before
# the game's cull does is the class's first member: the tick the cull starts
# drawing it changes its record, and a store that restamps the record as a
# spawn makes the late switch drop it from the interval's presents.
#
# Instrument (stderr), one line per drawn moby per present:
#   [moby-screen vbl=<v>] leg=inter ... m=<moby> cls=<class> ...
# for an animated moby (OPENPETE_MOBY_POSTRACE_CLS=0xFFFF), and
#   [late-moby vbl=<key> leg=inter a=<alpha> src=... pass=<pass>] m=<moby>:<serial> k=<key> cls=<class> ...
# for a record of the regular, specular, shaded or simple pass
# (OPENPETE_LATE_TRACE=lo:hi; the simple pass prints it only while the
# postrace variable keeps its projection in place), and the capture line
# `wrote intermediate alpha=<a> ... target=<key>` that closes each present. A
# capture counts the [late-moby] lines of its own key and alpha, since the
# canonical presents between captures print theirs too. One run per row
# captures the intermediate presents lo .. hi step 2 at alpha 0.5 under
# OPENPETE_MOBY_OCCLUSION=0, so the occlusion cull's own per-present verdicts
# are not counted.
#
# Input: games/<slug>/corpus/moby-flick-corpus.manifest, rows
#   <name> | <lo>-<hi> | drawn=<n> [flick=<n>] [lod=original|extended] [| <launch>]
# where <name> is a movie under games/<slug>/bk2 (with its .bk2 suffix) or a
# label for a movie-less row, whose <launch> field then carries the scene
# (--skip-to-level, --freecam-path or --freecam-pose); <launch> tokens are
# split as in the presentation corpus (pg_split_launch: KEY=VALUE is an
# environment entry, any other token an argument). lod= defaults to original.
#
# A gap is a handover, not a flick, when on each of its captures another moby
# of the class is drawn that neither capture bracketing the gap draws: one
# object whose record alternates between moby slots (Spyro 1's HUD text).
#
# Pass criterion, per row: every capture lo .. hi present; flicks at or below
# flick= (default 0). VACUOUS (exit 1) when the moby-presents drawn are below
# drawn=.
#
# Verdict line per row:
#   [moby-flick] game=<g> row=<name> captures=<n> mobys=<n> drawn=<n>
#                flicks=<n> handovers=<n> max=<n> verdict=PASS|FAIL|VACUOUS
# preceded by one `flick key=<k> m=<moby> cls=<class> absent=<n>` line per
# flick, keyed by its first absent capture.
#
# Usage: tests/harness/check_moby_flick.sh [--game SLUG] [--build-dir=DIR]
#                                          [--filter=SUBSTR]
# Exit 0 PASS, 1 FAIL or VACUOUS or a missing corpus manifest, 64 SKIP
# (binary, disc, bk2 or python3 missing).
set -u
cd "$(dirname "$0")/../.."
# shellcheck source=scripts/lib/game.sh
source scripts/lib/game.sh

FILTER=""
for a in "$@"; do
    case "$a" in
        --build-dir=*) PG_BUILD_DIR="${a#--build-dir=}";;
        --filter=*) FILTER="${a#--filter=}";;
    esac
done

GAME="$(pg_parse_game "$@")" || exit 64
pg_resolve "$GAME"

MANIFEST="$(pg_corpus_manifest "$GAME" moby-flick-corpus.manifest)"
pg_manifest "$MANIFEST" line
[[ -x "$PG_BIN" && -f "$PG_DISC" ]] ||
    { echo "moby-flick: SKIP (binary or disc missing)"; exit 64; }
python3 -c '' 2>/dev/null || { echo "moby-flick: SKIP (python3 missing)"; exit 64; }

OUT="${PG_BUILD_DIR:-build/linux-release}/moby-flick/$GAME"
mkdir -p "$OUT"

fail=0 rows=0
while IFS= read -r line; do
    line="${line%%#*}"
    [[ -n "${line// /}" ]] || continue
    IFS='|' read -r name span keys launch <<<"$line"
    name="${name// /}"; span="${span// /}"
    [[ -z "$FILTER" || "$name" == *"$FILTER"* ]] || continue
    pg_split_launch "${launch:-}"
    src=()
    if [[ "$name" == *.bk2 ]]; then
        movie="$PG_BK2_DIR/$name"
        [[ -f "$movie" ]] || { echo "moby-flick: SKIP ($movie missing)"; exit 64; }
        src=(--bk2 "$movie")
    fi
    lo="${span%-*}"; hi="${span#*-}"
    if (( (hi - lo) % 2 != 0 || hi < lo )); then
        echo "moby-flick: FAIL (row $name $span: not lo-hi with hi = lo + 2k)"; exit 1
    fi
    if (( (hi - lo) / 2 + 1 > 64 )); then
        echo "moby-flick: FAIL (row $name $span: more than 64 captures)"; exit 1
    fi
    lod=original
    for tok in $keys; do [[ "$tok" == lod=* ]] && lod="${tok#lod=}"; done
    rows=$((rows + 1))
    tag="${name%.bk2}-$lod-$lo-$hi"
    vbls=()
    for ((f = lo; f <= hi; f += 2)); do vbls+=("$f"); done
    csv="$(IFS=,; echo "${vbls[*]}")"
    dir="$OUT/$tag" log="$OUT/$tag.log"
    mkdir -p "$dir"
    find "${dir:?}" -maxdepth 1 -name '*.png' -delete
    PG_CAPTURE_TIMEOUT=900
    PG_CAPTURE_ENV=(OPENPETE_MOBY_POSTRACE_CLS=0xFFFF OPENPETE_LATE_TRACE="$lo:$hi"
                    OPENPETE_MOBY_OCCLUSION=0 OPENPETE_INTERMEDIATE_ALPHA=0.5 "${ROW_ENV[@]}")
    rc=0
    pg_capture "$log" "$dir/i__$hi-vk.png" -- \
        --renderer vk --mute 1 --aspect 4:3 --lod "$lod" "${src[@]}" "${ROW_ARGS[@]}" \
        --screenshot-native-only --screenshot-intermediate-on-frame "$csv" \
        --screenshot-output "$dir/i__{n}.png" --frame-limit $((hi + 10)) </dev/null || rc=$?
    PG_CAPTURE_ENV=()
    if (( rc )) || [[ ! -s "$log" ]]; then
        echo "moby-flick: FAIL (row $name $span: run rc=$rc; see $log)"
        fail=1; continue
    fi
    python3 tests/harness/moby_flick_check.py "$log" "$GAME" "$name" "$lo" "$hi" "$keys" || fail=1
done <"$MANIFEST"

(( rows > 0 )) || { echo "moby-flick: FAIL (no rows in $MANIFEST)"; exit 1; }
exit "$fail"
