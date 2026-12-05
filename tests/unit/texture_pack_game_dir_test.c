/* tests/unit/texture_pack_game_dir_test.c - the default texture pack folders
 * are read per game.
 *
 * A symbolic file name (`ui_atlas.png`) names a game layer's
 * texture_pack_annotate asset, and Spyro 2 and Spyro 3 both name their title
 * atlas `ui_atlas`, so the default folder `assets/textures` is read as its
 * `<game id>/` subfolder, and the folder's own files are read on Spyro 1
 * only (its packs predate the subfolders).
 *
 * texture_pack.c is compiled into this TU so its static scan runs over a
 * scratch data directory holding `assets/textures/ui_atlas.png` and
 * `assets/textures/title_ui.png` (the shared folder),
 * `assets/textures/spyro-1/title_ui.png` and
 * `assets/textures/spyro-3/hud.png`. The scan reads file names only; no
 * image is decoded (OPENPETE_TEXPACK_PREFETCH is set to "0", and
 * OPENPETE_TEXPACK_DIR is unset so the default folders are read).
 *
 * Pass: spyro-3 admits hud alone; spyro-2 and no registered game admit
 * nothing; spyro-1 admits ui_atlas and both title_ui files, the per-game one
 * last so it wins the tie; --texpack-dir naming the shared folder admits its
 * two files on spyro-3, read as given. */
#include "../../core/host/texture_pack.c"

/** @brief PsyCross stub: no VRAM mirror. */
unsigned int PsyX_VRAM_GetSize(void) { return 0; }
/** @brief PsyCross stub: the snapshot fails. */
int PsyX_VRAM_Snapshot(void *dst, unsigned int dst_size) { (void)dst; (void)dst_size; return -1; }
/** @brief Mod registry stub: no mod is enabled. */
int openpete_mods_is_enabled(const char *id) { (void)id; return 0; }
/** @brief Mod registry stub: the toggle epoch never moves. */
unsigned openpete_mods_toggle_epoch(void) { return 0; }
/** @brief Mod registry stub: no asset roots. */
int openpete_mods_asset_root_count(void) { return 0; }
/** @brief Mod registry stub. */
const char *openpete_mods_asset_root(int i, const char **owner) { (void)i; if (owner) *owner = NULL; return NULL; }
/** @brief Profiler stub: off. */
int op_prof_on(void) { return 0; }
/** @brief Profiler stub. */
uint64_t op_prof_now_us(void) { return 0; }
/** @brief Profiler stub. */
int op_prof_intern(const char *name) { (void)name; return -1; }
/** @brief Profiler stub. */
int op_prof_enter(int name_id, unsigned flags) { (void)name_id; (void)flags; return 0; }
/** @brief Profiler stub. */
void op_prof_exit(int token, int name_id, uint64_t us) { (void)token; (void)name_id; (void)us; }
/** @brief Crash handler stub. */
void openpete_crash_thread_attach(void) {}
/** @brief Discontinuity registry stub. */
int openpete_on_guest_discontinuity(openpete_discontinuity_fn fn) { (void)fn; return 0; }
/** @brief Native VRAM stub. */
const uint16_t *openpete_vram_read(void) { return NULL; }
/** @brief Native VRAM stub. */
int openpete_vram_read_view(uint32_t *version) { *version = 0; return 0; }
/** @brief Screenshot stub. */
int openpete_write_png_rgba(const char *path, const void *pixels, int w, int h) {
    (void)path; (void)pixels; (void)w; (void)h; return -1;
}
/** @brief Decoder stub: never reached with prefetch off and no match. */
stbi_uc *stbi_load(char const *filename, int *x, int *y, int *comp, int req) {
    (void)filename; (void)x; (void)y; (void)comp; (void)req; return NULL;
}
/** @brief Decoder stub. */
void stbi_image_free(void *p) { (void)p; }

/* The scratch data directory and the game the stubs report. */
static char        s_data[512];
static const char *s_game = "";

/** @brief Paths stub: `<scratch>/<leaf>`.
 * @param leaf The leaf under the data directory.
 * @param out Receives the path.
 * @param cap Capacity of out.
 * @param create Ignored.
 * @return 0, or -1 when the path does not fit. */
int openpete_paths_data_dir(const char *leaf, char *out, size_t cap, int create) {
    (void)create;
    return snprintf(out, cap, "%s/%s", s_data, leaf) < (int)cap ? 0 : -1;
}
/** @brief Game identity stub: the game the current case runs.
 * @return The game id; "" for no registered game. */
const char *game_get_id(void) { return s_game; }

/** @brief Make directory path, accepting one that exists. */
static void make_dir(const char *path) {
    if (!SDL_CreateDirectory(path)) { fprintf(stderr, "cannot make %s: %s\n", path, SDL_GetError()); exit(2); }
}

/** @brief Create an empty file at path. */
static void touch(const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "cannot write %s\n", path); exit(2); }
    fclose(f);
}

