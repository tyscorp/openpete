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
#   blend   (Spyro 2) the probe with the three texel alpha classes at
#           abr = 0 ((B+F)/2) and at abr = 3 (B+F/4), each walked
#           (--terrain-cache 0) and cache-forced, both at
#           --vertex-precision subpixel: each pair must match pixel for
#           pixel, the cache-against-walk tolerance of
#           check_cache_walk_ab.sh's rows (0 differing pixels); the two
#           walked captures must differ (the rate reaches the image). Spyro 3's
#           tile 16 is the start's whole ground, whose blended faces
#           overlap; there the walked and cached composites of overlapping
#           blended terrain differ with stock textures as well, so the leg
#           would measure that and not the texel rule.
#   capacity (Spyro 1) the fold's growth: a texture pack dumped from the
#           level and upscaled 4x, with the probe's ids = 2048 (every
#           Tiledef entry of tiles 0 on taking the next id) at an overview
#           pose, cache forced. The fold must hold more entries than the
#           former fixed table (416), grow its atlas at least once, never
#           fill its table, leave no sector claimed for a fold failure at
#           the last walk, and leave no mod-textured terrain to the walked
#           path at the capture.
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
        "${POSE[@]}" --lod extended --screenshot-native-only "${LEG_ARGS[@]}" \
        --screenshot-on-frame "$FRAME" --screenshot-output "$WORK/$tag.png" \
        --frame-limit $((FRAME + 10)) || bad "$tag: run failed (log $WORK/$tag.log)"
}

# field <tag> <line-tag> <key>: the census value, or -1 when absent.
field() {
    local v
    v="$(grep -m1 "^\[modtex\] $2" "$WORK/$1.log" 2>/dev/null | grep -o "$3=[0-9]*" | cut -d= -f2)"
    echo "${v:--1}"
}

LEG_ARGS=()
leg nomod "$WORK/mods-none"
leg walked "$WORK/mods-on"
leg cache "$WORK/mods-on" OPENPETE_TERRAIN_CACHE_FORCE=1
leg control "$WORK/mods-off"

# capacity_legs: the dump run and the capacity run (Spyro 1 only); the
# capacity log lands at $WORK/capacity.log.
OVERVIEW="pos=(70000, 50000, 60000) yaw=1024 pitch=600"
capacity_legs() {
    mkdir -p "$WORK/mods-cap" "$WORK/pack1" "$WORK/pack4"
    cp -r mods/terrain-texture-probe "$WORK/mods-cap/terrain-texture-probe"
    rm -rf "${WORK:?}/mods-cap/terrain-texture-probe/.build"
    echo terrain-texture-probe > "$WORK/mods-cap/enabled.txt"
    printf 'slot = 0\nids = 2048\n' > "$WORK/mods-cap/terrain-texture-probe/config.toml"
    local -a PG_CAPTURE_ENV=("OPENPETE_TEXPACK_DUMP_DIR=$WORK/pack1")
    local PG_CAPTURE_TIMEOUT=300
    pg_capture "$WORK/dump.log" "$WORK/dump-vk.png" -- \
        --mute 1 --vibration 0 --no-card --mods-dir "$WORK/mods-none" \
        --skip-to-level artisans --freecam-pose "$OVERVIEW" --lod extended \
        --screenshot-native-only --screenshot-on-frame "$FRAME" \
        --screenshot-output "$WORK/dump.png" --frame-limit $((FRAME + 10)) ||
        bad "dump: run failed (log $WORK/dump.log)"
    python3 - "$WORK/pack1" "$WORK/pack4" <<'PY' || bad "pack: upscale failed"
import os, sys
from PIL import Image
src, dst = sys.argv[1], sys.argv[2]
for f in os.listdir(src):
    if f.endswith(".png"):
        im = Image.open(os.path.join(src, f))
        im.resize((im.width * 4, im.height * 4), Image.NEAREST).save(os.path.join(dst, f))
PY
    PG_CAPTURE_ENV=(OPENPETE_MODTEX_CENSUS=1 OPENPETE_TERRAIN_CACHE_FORCE=1
                    OPENPETE_TERRAIN_GPU_CENSUS=1)
    pg_capture "$WORK/capacity.log" "$WORK/capacity-vk.png" -- \
        --mute 1 --vibration 0 --no-card --mods-dir "$WORK/mods-cap" \
        --texpack-dir "$WORK/pack4" \
        --skip-to-level artisans --freecam-pose "$OVERVIEW" --lod extended \
        --screenshot-native-only --screenshot-on-frame "$FRAME" \
        --screenshot-output "$WORK/capacity.png" --frame-limit $((FRAME + 10)) ||
        bad "capacity: run failed (log $WORK/capacity.log)"
}
[ "$GAME" = spyro-1 ] && capacity_legs

