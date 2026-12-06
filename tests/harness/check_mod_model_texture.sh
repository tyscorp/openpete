#!/usr/bin/env bash
# Mod textures on model faces: a model face whose texture words select
# colour depth 3 (tpage mode bits 3) with a registered id in the CLUT
# halfword draws that image on Spyro 2 and 3, on animated and simple models.
#
# The instrument is the renderer's own census (OPENPETE_MODTEX_CENSUS=1): the
# walked draw counts the model triangles it drew with a registered image and
# the ones it dropped for an id with no registration. No pixel colour is
# read.
#
# mods/model-texture-probe registers a 64x64 checker and, 30 live ticks into
# the level, points the textured faces of one moby class's current header
# at it, on every tick after. Legs:
#   nomod   no mods: no model triangle drew or dropped a mod texture.
#   on      an animated model (HP and LP faceblocks): model triangles drawn
#           > 0, dropped 0.
#   simple  a simple model (simple = true, its two face lists): the same.
#   control register = false on the animated class: the faces select an id
#           with no registration; the walked draw drops them (dropped > 0,
#           drawn 0).
# Poses: Spyro 2 Glimmer at the glimmer-32x9-leftedge freecam pose, VBL 2473,
# animated class 554 (the miner rat crossing the view); Spyro 3 Sunrise
# Spring from the level's start, VBL 1900, animated class 416; simple class
# 200 on both.
#
# Usage: tests/harness/check_mod_model_texture.sh [--game SLUG]
# Exit: 0 pass, 1 failures, 64 skip (no binary or disc, or Spyro 1, whose
# model faces texture-thread-probe covers in check_mods.sh).
set -uo pipefail

cd "$(dirname "$0")/../.."
# shellcheck source=scripts/lib/game.sh
source scripts/lib/game.sh

GAME="$(pg_parse_game "$@")" || exit 64
pg_resolve "$GAME"
case "$GAME" in
    spyro-2) CLS=554 FRAME=2473
             POSE=(--skip-to-level glimmer
                   --freecam-pose "pos=(30338, 87973, 7965) yaw=-194 pitch=52") ;;
    spyro-3) CLS=416 FRAME=1900 POSE=(--skip-to-level sunrise_spring) ;;
    *) echo "[modmodel] SKIP: no pose for $GAME"; exit 64 ;;
esac
[ -x "$PG_BIN" ] || { echo "[modmodel] SKIP: no binary at $PG_BIN"; exit 64; }
[ -f "$PG_DISC" ] || { echo "[modmodel] SKIP: no disc at $PG_DISC"; exit 64; }

WORK="${TMPDIR:-/tmp}/openpete-modmodel.$$"
mkdir -p "$WORK"
trap 'rm -rf "${WORK:?}"' EXIT
fail=0
ok()  { printf '[modmodel]   PASS: %s\n' "$*"; }
bad() { printf '[modmodel]   FAIL: %s\n' "$*"; fail=1; }

for v in on off simple; do
    mkdir -p "$WORK/mods-$v"
    cp -r mods/model-texture-probe "$WORK/mods-$v/model-texture-probe"
    rm -rf "${WORK:?}/mods-$v/model-texture-probe/.build"
    echo model-texture-probe > "$WORK/mods-$v/enabled.txt"
done
printf 'cls = %s\n' "$CLS" > "$WORK/mods-on/model-texture-probe/config.toml"
printf 'cls = %s\nregister = false\n' "$CLS" > "$WORK/mods-off/model-texture-probe/config.toml"
printf 'cls = 200\nsimple = true\n' > "$WORK/mods-simple/model-texture-probe/config.toml"
mkdir -p "$WORK/mods-none"
: > "$WORK/mods-none/enabled.txt"

# leg <tag> <mods-dir>: one capture; the log lands at $WORK/<tag>.log.
leg() {
    local tag="$1" md="$2"
    local -a PG_CAPTURE_ENV=(OPENPETE_MODTEX_CENSUS=1)
    local PG_CAPTURE_TIMEOUT=300
    pg_capture "$WORK/$tag.log" "$WORK/$tag-vk.png" -- \
        --mute 1 --vibration 0 --no-card --mods-dir "$md" \
        "${POSE[@]}" --lod extended --screenshot-native-only \
        --screenshot-on-frame "$FRAME" --screenshot-output "$WORK/$tag.png" \
        --frame-limit $((FRAME + 10)) || bad "$tag: run failed (log $WORK/$tag.log)"
}

# field <tag> <key>: the walked census value, or -1 when the line is absent
# (it prints once a bpp-32 run reaches the draw).
field() {
    local v
    v="$(grep -m1 '^\[modtex\] walked' "$WORK/$1.log" 2>/dev/null | grep -o "$2=[0-9]*" | cut -d= -f2)"
    echo "${v:--1}"
}

leg nomod "$WORK/mods-none"
leg on "$WORK/mods-on"
leg simple "$WORK/mods-simple"
leg control "$WORK/mods-off"

echo "[modmodel] $GAME census (walked model drawn/dropped/pending):"
for t in nomod on simple control; do
    printf '[modmodel]   %-8s %s/%s/%s\n' "$t" "$(field "$t" model)" "$(field "$t" dropped)" \
        "$(field "$t" pending)"
done

if [ "$(field nomod model)" -le 0 ] && [ "$(field nomod dropped)" -le 0 ]; then
    ok "no mod: no mod-textured model triangle"
else
    bad "no mod: census nonzero"
fi
grep -qE "model-texture-probe: animated class $CLS: [1-9][0-9]* faces select" "$WORK/on.log" ||
    bad "on: the probe never retargeted class $CLS"
grep -qE "model-texture-probe: simple class 200: [1-9][0-9]* faces select" "$WORK/simple.log" ||
    bad "simple: the probe never retargeted class 200"
for t in on simple; do
    if [ "$(field "$t" model)" -gt 0 ] && [ "$(field "$t" dropped)" = 0 ]; then
        ok "$t: $(field "$t" model) model triangles drew the mod texture"
    else
        bad "$t: model $(field "$t" model), dropped $(field "$t" dropped)"
    fi
done
if [ "$(field control model)" = 0 ] && [ "$(field control dropped)" -gt 0 ]; then
    ok "control: $(field control dropped) triangles of an unregistered id drew nothing"
else
    bad "control: model $(field control model), dropped $(field control dropped)"
fi

echo
[ "$fail" -eq 0 ] && echo "[modmodel] ALL GREEN" || echo "[modmodel] FAILURES"
exit "$fail"
