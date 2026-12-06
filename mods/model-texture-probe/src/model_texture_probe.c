/* model-texture-probe - a mod texture on animated model faces (see mod.toml).
 *
 * Spyro 2 and 3 share the layout (mobydraw.s:63-70,109-118): the moby
 * array pointer names 0x58-byte records ending at the record whose state
 * byte +0x48 is -1; the class halfword is at +0x36, the animation id byte
 * at +0x3C and the cull's drawn byte at +0x4D. The model table holds one
 * word per class: a KSEG0 word is an animated Model, whose
 * AnimationHeader for animation id i is at Model +0x3C + 4i. The header's
 * HP faceblock pointer is at +0x10 and its LP faceblock pointer at +0x18.
 * A nonzero KUSEG word is a simple model: the same RAM address without the
 * KSEG0 bit, whose geometry header for id i is at +0x14 + 4i (the static
 * queue's record, mobydraw.s:116-117); the header's words +0x08 and +0x0C
 * hold its two face lists' offsets from the header in their low halves.
 * A faceblock is a u32 byte count, then records of two words w0, w1; w1's
 * sign marks a textured record, which carries three more words:
 * u0 | v0 << 8 | clut << 16, u1 | v1 << 8 | tpage << 16 (bit 31 the blend
 * flag), and the third and fourth corners' UVs. The probe rewrites the
 * CLUT halfword to the id and sets the tpage mode bits (bits 7-8) to 3. */
#include <openpete_mod_api.h>
#include <openpete_sdk_wrappers.h>

#if OPENPETE_GAME_SPYRO2
#define MOBY_ARRAY  0x80066F14u
#define MODEL_TABLE 0x80068C94u
#define TICK_FN     0x8001B140u  /* the game-state update, once per tick */
#elif OPENPETE_GAME_SPYRO3
#define MOBY_ARRAY  0x8006C550u
#define MODEL_TABLE 0x8006EE2Cu
#define TICK_FN     0x80055400u  /* the game-state update, once per tick */
#else
#error "model-texture-probe: no moby layout for this game"
#endif

#define MOBY_STRIDE  0x58u
#define MOBY_CLASS   0x36u
#define MOBY_ANIM    0x3Cu
#define MOBY_STATE   0x48u
#define MOBY_DRAWN   0x4Du
#define MOBY_SCAN    1024u
#define MODEL_ANIMS  0x3Cu
#define HDR_HP_FACES 0x10u
#define HDR_LP_FACES 0x18u
#define MODEL_ROWS   768u
#define SIMPLE_HDRS  0x14u

#define PROBE_ID  0x7E03u
#define TEX_DIM   64

static const openpete_mod_api_t* g_api;
static openpete_mod_t*           g_self;
static uint32_t s_delay, s_live;
static int s_cls, s_simple, s_level = -1, s_logged;

/** @brief Return whether a word is a pointer into main RAM.
 * @param a The word. @return 1 when it is. */
static int in_ram(uint32_t a) {
    return a >= 0x80000000u && a < 0x80200000u;
}

/** @brief Walk one faceblock, counting its textured records and, when asked, retargeting them to PROBE_ID.
 * @param fb The faceblock's address. @param write 1 to rewrite the texture words.
 * @return The textured records seen. */
static unsigned walk_faces(uint32_t fb, int write) {
    if (!in_ram(fb)) return 0;
    const uint32_t bc = op_read_u32(g_api, fb);
    if (bc == 0 || bc > 0x10000u) return 0;
    unsigned n = 0;
    for (uint32_t fp = fb + 4u, end = fb + 4u + bc; fp + 8u <= end;) {
        const int textured = (int32_t)op_read_u32(g_api, fp + 4u) < 0;
        if (textured) {
            n++;
            const uint32_t td0 = op_read_u32(g_api, fp + 8u), td1 = op_read_u32(g_api, fp + 12u);
            if (write && (td0 >> 16) != PROBE_ID) {
                op_write_u32(g_api, fp + 8u, (td0 & 0xFFFFu) | PROBE_ID << 16);
                op_write_u32(g_api, fp + 12u, td1 | 0x180u << 16);
            }
        }
        fp += textured ? 0x14u : 0x08u;
    }
    return n;
}

/** @brief Return the current header of a moby of the kind the probe targets (s_simple), or 0 for any other moby.
 * @param m The moby's address. @return The header, or 0. */
