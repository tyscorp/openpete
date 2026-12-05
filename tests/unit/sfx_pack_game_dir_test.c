/* tests/unit/sfx_pack_game_dir_test.c - the default sound pack folders are
 * read per game.
 *
 * A symbolic file name (`sound_0x3d.wav`) names a SoundTable slot, and a
 * slot number means a different sound in each game, so the default folder
 * `assets/sfx` is read as its `<game id>/` subfolder, and the folder's own
 * files are read on Spyro 1 only (its packs predate the subfolders).
 *
 * sfx_pack.c is compiled into this TU so its static rescan and match run
 * over a scratch data directory: `assets/sfx/sound_0x3d.wav` (a Spyro 1 pack
 * in the shared folder), `assets/sfx/spyro-1/gemPickup.wav` and
 * `assets/sfx/spyro-2/gemCollect.wav`. A name resolver stub reports every
 * one of the three slot names for every sample address, so match() returns
 * whichever entry the scan admitted.
 *
 * Pass: on spyro-2 the scan admits gemCollect alone and nothing matches
 * sound_0x3d; on spyro-1 it admits sound_0x3d and gemPickup; on spyro-3 and
 * with no game registered it admits nothing. */
#include "../../core/host/sfx_pack.c"

/** @brief PsyCross stub. */
const u_char* PsyX_SPUAL_MemPtr(unsigned int* size_out) { if (size_out) *size_out = 0; return NULL; }
/** @brief PsyCross stub. */
void PsyX_SPUAL_SetSampleOverride(PsyX_SPUAL_SampleOverrideFn fn) { (void)fn; }
/** @brief PsyCross stub. */
int PsyX_SPUAL_SampleByteLength(const u_char* adpcm, int max_bytes) { (void)adpcm; (void)max_bytes; return 0; }
/** @brief PsyCross stub. */
int PsyX_SPUAL_DecodeSample(const u_char* adpcm, int bytes, short* out, int* loop_start, int* loop_len) {
    (void)adpcm; (void)bytes; (void)out; (void)loop_start; (void)loop_len; return 0;
}
/** @brief Mod registry stub: no mod is enabled. */
int openpete_mods_is_enabled(const char* id) { (void)id; return 0; }
/** @brief Mod registry stub: no asset roots. */
int openpete_mods_asset_root_count(void) { return 0; }
/** @brief Mod registry stub. */
const char* openpete_mods_asset_root(int i, const char** owner) { (void)i; if (owner) *owner = NULL; return NULL; }
int openpete_speculative;

/* The scratch data directory and the game the stubs report. */
static char        s_data[512];
static const char* s_game = "";

/** @brief Paths stub: `<scratch>/<leaf>`.
 * @param leaf The leaf under the data directory.
 * @param out Receives the path.
 * @param cap Capacity of out.
 * @param create Ignored.
 * @return 0, or -1 when the path does not fit. */
int openpete_paths_data_dir(const char* leaf, char* out, size_t cap, int create) {
    (void)create;
    return snprintf(out, cap, "%s/%s", s_data, leaf) < (int)cap ? 0 : -1;
}
/** @brief Game identity stub: the game the current case runs.
 * @return The game id; "" for no registered game. */
const char* game_get_id(void) { return s_game; }

/** @brief Name resolver stub: every sample address resolves to all three slot names.
 * @param addr Ignored.
 * @param names Receives up to max names.
 * @param max Capacity of names.
 * @return The number of names written. */
static int resolve_all(uint32_t addr, const char** names, int max) {
    static const char* const k[] = { "sound_0x3d", "gemPickup", "gemCollect" };
    (void)addr;
    int n = 0;
    for (; n < max && n < 3; n++) names[n] = k[n];
    return n;
}

/** @brief Write a 16-bit mono 22050 Hz WAV of 64 silent samples.
 * @param path The file to write. */
static void write_wav(const char* path) {
    static const uint8_t hdr[44] = {
        'R','I','F','F', 36 + 128, 0, 0, 0, 'W','A','V','E',
        'f','m','t',' ', 16, 0, 0, 0, 1, 0, 1, 0,
        0x22, 0x56, 0, 0, 0x44, 0xAC, 0, 0, 2, 0, 16, 0,
        'd','a','t','a', 128, 0, 0, 0 };
    uint8_t body[128] = { 0 };
    FILE* f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "cannot write %s\n", path); exit(2); }
    fwrite(hdr, 1, sizeof hdr, f);
    fwrite(body, 1, sizeof body, f);
    fclose(f);
}

