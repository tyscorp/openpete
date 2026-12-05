#!/usr/bin/env bash
# check_batch_roles.sh - the thread-role checks of the atexit handlers in
# every mode that exits without openpete_run, which never acquires `sim`.
#
# Run: one headless run per mode: --help, --config-report, --keys-report,
# --compile-mods, --extract-recomp-inputs DIR, --dump-sfx-pack DIR,
# OPENPETE_SURFACE_DUMP, a refused option, a --recomp-module that does not
# exist, and an --ingest of an image that does not exist. Every run sets
# OPENPETE_THREAD_ROLE_FATAL=1, OPENPETE_DISC_TRACE (the disc trace's exit
# handler is registered by the disc identification every mode runs) and
# every census variable that arms an atexit handler.
#
# Instrument: the exit status (a failed role check aborts, 134), the
# `[thread-roles]` messages on stderr (stdout interleaves, so matched
# anywhere in a line), and the OPENPETE_THREAD_ROLE_REPORT
# table, written by the last-run exit handler.
#
# Pass criterion: per mode, the expected exit status, no `[thread-roles]`
# message, and a report whose fails column sums to 0. A mode whose report is
# missing fails, since the report is the proof its exit handlers ran;
# except the surface dump, which scrubs every OPENPETE_* variable before
# its selfcheck parse, the report's path among them, and is judged on its
# exit status and stderr alone.
#
# Verdict line:
#   [batch-roles] modes=<n> failed=<n> verdict=PASS|FAIL
#
# Spyro 1 only: its runtime carries the sfx census --dump-sfx-pack runs.
#
# Usage: tests/harness/check_batch_roles.sh [--build-dir=DIR]
# Exit 0 PASS, 1 FAIL, 64 SKIP (binary or disc missing).
set -u
cd "$(dirname "$0")/../.."
# shellcheck source=scripts/lib/game.sh
source scripts/lib/game.sh

for a in "$@"; do
    case "$a" in
        --build-dir=*) PG_BUILD_DIR="${a#--build-dir=}";;
    esac
done

GAME=spyro-1
pg_resolve "$GAME"

[[ -x "$PG_BIN" && -f "$PG_DISC" ]] ||
    { echo "batch-roles: SKIP (binary or disc missing)"; exit 64; }

OUT="${PG_BUILD_DIR:-build/linux-release}/batch-roles/$GAME"
T="$OUT/files"
mkdir -p "$OUT"
rm -rf "${T:?}"
mkdir -p "$T"

CENSUS=(ARENA_CENSUS ARENA_PAGE_CENSUS AUDIO_FEED_LOG FOV_CENSUS GETLOCP_AB
        GLINT_REBASE_DBG GLOW_REBASE_DBG GTE_CENSUS GTE_PCHIST LATE_CENSUS
        LOAD_CENSUS MATERIAL_STATS MIRROR_CENSUS MOBY_CLERP_CENSUS
        MOBY_POSE_CACHE_REPORT MOBY_SERIAL_CENSUS MOD_LINK_CALLS OFX_CENSUS
        OVERLAY_REBUILD_AB PAD_POLL_CENSUS PARTICLE_PATH_CENSUS PART_REBASE_DBG
        PART_VERTEX_DBG PART_WIDE_CENSUS PORTAL_CLIP_CENSUS PORTAL_PRESENT_CENSUS
        PORTAL_RECT_CHECK RENDER_PROBE RTPS_BOXLOG SNAP_LISTED_CHECK
        SUBTICK_ANCHOR_CHK TERRAIN_AUDIT TERRAIN_DEFER_CENSUS TERRAIN_OCCL_AUDIT
        TERRAIN_TSC_AUDIT TEXPACK_CATCENSUS TRACER_NEAR TRACER_REBASE_DBG
        TSC_VHASH_MEMO_CHECK)
BASE_ENV=("OPENPETE_THREAD_ROLE_FATAL=1" "OPENPETE_GTE_RECORD=$T/gte.bin"
          "OPENPETE_WRITE_CENSUS_OUT=$T/write-census.tsv")
for v in "${CENSUS[@]}"; do BASE_ENV+=("OPENPETE_$v=1"); done
PG_CAPTURE_TIMEOUT=600

modes=0
failed=0
# check_mode NAME WANT_RC REPORT(1|0) [EXTRA_ENV...] -- RUN_ARGS...
check_mode() {
    local name="$1" want="$2" need_report="$3"; shift 3
    local -a extra=()
    while [[ $# -gt 0 && "$1" != "--" ]]; do extra+=("$1"); shift; done
    [[ "${1:-}" == "--" ]] && shift
    local log="$OUT/$name.log" report="$OUT/$name.roles.tsv"
    PG_CAPTURE_ENV=("${BASE_ENV[@]}" "OPENPETE_DISC_TRACE=$OUT/$name.disc.tsv"
                    "OPENPETE_THREAD_ROLE_REPORT=$report" "${extra[@]}")
    local outs="$report"
    [[ "$need_report" == 1 ]] || outs=""
    pg_capture "$log" "$outs" -- "$@" </dev/null >/dev/null 2>&1
    local rc=$?
    # pg_capture returns 1 for a missing report, so the report's presence
    # is checked before the status.
    local lines fails=0 bad="" sites="-"
    lines="$(grep -o '\[thread-roles\]' "$log" 2>/dev/null | wc -l)"
    if [[ -f "$report" ]]; then
        fails="$(awk -F'\t' 'NR > 1 { s += $7 } END { print s + 0 }' "$report")"
        sites=$(($(wc -l <"$report") - 1))
    fi
    [[ "$need_report" == 1 && ! -f "$report" ]] && bad="no role report"
    [[ -z "$bad" && "$rc" != "$want" ]] && bad="exit $rc, want $want"
    [[ -z "$bad" && "$lines" != 0 ]] && bad="$lines [thread-roles] lines"
    [[ -z "$bad" && "$fails" != 0 ]] && bad="$fails failed checks in the report"
    modes=$((modes + 1))
    if [[ -n "$bad" ]]; then
        failed=$((failed + 1))
        echo "batch-roles: $name FAIL: $bad (see $log)"
        grep -o '\[thread-roles\].*' "$log" | sed 's/^/    /'
    else
        echo "batch-roles: $name ok (exit $rc, report sites $sites)"
    fi
}

check_mode help 0 1 -- --help
check_mode config-report 0 1 -- --config-report
check_mode keys-report 0 1 -- --keys-report
check_mode compile-mods 0 1 -- --compile-mods
check_mode extract-recomp-inputs 0 1 -- --extract-recomp-inputs "$T/carve"
check_mode dump-sfx-pack 0 1 -- --dump-sfx-pack "$T/sfx"
check_mode surface-dump 0 0 "OPENPETE_SURFACE_DUMP=$T/surface.json" --
check_mode refused-option 3 1 -- --no-such-option
check_mode missing-module 1 1 -- --recomp-module "$T/missing-module.so"
check_mode missing-ingest 3 1 -- --ingest "$T/missing.cue"

echo "[batch-roles] modes=$modes failed=$failed" \
     "verdict=$([[ $failed == 0 ]] && echo PASS || echo FAIL)"
[[ $failed == 0 ]]
