/* terrain-texture-probe - a mod texture on terrain faces (see mod.toml).
 *
 * A Tiledef entry is word0 = u0 | v0 << 8 | clut << 16 and
 * word1 = u1 | v1 << 8 | tpage << 16. Spyro 1 keeps two tables off its
 * environment header: the LQ table at +0x18 (16 bytes per tile: the far
 * half, then the near half) and the HQ record table at +0x1C (168 bytes
 * per record: a base entry, the four 2x2 quadrant entries TL, TR, BL, BR at
 * +8, then the sixteen 4x4 cell entries at +40, cell c in quadrant c >> 2
 * at sub-cell c & 3); its word1 is the top-right corner. Spyro 2 and 3 keep
 * one table at +0x20 of 48 bytes per tile: the far and near halves at +0
 * and +8, the four quadrant entries at +0x10; their word1 is the
 * bottom-right corner. */
#include <openpete_mod_api.h>
#include <openpete_sdk_symbols.h>
#include <openpete_sdk_wrappers.h>

#if OPENPETE_GAME_SPYRO1
#define ENV         OP_GADDR_g_Environment
#define LQ_PTR      (ENV + 0x18u)
#define HQ_PTR      (ENV + 0x1Cu)
#define LQ_STRIDE   16u
#define HQ_STRIDE   168u
#define HQ_QUAD0    8u
#define HQ_CELLS    40u          /* 0: no 4x4 cell entries */
#define WORD1_BR    0
#elif OPENPETE_GAME_SPYRO2
#define ENV         0x800673D4u
#define LQ_PTR      (ENV + 0x20u)
#define HQ_PTR      (ENV + 0x20u)
#define LQ_STRIDE   48u
#define HQ_STRIDE   48u
#define HQ_QUAD0    0x10u
#define HQ_CELLS    0u
#define WORD1_BR    1
#define TICK_FN     0x8001B140u  /* the game-state update, once per tick */
#elif OPENPETE_GAME_SPYRO3
#define ENV         0x8006D048u
#define LQ_PTR      (ENV + 0x20u)
#define HQ_PTR      (ENV + 0x20u)
#define LQ_STRIDE   48u
#define HQ_STRIDE   48u
#define HQ_QUAD0    0x10u
#define HQ_CELLS    0u
#define WORD1_BR    1
#define TICK_FN     0x80055400u  /* the game-state update, once per tick */
#else
#error "terrain-texture-probe: no Tiledef table binding for this game"
#endif

#define PROBE_ID  0x7E02u
#define TEX_DIM   64

static const openpete_mod_api_t* g_api;
static openpete_mod_t*           g_self;
static uint32_t s_slot, s_delay, s_live;
static int s_level = -1, s_done;

/** @brief Write one Tiledef entry selecting PROBE_ID over the square at (u0, v0) with the given span.
 * @param e The entry's guest address.
 * @param u0 Top-left U. @param v0 Top-left V. @param span Texel span minus one. */
static void put_entry(uint32_t e, uint32_t u0, uint32_t v0, uint32_t span) {
    op_write_u32(g_api, e, u0 | v0 << 8 | PROBE_ID << 16);
    op_write_u32(g_api, e + 4u, (u0 + span) | (v0 + (WORD1_BR ? span : 0u)) << 8 | 0x180u << 16);
}

/** @brief Point tile s_slot's LQ halves and HQ entries at PROBE_ID. */
static void patch_slot(void) {
    uint32_t lq = op_read_u32(g_api, LQ_PTR), hq = op_read_u32(g_api, HQ_PTR);
    if (!lq || !hq) return;
    uint32_t l = lq + LQ_STRIDE * s_slot, h = hq + HQ_STRIDE * s_slot;
    put_entry(l, 0, 0, 31);
    put_entry(l + 8u, 0, 0, 31);
    if (HQ_QUAD0 == 8u) put_entry(h, 0, 0, 31);   /* Spyro 1's base entry */
    for (uint32_t q = 0; q < 4; q++)
        put_entry(h + HQ_QUAD0 + 8u * q, (q & 1u) * 32u, (q >> 1) * 32u, 31);
    for (uint32_t c = 0; HQ_CELLS && c < 16; c++) {
        uint32_t q = c >> 2, s = c & 3u;
        put_entry(h + HQ_CELLS + 8u * c, (q & 1u) * 32u + (s & 1u) * 16u,
                  (q >> 1) * 32u + (s >> 1) * 16u, 15);
    }
    s_done = 1;
    g_api->log(g_self, OP_MOD_LOG_INFO, "terrain-texture-probe: tile %u selects %#06x "
               "(lq 0x%08X hq 0x%08X)", s_slot, PROBE_ID, l, h);
}

/** @brief Count live ticks of each level and patch once the delay has run. @param cpu Guest CPU. */
static void on_tick(CPUState* cpu) {
    int level = g_api->level_id(g_self, cpu);
    if (level != s_level) { s_level = level; s_live = 0; s_done = 0; }
    if (g_api->gameplay_live(g_self, cpu) && ++s_live > s_delay && !s_done)
        patch_slot();
    g_api->base(cpu);
}

/** @brief Register the checker (unless `register = false`) and hook the tick.
 * @param api Engine api. @param self This mod.
 * @return 0, or 1 when the registration or the hook fails. */
int openpete_mod_entry(const openpete_mod_api_t* api, openpete_mod_t* self) {
    static unsigned char px[TEX_DIM * TEX_DIM * 4];
    g_api = api;
    g_self = self;
    s_slot = (uint32_t)api->config_int(self, "slot", 39) & 0x7Fu;
    s_delay = (uint32_t)api->config_int(self, "delay", 30);
    for (int y = 0; y < TEX_DIM; y++)
        for (int x = 0; x < TEX_DIM; x++) {
            unsigned char* p = px + 4 * (y * TEX_DIM + x);
            int on = ((x >> 3) ^ (y >> 3)) & 1;
            p[0] = 255; p[1] = on ? 255 : 0; p[2] = on ? 255 : 0; p[3] = 255;
        }
    if (api->config_bool(self, "register", 1) &&
        api->texture_register(self, (uint16_t)PROBE_ID, px, TEX_DIM, TEX_DIM) != 0) {
        api->log(self, OP_MOD_LOG_ERROR, "terrain-texture-probe: register failed");
        return 1;
    }
#if OPENPETE_GAME_SPYRO1
    if (api->override_name(self, "GamestateUpdate", on_tick) != 0) {
#else
    if (api->override_addr(self, TICK_FN, on_tick) != 0) {
#endif
        api->log(self, OP_MOD_LOG_ERROR, "terrain-texture-probe: hook failed");
        return 1;
    }
    return 0;
}