# blend_legs <abr>: the walked and cache-forced captures of alpha-class
# faces blended at rate <abr> (Spyro 2); logs at $WORK/bwalk<abr>.log and
# $WORK/bcache<abr>.log.
blend_legs() {
    local abr="$1" md="$WORK/mods-blend$1"
    mkdir -p "$md"
    cp -r mods/terrain-texture-probe "$md/terrain-texture-probe"
    rm -rf "${md:?}/terrain-texture-probe/.build"
    echo terrain-texture-probe > "$md/enabled.txt"
    printf 'slot = %s\nabr = %s\nalpha = true\n' "$SLOT" "$abr" > "$md/terrain-texture-probe/config.toml"
    LEG_ARGS=(--vertex-precision subpixel --terrain-cache 0)
    leg "bwalk$abr" "$md"
    LEG_ARGS=(--vertex-precision subpixel)
    leg "bcache$abr" "$md" OPENPETE_TERRAIN_CACHE_FORCE=1
    LEG_ARGS=()
}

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

if [ "$GAME" = spyro-2 ]; then
    for abr in 0 3; do
        blend_legs "$abr"
        nd="$(python3 - "$WORK/bwalk$abr-vk.png" "$WORK/bcache$abr-vk.png" <<'PY'
import sys
from PIL import Image, ImageChops
a = Image.open(sys.argv[1]).convert("RGB")
b = Image.open(sys.argv[2]).convert("RGB")
d = ImageChops.difference(a, b)
print(sum(1 for p in d.getdata() if max(p) > 0))
PY
)"
        bw="$(field "bwalk$abr" walked terrain)" bt="$(field "bcache$abr" 'cache bake' tris)"
        echo "[modterr]   blend abr=$abr walked=$bw cache=$bt differing_pixels=${nd:-?}"
        if [ "$bw" -gt 0 ] && [ "$bt" -gt 0 ] && [ "${nd:--1}" = 0 ]; then
            ok "blend abr=$abr: walked and cached blended faces match pixel for pixel"
        else
            bad "blend abr=$abr: walked $bw, cached $bt triangles, ${nd:-?} differing pixels"
        fi
    done
    # Engaged control: the rate reaches the image, so the two walked
    # captures differ.
    nr="$(python3 - "$WORK/bwalk0-vk.png" "$WORK/bwalk3-vk.png" <<'PY'
import sys
from PIL import Image, ImageChops
d = ImageChops.difference(Image.open(sys.argv[1]).convert("RGB"), Image.open(sys.argv[2]).convert("RGB"))
print(sum(1 for p in d.getdata() if max(p) > 0))
PY
)"
    if [ "${nr:-0}" -gt 0 ]; then
        ok "blend control: abr 0 and abr 3 walked captures differ in $nr pixels"
    else
        bad "blend control: abr 0 and abr 3 walked captures match (${nr:-?} differing pixels)"
    fi
fi

if [ "$GAME" = spyro-1 ]; then
    # fold <key>: the fold census value, or -1 when the line is absent.
    fold() {
        local v
        v="$(grep -m1 '^\[modtex\] fold:' "$WORK/capacity.log" 2>/dev/null | grep -o "$1=[0-9]*" | cut -d= -f2)"
        echo "${v:--1}"
    }
    packn="$(find "$WORK/pack4" -name '*.png' | wc -l)"
    last_tp="$(grep '^\[tgpu-cen' "$WORK/capacity.log" | tail -1 | grep -o ' tp=[0-9]*' | cut -d= -f2)"
    walked_mod="$(field capacity walked terrain)"
    echo "[modterr]   capacity pack=$packn entries_peak=$(fold entries_peak) atlas_h=$(fold atlas_h)" \
         "grows=$(fold grows) table_full=$(fold table_full) last_walk_fold_claims=${last_tp:-?}" \
         "walked_mod_terrain=$walked_mod"
    if [ "$packn" -gt 0 ] && [ "$(fold entries_peak)" -gt 416 ] && [ "$(fold grows)" -ge 1 ] &&
       [ "$(fold table_full)" = 0 ] && [ "${last_tp:--1}" = 0 ] && [ "$walked_mod" -le 0 ]; then
        ok "capacity: $(fold entries_peak) fold entries, atlas grown to $(fold atlas_h) rows, no sector left on the CPU walk"
    else
        bad "capacity: the fold left sectors on the CPU walk or never passed its former bounds"
    fi
fi

echo
[ "$fail" -eq 0 ] && echo "[modterr] ALL GREEN" || echo "[modterr] FAILURES"
exit "$fail"