/** @brief Return the index of the last pack entry with symbolic name name, or -1. */
static int last_entry(const char *name) {
    int hit = -1;
    for (int i = 0; i < pack_count(); i++)
        if (pack_at(i)->symbolic && strcmp(pack_at(i)->name, name) == 0) hit = i;
    return hit;
}

/** @brief Count the pack entries with symbolic name name. */
static int count_entry(const char *name) {
    int n = 0;
    for (int i = 0; i < pack_count(); i++)
        if (pack_at(i)->symbolic && strcmp(pack_at(i)->name, name) == 0) n++;
    return n;
}

/** @brief Rescan as game and check the admitted entries.
 * @param tag The case name for failure lines.
 * @param game The game id the stub reports.
 * @param want_n The expected entry count.
 * @param want Names that must be present, NULL-terminated, or NULL.
 * @param absent A name that must be absent, or NULL.
 * @return The number of failed checks. */
static int check_case(const char *tag, const char *game, int want_n,
                      const char *const *want, const char *absent) {
    int fail = 0;
    s_game = game;
    tp_repl_scan();
    if (pack_count() != want_n) {
        fprintf(stderr, "FAIL %s: %d entries, want %d\n", tag, pack_count(), want_n);
        fail++;
    }
    for (; want && *want; want++)
        if (last_entry(*want) < 0) { fprintf(stderr, "FAIL %s: %s not admitted\n", tag, *want); fail++; }
    if (absent && last_entry(absent) >= 0) {
        fprintf(stderr, "FAIL %s: %s admitted from the shared folder\n", tag, absent);
        fail++;
    }
    return fail;
}

/** @brief Runs the spyro-3, spyro-2, spyro-1, no-game and explicit-folder cases over one scratch tree.
 * @return 0 when all pass. */
int main(void) {
    const char *tmp = getenv("TMPDIR");
    char p[700];
    SDL_setenv_unsafe("OPENPETE_TEXPACK_PREFETCH", "0", 1);
    SDL_unsetenv_unsafe("OPENPETE_TEXPACK_DIR");
    snprintf(s_data, sizeof s_data, "%s/texture_pack_game_dir_test.%llu",
             tmp && *tmp ? tmp : "/tmp", (unsigned long long)SDL_GetTicksNS());
    static const char *const dirs[] = { "", "/assets", "/assets/textures",
                                        "/assets/textures/spyro-1", "/assets/textures/spyro-3" };
    for (size_t i = 0; i < sizeof dirs / sizeof dirs[0]; i++) {
        snprintf(p, sizeof p, "%s%s", s_data, dirs[i]);
        make_dir(p);
    }
    static const char *const files[] = { "ui_atlas.png", "title_ui.png",
                                         "spyro-1/title_ui.png", "spyro-3/hud.png" };
    for (size_t i = 0; i < sizeof files / sizeof files[0]; i++) {
        snprintf(p, sizeof p, "%s/assets/textures/%s", s_data, files[i]);
        touch(p);
    }

    static const char *const s3[] = { "hud", NULL };
    static const char *const s1[] = { "ui_atlas", "title_ui", NULL };
    static const char *const ov[] = { "ui_atlas", "title_ui", NULL };
    int fail = 0;
    fail += check_case("spyro-3", "spyro-3", 1, s3, "ui_atlas");
    fail += check_case("spyro-2", "spyro-2", 0, NULL, "ui_atlas");
    fail += check_case("spyro-1", "spyro-1", 3, s1, NULL);
    if (count_entry("title_ui") != 2) {
        fprintf(stderr, "FAIL spyro-1: %d title_ui entries, want 2\n", count_entry("title_ui"));
        fail++;
    } else {
        const char *dir = src_at(pack_at(last_entry("title_ui"))->src)->dir;
        size_t n = strlen(dir);
        if (n < 8 || strcmp(dir + n - 8, "/spyro-1") != 0) {
            fprintf(stderr, "FAIL spyro-1: the winning title_ui comes from %s\n", dir);
            fail++;
        }
    }
    fail += check_case("no game", "", 0, NULL, "ui_atlas");
    snprintf(p, sizeof p, "%s/assets/textures", s_data);
    texture_pack_set_dir_override(p);
    fail += check_case("--texpack-dir on spyro-3", "spyro-3", 2, ov, "hud");
    texture_pack_set_dir_override(NULL);

    for (size_t i = 0; i < sizeof files / sizeof files[0]; i++) {
        snprintf(p, sizeof p, "%s/assets/textures/%s", s_data, files[i]);
        remove(p);
    }
    for (size_t i = sizeof dirs / sizeof dirs[0]; i-- > 0;) {
        snprintf(p, sizeof p, "%s%s", s_data, dirs[i]);
        SDL_RemovePath(p);
    }
    if (fail) return 1;
    printf("texture_pack_game_dir_test: OK\n");
    return 0;
}
