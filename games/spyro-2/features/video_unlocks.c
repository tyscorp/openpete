// games/spyro-2/features/video_unlocks.c - OPENPETE_VIDEO_UNLOCKS: entries of
// Spyro 2's progress table set, as the game sets them, before every moby
// update.
//
// D_80064670 holds 39 four-byte entries {s16 price, s16 flag}; the new-game
// init clears every flag (func_titlescreen_and_loading_8007644C at
// 0x80076578), the save copies the table (0x80076884) and Moneybags' payment
// sets an entry's flag (mobyutil func_8003A568 at 0x8003A708). Other events
// set their own entry: Crush's death in Crush's Dungeon stores 1 to entry 13
// (D_800646A6, level_26 0x80073044), which Summer Forest reads for its
// banners (class 205 takes animation 1 while the level tick count D_80067008
// is below 2, level_10 0x80077504) and its class 365 door controllers
// (level_10 0x80077F5C).
//
// The knob is a comma list of entry indices. The hook at the moby
// update-list builder's entry (game_layout.update_list.builder), which every
// level's moby update calls first each tick, stores 1 to each listed entry's
// flag halfword that reads 0, then lets the builder run. The knob is
// boot-latched and default off; with it unset the hook is unbound. It
// changes gameplay state (the progress table and everything that reads it).

#include "game_layout.h"
#include "feature_registry.h"
#include "openpete_env_rows.h"
#include "openpete_log.h"
#include "psx_runtime_internal.h"
#include "openpete_thread_roles.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define VU_TABLE   0x80064670u  /* D_80064670 */
#define VU_ENTRIES 39u          /* 0x9C bytes, the size the save copies */
#define VU_STRIDE  4u
#define VU_FLAG    2u           /* the flag halfword of an entry */

static uint8_t s_set[VU_ENTRIES] OP_GUARDED_BY(sim);
static int s_latched OP_GUARDED_BY(sim);

/** @brief Store 1 to every listed entry's flag that reads 0, then let the builder run.
 *
 * @param cpu The guest CPU state.
 * @param addr The builder's entry address.
 * @return 0, so the builder (stock or replaced) runs. */
static int vu_on_builder(CPUState* cpu, uint32_t addr) {
    OP_ROLE_ASSERT(sim);
    (void)addr;
    for (uint32_t i = 0; i < VU_ENTRIES; i++) {
        if (!s_set[i]) continue;
        const uint32_t a = VU_TABLE + VU_STRIDE * i + VU_FLAG;
        if (cpu->read_half(a) == 0u) cpu->write_half(a, 1u);
    }
    return 0;
}

static feature_dispatch_entry_t vu_dispatch[] OP_GUARDED_BY(sim) = {
    { 0u, vu_on_builder, 0u },
    { 0u, NULL, 0u },
};

/** @brief Latch the OPENPETE_VIDEO_UNLOCKS indices and bind the builder hook while any is set.
 *
 * An entry outside 0-38 is dropped with a warning.
 * @param opts Unused. */
static void vu_apply_options(const openpete_options_t* opts) {
    OP_ROLE_ASSERT(sim);
    (void)opts;
    if (s_latched) return;
    s_latched = 1;
    const char* e = op_envrow_get("OPENPETE_VIDEO_UNLOCKS");
    int n = 0;
    while (e && *e) {
        char* end = NULL;
        const long v = strtol(e, &end, 0);
        if (end == e || v < 0 || v >= (long)VU_ENTRIES) {
            OPL_WARN_F("video-unlocks", "OPENPETE_VIDEO_UNLOCKS: entry at '%s' is not an index 0-%u; dropped",
                       e, VU_ENTRIES - 1u);
        } else if (!s_set[v]) {
            s_set[v] = 1;
            n++;
        }
        const char* c = strchr(e, ',');
        e = c ? c + 1 : NULL;
    }
    if (n == 0) return;
    if (game_layout.update_list.builder == 0u) {
        OPL_WARN_F("video-unlocks", "OPENPETE_VIDEO_UNLOCKS is set but this game names no update-list builder; ignored");
        return;
    }
    vu_dispatch[0].addr = game_layout.update_list.builder;
    OPL_INFO_F("video-unlocks", "%d progress entr%s set before the builder at 0x%08X",
               n, n == 1 ? "y" : "ies", game_layout.update_list.builder);
}

const feature_module_t video_unlocks_module = {
    .name           = "video_unlocks",
    .apply_options  = vu_apply_options,
    .dispatch_table = vu_dispatch,
};