/** @brief Make directory path, accepting one that exists. */
static void make_dir(const char* path) {
    if (!SDL_CreateDirectory(path)) { fprintf(stderr, "cannot make %s: %s\n", path, SDL_GetError()); exit(2); }
}

/** @brief Report whether the table holds an entry with symbolic name name.
 * @return 1 when one does. */
static int has_entry(const char* name) {
    for (int i = 0; i < entry_count(); i++)
        if (strcmp(entry_at(i)->id.name, name) == 0) return 1;
    return 0;
}

/** @brief Empty the entry and source tables, then rescan as game.
 * @param game The game id the stub reports. */
static void scan_as(const char* game) {
    mod_fvec_truncate(&s_entries, 0);
    mod_fvec_clear(&s_srcs);
    s_game = game;
    rescan();
}

/** @brief Check one game's admitted entries against the expected names.
 * @param game The game id.
 * @param want_n The expected entry count.
 * @param want Names that must be present.
 * @param absent A name that must be absent and must not match, or NULL.
 * @return 0 when the case passes. */
static int check_game(const char* game, int want_n, const char* const* want, const char* absent) {
    int fail = 0;
    scan_as(game);
    if (entry_count() != want_n) {
        fprintf(stderr, "FAIL %s: %d entries, want %d\n", game[0] ? game : "(none)", entry_count(), want_n);
        fail++;
    }
    for (; want && *want; want++)
        if (!has_entry(*want)) { fprintf(stderr, "FAIL %s: %s not admitted\n", game, *want); fail++; }
    if (absent && has_entry(absent)) {
        fprintf(stderr, "FAIL %s: %s admitted from the shared folder\n", game, absent);
        fail++;
    }
    sp_entry* m = match(NULL, 0x1000u, 0);
    if (absent && m && strcmp(m->id.name, absent) == 0) {
        fprintf(stderr, "FAIL %s: a keyed sample matched %s\n", game, absent);
        fail++;
    }
    return fail;
}

/** @brief Runs the spyro-2, spyro-1, spyro-3 and no-game cases over one scratch tree.
 * @return 0 when all pass. */
int main(void) {
    const char* tmp = getenv("TMPDIR");
    char p[700];
    snprintf(s_data, sizeof s_data, "%s/sfx_pack_game_dir_test.%llu",
             tmp && *tmp ? tmp : "/tmp", (unsigned long long)SDL_GetTicksNS());
    make_dir(s_data);
    snprintf(p, sizeof p, "%s/assets", s_data);          make_dir(p);
    snprintf(p, sizeof p, "%s/assets/sfx", s_data);      make_dir(p);
    snprintf(p, sizeof p, "%s/assets/sfx/spyro-1", s_data); make_dir(p);
    snprintf(p, sizeof p, "%s/assets/sfx/spyro-2", s_data); make_dir(p);
    const char* files[] = { "sound_0x3d.wav", "spyro-1/gemPickup.wav", "spyro-2/gemCollect.wav" };
    for (size_t i = 0; i < sizeof files / sizeof files[0]; i++) {
        snprintf(p, sizeof p, "%s/assets/sfx/%s", s_data, files[i]);
        write_wav(p);
    }
    sfx_pack_set_name_resolver(resolve_all);

    static const char* const s2[] = { "gemCollect", NULL };
    static const char* const s1[] = { "sound_0x3d", "gemPickup", NULL };
    int fail = 0;
    fail += check_game("spyro-2", 1, s2, "sound_0x3d");
    fail += check_game("spyro-1", 2, s1, NULL);
    fail += check_game("spyro-3", 0, NULL, "sound_0x3d");
    fail += check_game("", 0, NULL, "sound_0x3d");

    for (size_t i = 0; i < sizeof files / sizeof files[0]; i++) {
        snprintf(p, sizeof p, "%s/assets/sfx/%s", s_data, files[i]);
        remove(p);
    }
    snprintf(p, sizeof p, "%s/assets/sfx/spyro-1", s_data); SDL_RemovePath(p);
    snprintf(p, sizeof p, "%s/assets/sfx/spyro-2", s_data); SDL_RemovePath(p);
    snprintf(p, sizeof p, "%s/assets/sfx", s_data);         SDL_RemovePath(p);
    snprintf(p, sizeof p, "%s/assets", s_data);             SDL_RemovePath(p);
    SDL_RemovePath(s_data);
    if (fail) return 1;
    printf("sfx_pack_game_dir_test: OK\n");
    return 0;
}
