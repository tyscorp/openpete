#!/usr/bin/env bash
# Mod textures on terrain: a terrain face whose Tiledef selects colour depth
# 3 (tpage 0x180) with a registered id in the CLUT halfword draws that
# image, on the walked terrain path and in the retained terrain cache.
#
# The instrument is the renderer's own census (OPENPETE_MODTEX_CENSUS=1): the
# walked draw counts the terrain triangles it drew with a registered image,
# the ones whose image was still uploading and the ones it dropped; the
# cache bake counts the triangles it folded onto a mod-texture entry and the
# folds that failed and sent a sector back to the CPU walk. No pixel colour
# is read.
#
# mods/terrain-texture-probe registers a 64x64 checker and, 30 live ticks
# into the level, points one terrain tile at it: per game a tile the pose
# shows (the pose's ground, found by a screen-point triangle pick). Legs,
# all under --lod extended:
#   nomod   no mods: no census count is nonzero (the census itself runs).
#   walked  the probe on the walked path: terrain drawn > 0, dropped 0.
#   cache   the probe with OPENPETE_TERRAIN_CACHE_FORCE=1: bake triangles
#           > 0, fold failures 0, and the cache's own claims_sum 0.
#   control register = false: the faces select an id with no registration;
#           the walked draw drops them (dropped > 0, drawn 0).
# Poses: Spyro 1 Artisans tile 39 at the docs-look freecam pose, VBL 1900;
# Spyro 2 Glimmer tile 22 at the glimmer-32x9-leftedge freecam pose, VBL
# 2473; Spyro 3 Sunrise Spring tile 16 from the level's start, VBL 1900.
#
# Usage: tests/harness/check_mod_terrain_texture.sh [--game SLUG]
# Exit: 0 pass, 1 failures, 64 skip (no binary or disc).
set -uo pipefail

cd "$(dirname "$0")/../.."
# shellcheck source=scripts/lib/game.sh
source scripts/lib/game.sh

GAME="$(pg_parse_game "$@")" || exit 64
pg_resolve "$GAME"
case "$GAME" in
    spyro-1) SLOT=39 FRAME=1900
             POSE=(--skip-to-level artisans
                   --freecam-pose "pos=(84992, 45582, 9948) yaw=1024 pitch=160") ;;
    spyro-2) SLOT=22 FRAME=2473
             POSE=(--skip-to-level glimmer
                   --freecam-pose "pos=(30338, 87973, 7965) yaw=-194 pitch=52") ;;
    spyro-3) SLOT=16 FRAME=1900 POSE=(--skip-to-level sunrise_spring) ;;
    *) echo "[modterr] SKIP: no pose for $GAME"; exit 64 ;;
esac
[ -x "$PG_BIN" ] || { echo "[modterr] SKIP: no binary at $PG_BIN"; exit 64; }
[ -f "$PG_DISC" ] || { echo "[modterr] SKIP: no disc at $PG_DISC"; exit 64; }

WORK="${TMPDIR:-/tmp}/openpete-modterr.$$"
mkdir -p "$WORK"
trap 'rm -rf "${WORK:?}"' EXIT
fail=0
ok()  { printf '[modterr]   PASS: %s\n' "$*"; }
bad() { printf '[modterr]   FAIL: %s\n' "$*"; fail=1; }

for v in on off; do
    mkdir -p "$WORK/mods-$v"
    cp -r mods/terrain-texture-probe "$WORK/mods-$v/terrain-texture-probe"
    rm -rf "${WORK:?}/mods-$v/terrain-texture-probe/.build"
    echo terrain-texture-probe > "$WORK/mods-$v/enabled.txt"
done
printf 'slot = %s\n' "$SLOT" > "$WORK/mods-on/terrain-texture-probe/config.toml"
printf 'slot = %s\nregister = false\n' "$SLOT" > "$WORK/mods-off/terrain-texture-probe/config.toml"
mkdir -p "$WORK/mods-none"
: > "$WORK/mods-none/enabled.txt"

