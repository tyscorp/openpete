#!/usr/bin/env bash
# check_vk_validation.sh - Vulkan validation errors on the boot-to-level path.
#
# The Vulkan validation layer reports API misuse the driver is free to tolerate:
# a fragment shader reading a varying its vertex stage never wrote, an object
# still alive at vkDestroyDevice, a barrier naming the wrong layout. None of it
# changes a pixel on the driver this runs against, so no image golden and no
# gameplay oracle can see it, and a defect of the class survives every other
# gate in the tree.
#
# One headless run per game under --renderer vk with the layer loaded, from
# boot through a level load to a native screenshot. The screenshot is the
# capture request that makes the native renderer draw a real level headless:
# pipelines the terrain, moby and 2D feeders create only after a level load are
# built, used and destroyed inside the run, so the shutdown path is measured
# with them alive. Objects created only by a path this run never takes (mod
# pipelines, the retained terrain cache under --terrain-cache) need their own
# row.
#
# Engagement, both required, else VACUOUS exit 3:
#   layer=on  the engine printed `validation layer enabled`, so the layer is
#             loaded into the instance and its messages reach the log. Without
#             it every run reads zero errors and every build passes.
#   the screenshot exists, so the native render path ran to a present.
# msgs= counts the layer's messages of every severity, warnings included, and
# is reported rather than bounded: a run may legitimately draw no warning. The
# layer drops a message id after its duplicate limit (10 by default on layers
# from SDK 1.3.2xx on); VK_LAYER_DUPLICATE_MESSAGE_LIMIT is set to INT32_MAX,
# a value every layer version accepts (its setting has a minimum of 1 and no
# maximum), so every count is the true count. The per-id counts follow the
# verdict line as `ids: <count>x<id> ...`.
#
# Unconsumed interface (id 0x609a13b, Shader-OutputNotConsumed): the engine
# ends each message raised inside a pipeline create with `[pipe-create #<n>]`
# (debug_cb), and the `pipe-create #<n>` line names that create's vertex and
# fragment stages. A vertex attribute the vertex stage does not declare is
# always a finding: pipe_state_fill leaves such attributes out of the list. A
# vertex output the fragment stage does not read is accepted only for a
# (vs, fs) pair in OUTPUT_PAIRS below, each a vertex stage shared with richer
# fragment stages; any other such message is a finding. findings= counts
# them; a finding is a FAIL, with the first three quoted.
#
# Criterion: error-severity messages = 0. The engine's messenger logs each
# message as `[rhi/vk] validation: <error|warning> [<id>] <text>` (debug_cb in
# core/rhi/rhi_vulkan.c); the severity word is read, never the text, which
# names the severity only on layers before SDK 1.3.2xx. Any error is a FAIL,
# with the first three quoted.
#
# Stale layer: an error whose text is `unknown VkStructureType (N)`, where N
# is a structure type the renderer defines itself because its pinned Vulkan
# headers predate the extension (the RHI_ST_* defines in
# core/rhi/rhi_vulkan.c), says only that the installed layer predates that
# extension too: a layer that knows the type checks the structure instead.
# Such an error is counted as stale= and reported, not as an error; every
# other error, an unknown type outside that list included, still fails.
#
# Verdict line per game:
#   [vk-validation] game=<g> level=<l> vbl=<n> layer=on|off msgs=<n>
#                   errors=<n> stale=<n> unconsumed=<n> paired=<n>
#                   findings=<n> verdict=PASS|FAIL|VACUOUS
#
# Usage: tests/harness/check_vk_validation.sh [--game SLUG] [--build-dir=DIR]
# Exit 0 PASS, 1 FAIL, 3 VACUOUS, 64 SKIP (binary or disc missing).
set -u
cd "$(dirname "$0")/../.."
# shellcheck source=scripts/lib/game.sh
source scripts/lib/game.sh

for a in "$@"; do
    case "$a" in
        --build-dir=*) PG_BUILD_DIR="${a#--build-dir=}";;
    esac
done

GAME="$(pg_parse_game "$@")" || exit 64
pg_resolve "$GAME"

