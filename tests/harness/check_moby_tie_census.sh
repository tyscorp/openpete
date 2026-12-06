#!/usr/bin/env bash
# check_moby_tie_census.sh - the moby tie test's coincidence search stays
# sub-quadratic, and its verdicts equal the bucket walk's.
#
# moby_tie_coincident (games/common/renderer/moby.c) tests each opaque keyed
# moby face against the earlier kept faces of its world bucket that the
# screen-cell index lists in the face's cells. The bucket walk, which tests
# every earlier kept face of the bucket, is quadratic in faces per bucket.
#
# Instrument: OPENPETE_MOBY_TIE_CENSUS. Every 30 scenes it prints
#   [moby-tie-census openpete_frame=<n>] scenes=30 faces=<per scene>
#       visits=<per scene> max_visits=<one scene's most> hits=<per scene>
#       capped=<per scene> us=<per scene> clock_us=<per scene> mismatch=<n>
# Mode 2 searches by the index and counts the faces whose verdict differs
# from the bucket walk's (mismatch). Mode 3 searches by the bucket walk.
#
# Row: Spyro 3 Starfish Reef, loaded with --skip-to-level and the player
# posed where the camera looks down on 28 instances of moby class 0x226 in
# seven world buckets (about 2000 kept faces per scene from openpete_frame
# 1080 to 1236). Headless to VBL 1820; a native screenshot at VBL 1810
# keeps the native extraction running.
#
# Legs and pass:
#   index  mode 2: every census line's max_visits at most the bound, no
#          mismatch, and a line with at least 1500 faces and a match per
#          scene (engaged).
#   walk   mode 3: some census line's max_visits above the bound (the bound
#          separates the bucket walk from the index).
#
# Usage: tests/harness/check_moby_tie_census.sh [--out DIR] [--bound N]
#   --bound  most faces one scene's searches may test (default 20000; the
#            index tests about 7000, the bucket walk about 2.1 million)
#   OPENPETE_BIN selects another binary.
# Exit: 0 = PASS, 2 = FAIL (a bound or mismatch failure, a vacuous leg, or a
#       failed run), 64 = SKIP (binary or disc missing).
set -uo pipefail
export OPENPETE_VIBRATION=0   # unattended runs (scripts/fences/rumble_guard.py)

cd "$(dirname "$0")/../.."
# shellcheck source=scripts/presentation-game.sh
source scripts/presentation-game.sh
# shellcheck source=scripts/lib/sandbox.sh
source scripts/lib/sandbox.sh

OUT="build/moby-tie-census" BOUND=20000
while (( $# )); do
  case "$1" in
    --out) OUT="$2"; shift 2;;
    --out=*) OUT="${1#--out=}"; shift;;
    --bound) BOUND="$2"; shift 2;;
    --bound=*) BOUND="${1#--bound=}"; shift;;
    -h|--help) sed -n '2,/^$/p' "$0" | sed 's/^# \{0,1\}//'; exit 64;;
    *) echo "check_moby_tie_census: unknown argument '$1'" >&2; exit 64;;
  esac
done
mkdir -p "$OUT"

GAME=spyro-3 LEVEL=starfish_reef POSE="40605,144519,10625"
pg_resolve "$GAME" || exit 64
[[ -x "$PG_BIN" ]] || { echo "[moby-tie-census] SKIP: no binary at $PG_BIN"; exit 64; }
[[ -f "$PG_DISC" ]] || { echo "[moby-tie-census] SKIP: no disc at $PG_DISC"; exit 64; }

# Run one leg and print its census lines' summary:
#   <lines> <worst max_visits> <mismatch sum> <engaged lines>
# args: leg mode
run_leg() {
  local leg="$1" mode="$2"
  local log="$OUT/$leg.log" shot="$OUT/$leg.png"
  rm -f "$log" "$shot"
  OPENPETE_SANDBOX="$(op_sandbox_run_root)" OPENPETE_MOBY_TIE_CENSUS="$mode" \
    timeout -k 10 600 "$PG_BIN" --game "$GAME" --headless --no-config --disc "$PG_DISC" \
      --disc-cache 0 --renderer vk --mute 1 --aspect 4:3 --lod original --no-card \
      "${PG_RUN_ARGS[@]}" --skip-to-level "$LEVEL" --player-pose "$POSE" \
      --screenshot-native-only --screenshot-on-frame 1810 --screenshot-output "$shot" \
      --frame-limit 1820 > "$log" 2>&1
  local rc=$?
  (( rc == 0 )) || { echo "[moby-tie-census] $leg: FAIL (exit $rc; log $log)" >&2; return 1; }
  awk '/^\[moby-tie-census /{
         n++
         for (i = 1; i <= NF; i++) { split($i, kv, "="); v[kv[1]] = kv[2] }
         if (v["max_visits"] + 0 > worst) worst = v["max_visits"] + 0
         mis += v["mismatch"]
         if (v["faces"] + 0 >= 1500 && v["hits"] + 0 > 0) eng++
       }
       END { printf "%d %d %d %d\n", n, worst, mis, eng }' "$log"
}

fail=0
if read -r lines worst mis eng < <(run_leg index 2); then
  summary="lines=$lines worst_max_visits=$worst bound=$BOUND mismatch=$mis engaged_lines=$eng"
  if (( lines == 0 || eng == 0 )); then
    echo "[moby-tie-census] index: FAIL (VACUOUS: no census line with 1500 faces and a match; $summary)"; fail=1
  elif (( worst > BOUND || mis > 0 )); then
    echo "[moby-tie-census] index: FAIL ($summary)"; fail=1
  else
    echo "[moby-tie-census] index: PASS ($summary)"
  fi
else
  fail=1
fi
if read -r lines worst mis eng < <(run_leg walk 3); then
  summary="lines=$lines worst_max_visits=$worst bound=$BOUND"
  if (( worst > BOUND )); then
    echo "[moby-tie-census] walk: PASS (the bound separates the bucket walk; $summary)"
  else
    echo "[moby-tie-census] walk: FAIL (the bucket walk stays within the bound; $summary)"; fail=1
  fi
else
  fail=1
fi
(( fail )) && { echo "verdict: FAIL"; exit 2; }
echo "verdict: PASS"