static uint32_t moby_header(uint32_t m) {
    const uint32_t cls = op_read_u16(g_api, m + MOBY_CLASS);
    if (cls >= MODEL_ROWS) return 0;
    uint32_t model = op_read_u32(g_api, MODEL_TABLE + 4u * cls);
    uint32_t list = MODEL_ANIMS;
    if (s_simple) {
        if (!model || model >= 0x00200000u) return 0;   /* empty, or animated */
        model |= 0x80000000u;
        list = SIMPLE_HDRS;
    }
    if (!in_ram(model)) return 0;
    const uint32_t h = op_read_u32(g_api, model + list + 4u * op_read_u8(g_api, m + MOBY_ANIM));
    return in_ram(h) ? h : 0;
}

/** @brief Return one of a header's two face lists: the HP and LP faceblocks of an animated model, the two lists of a simple one.
 * @param h The header. @param k 0 or 1. @return The face list's address. */
static uint32_t face_list(uint32_t h, int k) {
    if (!s_simple) return op_read_u32(g_api, h + (k ? HDR_LP_FACES : HDR_HP_FACES));
    return h + (op_read_u32(g_api, h + (k ? 0x0Cu : 0x08u)) & 0xFFFFu);
}

/** @brief Pick the class (when `cls` is -1) and retarget the face lists of the current header of every live moby of it. */
static void patch(void) {
    const uint32_t arr = op_read_u32(g_api, MOBY_ARRAY);
    if (!in_ram(arr)) return;
    unsigned faces = 0;
    for (uint32_t i = 0; i < MOBY_SCAN; i++) {
        const uint32_t m = arr + MOBY_STRIDE * i;
        const int8_t state = (int8_t)op_read_u8(g_api, m + MOBY_STATE);
        if (state == -1) break;
        if (state < 0) continue;
        const uint32_t h = moby_header(m);
        if (!h) continue;
        const int cls = (int)op_read_u16(g_api, m + MOBY_CLASS);
        if (s_cls < 0) {
            if (!op_read_u8(g_api, m + MOBY_DRAWN) || walk_faces(face_list(h, 0), 0) == 0)
                continue;
            s_cls = cls;
        }
        if (cls != s_cls) continue;
        const uint32_t hp = face_list(h, 0), lp = face_list(h, 1);
        faces += walk_faces(hp, 1);
        if (lp != hp) faces += walk_faces(lp, 1);
    }
    if (!s_logged && faces) {
        s_logged = 1;
        g_api->log(g_self, OP_MOD_LOG_INFO, "model-texture-probe: %s class %d: %u faces "
                   "select %#06x", s_simple ? "simple" : "animated", s_cls, faces, PROBE_ID);
    }
}

/** @brief Count live ticks of each level and retarget once the delay has run. @param cpu Guest CPU. */
static void on_tick(CPUState* cpu) {
    const int level = g_api->level_id(g_self, cpu);
    if (level != s_level) { s_level = level; s_live = 0; }
    if (g_api->gameplay_live(g_self, cpu) && ++s_live > s_delay) patch();
    g_api->base(cpu);
}

/** @brief Register the checker (unless `register = false`) and hook the tick.
 * @param api Engine api. @param self This mod.
 * @return 0, or 1 when the registration or the hook fails. */
int openpete_mod_entry(const openpete_mod_api_t* api, openpete_mod_t* self) {
    static unsigned char px[TEX_DIM * TEX_DIM * 4];
    g_api = api;
    g_self = self;
    s_cls = api->config_int(self, "cls", -1);
    s_simple = api->config_bool(self, "simple", 0);
    s_delay = (uint32_t)api->config_int(self, "delay", 30);
    for (int y = 0; y < TEX_DIM; y++)
        for (int x = 0; x < TEX_DIM; x++) {
            unsigned char* p = px + 4 * (y * TEX_DIM + x);
            const int on = ((x >> 3) ^ (y >> 3)) & 1;
            p[0] = on ? 255 : 0; p[1] = on ? 255 : 0; p[2] = 255; p[3] = 255;
        }
    if (api->config_bool(self, "register", 1) &&
        api->texture_register(self, (uint16_t)PROBE_ID, px, TEX_DIM, TEX_DIM) != 0) {
        api->log(self, OP_MOD_LOG_ERROR, "model-texture-probe: register failed");
        return 1;
    }
    if (api->override_addr(self, TICK_FN, on_tick) != 0) {
        api->log(self, OP_MOD_LOG_ERROR, "model-texture-probe: hook failed");
        return 1;
    }
    return 0;
}