# The level each game loads and the VBL the screenshot is taken at. The level
# is the game's first, the one every other row of the presentation corpus
# reaches through; the VBL is the freecam corpus's post-load default, by which
# --skip-to-level has finished loading and the level is drawing.
case "$GAME" in
    spyro-1) LEVEL=artisans;       VBL=1900;;
    spyro-2) LEVEL=summer_forest;  VBL=2473;;
    spyro-3) LEVEL=sunrise_spring; VBL=2473;;
    *) echo "vk-validation: SKIP ($GAME has no level row)"; exit 64;;
esac

[[ -x "$PG_BIN" && -f "$PG_DISC" ]] ||
    { echo "vk-validation: SKIP (binary or disc missing)"; exit 64; }

OUT="${PG_BUILD_DIR:-build/linux-release}/vk-validation/$GAME"
mkdir -p "$OUT"
LOG="$OUT/$GAME.log"
SHOT="$OUT/boot__$VBL-vk.png"
rm -f "${OUT:?}/errors.txt"

# pg_capture deletes the log and the named output before the run and asserts
# the output after it, so a stale screenshot cannot stand in for this run's
#.
PG_CAPTURE_TIMEOUT=600
# The engine loads the layer only on request (want_validation_layer in
# core/rhi/rhi_vulkan.c); without this every run reads layer=off.
PG_CAPTURE_ENV=(OPENPETE_VK_VALIDATION=1 VK_LAYER_DUPLICATE_MESSAGE_LIMIT=2147483647)
rc=0
pg_capture "$LOG" "$SHOT" -- \
    --renderer vk --mute 1 --aspect 4:3 --lod original \
    --skip-to-level "$LEVEL" --screenshot-native-only \
    --screenshot-on-frame "$VBL" --screenshot-output "$OUT/boot__{n}.png" \
    --frame-limit $((VBL + 10)) </dev/null || rc=$?

if [[ ! -s "$LOG" ]]; then
    echo "[vk-validation] game=$GAME level=$LEVEL vbl=$VBL verdict=VACUOUS: the run wrote no log (rc=$rc)"
    exit 3
fi

layer=off
grep -q '^\[rhi/vk\] validation layer enabled' "$LOG" && layer=on
msgs=$(grep -c '^\[rhi/vk\] validation: ' "$LOG")
ERR_LINES="$OUT/errors.txt"
grep '^\[rhi/vk\] validation: error ' "$LOG" >"$ERR_LINES"
own_types="$(sed -nE 's/^#define RHI_ST_[A-Z0-9_]+ +\(\(VkStructureType\)([0-9]+)\).*/\1/p' \
    core/rhi/rhi_vulkan.c | paste -sd'|')"
stale=0
if [[ -n "$own_types" ]]; then
    stale=$(grep -cE "unknown VkStructureType \(($own_types)\)" "$ERR_LINES")
    grep -vE "unknown VkStructureType \(($own_types)\)" "$ERR_LINES" >"$ERR_LINES.tmp"
    mv "$ERR_LINES.tmp" "$ERR_LINES"
fi
errors=$(wc -l <"$ERR_LINES")