# leg <tag> <mods-dir> [env assignment...]: one capture; the log lands at
# $WORK/<tag>.log.
leg() {
    local tag="$1" md="$2"; shift 2
    local -a PG_CAPTURE_ENV=(OPENPETE_MODTEX_CENSUS=1 "$@")
    local PG_CAPTURE_TIMEOUT=300
    pg_capture "$WORK/$tag.log" "$WORK/$tag-vk.png" -- \
        --mute 1 --vibration 0 --no-card --mods-dir "$md" \
        "${POSE[@]}" --lod extended --screenshot-native-only \
        --screenshot-on-frame "$FRAME" --screenshot-output "$WORK/$tag.png" \
        --frame-limit $((FRAME + 10)) || bad "$tag: run failed (log $WORK/$tag.log)"
}

# field <tag> <line-tag> <key>: the census value, or -1 when absent.
field() {
    local v
    v="$(grep -m1 "^\[modtex\] $2" "$WORK/$1.log" 2>/dev/null | grep -o "$3=[0-9]*" | cut -d= -f2)"
    echo "${v:--1}"
}

leg nomod "$WORK/mods-none"
leg walked "$WORK/mods-on"
leg cache "$WORK/mods-on" OPENPETE_TERRAIN_CACHE_FORCE=1
leg control "$WORK/mods-off"

echo "[modterr] $GAME census (walked drawn/dropped/pending, cache tris/claims):"
for t in nomod walked cache control; do
    printf '[modterr]   %-8s %s/%s/%s  %s/%s\n' "$t" \
        "$(field "$t" walked terrain)" "$(field "$t" walked dropped)" \
        "$(field "$t" walked pending)" "$(field "$t" 'cache bake' tris)" \
        "$(field "$t" 'cache bake' claims)"
done

# The walked line prints once a bpp-32 run reaches the draw, so with no mod
# it is absent (-1); the bake line prints whenever the census is armed.
if [ "$(field nomod walked terrain)" -le 0 ] && [ "$(field nomod walked dropped)" -le 0 ] &&
   [ "$(field nomod 'cache bake' tris)" = 0 ]; then
    ok "no mod: no mod-textured terrain"
else
    bad "no mod: census missing or nonzero"
fi
grep -q "terrain-texture-probe: tile $SLOT selects" "$WORK/walked.log" ||
    bad "walked: the probe never patched the Tiledef"
if [ "$(field walked walked terrain)" -gt 0 ] && [ "$(field walked walked dropped)" = 0 ]; then
    ok "walked: $(field walked walked terrain) terrain triangles drew the mod texture"
else
    bad "walked: terrain $(field walked walked terrain), dropped $(field walked walked dropped)"
fi
claims_sum="$(grep -o 'tercache: bakes=[0-9]* .*claims_sum=[0-9]*' "$WORK/cache.log" | grep -o 'claims_sum=[0-9]*' | head -1 | cut -d= -f2)"
bakes="$(grep -o 'tercache: bakes=[0-9]*' "$WORK/cache.log" | head -1 | cut -d= -f2)"
if [ "${bakes:-0}" -gt 0 ] && [ "$(field cache 'cache bake' tris)" -gt 0 ] &&
   [ "$(field cache 'cache bake' claims)" = 0 ] && [ "${claims_sum:--1}" = 0 ]; then
    ok "cache: $(field cache 'cache bake' tris) triangles folded onto the mod texture, no claim ($bakes bakes)"
else
    bad "cache: bakes ${bakes:-?}, folded $(field cache 'cache bake' tris), fold failures $(field cache 'cache bake' claims), claims_sum ${claims_sum:-?}"
fi
if [ "$(field control walked terrain)" = 0 ] && [ "$(field control walked dropped)" -gt 0 ]; then
    ok "control: $(field control walked dropped) triangles of an unregistered id drew nothing"
else
    bad "control: terrain $(field control walked terrain), dropped $(field control walked dropped)"
fi

echo
[ "$fail" -eq 0 ] && echo "[modterr] ALL GREEN" || echo "[modterr] FAILURES"
exit "$fail"