# Vertex outputs a fragment stage may leave unread: the vertex stage serves
# other fragment stages that read them. One "<vs> <fs>" per line, .spv names;
# a *_cover / *_rim stage is its base fragment stage built with a portal
# define. The readers of the outputs each pair leaves unread:
#   psx_scene.vert   psx_scene_key.frag, hd_tex_cutout.frag
#   quad.vert        quad_key.frag, shadow_decal.frag
#   moby_rank.vert   moby_rank_cutout.frag
#   prepass.vert     prepass_cutout.frag (vUV, vQ)
#   terrain_key.vert psx_key_cutout.frag (vUV, vQ, vDrain)
OUTPUT_PAIRS='
psx_scene.vert.spv psx_scene.frag.spv
psx_scene.vert.spv psx_scene_cover.frag.spv
psx_scene.vert.spv moby_shell.frag.spv
psx_scene.vert.spv moby_shell_intr.frag.spv
psx_scene.vert.spv hd_tex.frag.spv
psx_scene.vert.spv hd_tex_cover.frag.spv
quad.vert.spv quad.frag.spv
quad.vert.spv quad_cover.frag.spv
quad.vert.spv quad_rim.frag.spv
quad.vert.spv quad_key.frag.spv
quad.vert.spv shadow_decal.frag.spv
moby_rank.vert.spv moby_rank.frag.spv
prepass.vert.spv terrain_prepass.frag.spv
terrain_key.vert.spv key_ident.frag.spv
'
FIND_LINES="$OUT/findings.txt"
rm -f "$FIND_LINES"
# Prints "<unconsumed> <paired>" and writes each finding to FIND_LINES.
read -r unconsumed paired < <(awk -v pairs="$OUTPUT_PAIRS" -v find="$FIND_LINES" '
    BEGIN { np = split(pairs, pl, "\n"); for (i = 1; i <= np; i++) if (pl[i] != "") ok[pl[i]] = 1
            printf "" >find }
    /^\[rhi\/vk\] pipe-create #/ {
        n = $3; sub(/^#/, "", n); vs[n] = ""; fs[n] = ""
        for (i = 4; i <= NF; i++) {
            if ($i ~ /^vs=/) { v = substr($i, 4); sub(/\/.*/, "", v); vs[n] = v }
            if ($i ~ /^fs=/) { f = substr($i, 4); sub(/\/.*/, "", f); fs[n] = f }
        }
        next
    }
    /^\[rhi\/vk\] validation: / && /Shader-OutputNotConsumed|0x0*609a13b/ { msg[++m] = $0 }
    END {
        p = 0
        for (k = 1; k <= m; k++) {
            n = ""
            if (match(msg[k], /\[pipe-create #[0-9]+\]$/)) n = substr(msg[k], RSTART + 14, RLENGTH - 15)
            out = msg[k] ~ /not consumed by fragment shader/
            if (out && n != "" && (vs[n] " " fs[n]) in ok) { p++; continue }
            print msg[k] " (vs=" vs[n] " fs=" fs[n] ")" >>find
        }
        print m, p
    }' "$LOG")
findings=$(wc -l <"$FIND_LINES")
# Per-id counts: the MessageID number where the text carries one, else the name.
ids="$(grep '^\[rhi/vk\] validation: ' "$LOG" |
    sed -E 's/.*MessageID = (0x[0-9a-f]+).*/\1/; s/^\[rhi\/vk\] validation: [a-z]+ \[([^]]*)\].*/\1/' |
    sort | uniq -c | sort -rn | awk '{ printf "%s%sx%s", (NR > 1 ? " " : ""), $1, $2 }')"

head="[vk-validation] game=$GAME level=$LEVEL vbl=$VBL layer=$layer msgs=$msgs errors=$errors stale=$stale unconsumed=$unconsumed paired=$paired findings=$findings"

if [[ "$layer" != on ]]; then
    echo "$head verdict=VACUOUS: the validation layer did not load, so no build can fail this check"
    echo "[vk-validation]   install VK_LAYER_KHRONOS_validation (vulkan-validationlayers)"
    exit 3
fi
if [[ ! -f "$SHOT" ]]; then
    echo "$head verdict=VACUOUS: no screenshot at VBL $VBL, so the native render path did not run (rc=$rc); see $LOG"
    exit 3
fi

echo "$head verdict=$( ((errors + findings)) && echo FAIL || echo PASS)"
echo "[vk-validation]   ids: ${ids:-none}"
((stale)) && echo "[vk-validation]   stale=$stale: the installed layer predates an extension the renderer chains (unknown VkStructureType)"
((errors)) && head -3 "$ERR_LINES" | cut -c1-600 | sed 's/^/[vk-validation]   /'
((findings)) && head -3 "$FIND_LINES" | cut -c1-600 | sed 's/^/[vk-validation]   finding: /'
if ((errors + findings)); then
    echo "[vk-validation]   full log: $LOG"
    exit 1
fi
exit 0
