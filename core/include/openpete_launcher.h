/* openpete_launcher.h - the launcher common to every game: the disc library,
 * the launcher window and its Vulkan device, and the screens drawn on it.
 *
 * Before the game runs, the launcher resolves which disc boots (an --ingest
 * copy into the library, an explicit --disc, the library's one entry of a
 * named game, the selector, or the drop screen when the library is empty),
 * shows the waits of the ingest copy, the first-boot module build
 * and the mod compile, and hands the game the window, the Vulkan device and
 * the imgui context it created (openpete_launcher_handoff). The screens draw
 * through imgui on that device (openpete_native_launcher_present); there is
 * no second renderer.
 *
 * The window and device open lazily: when a screen has to show, or at the
 * hand-off of a windowed run. A run whose identification needs no screen
 * creates them only at the hand-off, after the game is identified. Headless
 * runs open nothing.
 *
 * Library layout, wherever openpete_paths_data_dir puts writable data:
 *
 *   library/<first 16 hex digits of the disc's SHA-256>/
 *     disc.bin, disc.cue     ingested copy (cue synthesized)
 *     meta.toml              label / source / sha256 / last_played / game
 *     modules/...            the game's recompiled module, when it has one
 *     build-failed.toml      the build id and step of a failed module build
 *   library/.lock            held by the one launcher process acting on the library
 *
 * One library serves every game; an executable lists the entries recorded
 * for its own game and the unidentified ones.
 */
#ifndef OPENPETE_LAUNCHER_H
#define OPENPETE_LAUNCHER_H

#include <stddef.h>

#include "openpete.h" /* openpete_options_t */
#include "openpete_thread_roles.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A disc image the game knows by content hash, labelled in the library. */
typedef struct openpete_launcher_known_disc {
    const char* sha256;   /* 64 lowercase hex digits */
    const char* label;
} openpete_launcher_known_disc;

/* Where the launcher's 3D title is fitted (openpete_launcher_game.title_emit),
 * in window pixels. */
typedef struct openpete_launcher_title {
    float x0;     /* the first glyph's left edge */
    float cy;     /* the glyphs' vertical centre */
    float width;  /* the first glyph's left edge to the last glyph's right edge */
    float gap;    /* the space after each glyph but the last */
    int   tick;   /* turning-light phase, in game ticks */
} openpete_launcher_title;

/* One glyph of the 3D title as posed: the rect over its vertices in window
 * pixels and the lit colour (0xAABBGGRR) of its front face, the face whose
 * normal points most toward the reader. */
typedef struct openpete_launcher_title_glyph {
    float    x0, y0, x1, y1;
    int      face;
    unsigned rgba;
} openpete_launcher_title_glyph;

/* What the launcher needs from a game: one entry per linked game, and one
 * neutral descriptor (no game id) that lists them for the pick made before
 * any game is installed. */
typedef struct openpete_launcher_game openpete_launcher_game;
struct openpete_launcher_game {
    /* Registered game id: the entries it lists. NULL before a game is
     * installed: every entry is listed, and the screens carry no game name. */
    const char* game_id;
    const char* display_name;   /* the screens' subtitle; NULL for none */
    const openpete_launcher_known_disc* known_discs;   /* NULL for none */
    int known_disc_count;
    /* The recompiled module path of a library entry for this game, written
     * into out; returns 0, or -1 when the game loads no module from the
     * library (a static build). Names the game through g, never through the
     * installed game. NULL for a game with none. */
    int (*module_path)(const openpete_launcher_game* g, const char* entry_dir, char* out,
                       size_t cap);
    /* The display name of a registered game id, prefixed to the selector's
     * label of an entry recorded for it; NULL for no prefix. */
    const char* (*game_name)(const char* game_id);
    /* A per-game entry's build record, opaque to the launcher. */
    const void* build;
    /* Install this game as the running game before its jobs run, on the
     * launcher's thread; NULL in the neutral descriptor. */
    void (*install)(const openpete_launcher_game* g);
    /* Build this game's module from a disc into a path (the first-boot
     * pipeline); returns 0, -2 when the job was asked to stop
     * (openpete_launcher_job_cancelled), -1 on failure. NULL for a game
     * without the pipeline. Runs with the game installed. */
    int (*build_module)(const openpete_launcher_game* g, const char* disc_path,
                        const char* out_module_path);
    /* Bring this game's launcher asset cache up to date for a library disc
     * (its path and the content hash its meta.toml records), rerunning the
     * asset extraction when the cache is not current; context names what
     * started it ("launch-time", "ingest", "pick"). Returns 0 when the
     * cache is current or rewritten, 1 when a failed marker of this build
     * skips it, -1 on a failure (the marker written), -2 when the job was
     * asked to stop. Runs in the `ingest` role with the game installed.
     * NULL for a game without launcher assets. */
    int (*update_assets)(const openpete_launcher_game* g, const char* disc_path, const char* disc_sha256,
                  const char* context) OP_SLOT(ingest);
    /* Read this game's glyph models from its launcher asset cache, replacing
     * the ones read before; returns 0 when they are ready, -1 when the cache
     * holds none. Needs no install. NULL for a game without them. */
    int (*title_load)(const openpete_launcher_game* g);
    /* Emit a string as this game's 3D title from the glyph models title_load
     * read: openpete_hud_vert triangles (x, y in window pixels, z a view-Z)
     * into out (cap vertices), the cap height into cap_h and up to glyph_cap
     * posed glyphs into glyphs (NULL for none); returns the vertex count, 0
     * when none are loaded. Needs no install. NULL for a game without them. */
    int (*title_emit)(const openpete_launcher_game* g, const char* text, const openpete_launcher_title* t,
                      void* out, int cap, float* cap_h, openpete_launcher_title_glyph* glyphs, int glyph_cap);
    /* The neutral descriptor's per-game entries, one per linked game; NULL
     * and 0 in a per-game entry. */
    const openpete_launcher_game* const* games;
    int game_count;
    /* 1 when the executable can get a module for this game (it needs no
     * first-boot build, or the build's inputs are staged beside it): the
     * game page draws a box for it. 0 in the neutral descriptor. */
    int on_page;
    /* Read this game's title logo from its launcher asset cache: width *
     * height RGBA texels, rows top to bottom, allocated with malloc for the
     * caller to free; NULL when the cache holds none. NULL for a game
     * without launcher assets. */
    unsigned char* (*load_logo)(const openpete_launcher_game* g, int* w, int* h);
    /* Read this game's box picture from its launcher asset cache, in
     * load_logo's form; NULL when the cache holds none. The page reads it
     * once, then again after each openpete_launcher_picture_changed. NULL
     * for a game without launcher assets. */
    unsigned char* (*load_picture)(const openpete_launcher_game* g, int* w, int* h);
    /* Return the display name of one of this game's levels, by the level id
     * its launcher cache's domes are recorded under (the game's level table:
     * "stone_hill" -> "Stone Hill"); NULL for an id the table does not hold.
     * NULL for a game without launcher assets. */
    const char* (*level_name)(const openpete_launcher_game* g, const char* level);
};

struct rhi_device;

typedef int (*openpete_launcher_task_fn)(void* userdata);

/** @brief Start the launcher for one game and set whether its screens may show.
 *
 * Call before any other launcher call. An executable linking several games
 * calls it first with a descriptor naming no game, before any game is
 * installed, to pick the disc; the installed game's entry then calls it
 * again with its own descriptor, and the window and device opened so far
 * stay. The window opens at --launcher-window's size, else at an explicit
 * game window size (--window), else at 1280x800, fitted to the display,
 * from the options it is opened with: the game-neutral ones for a screen
 * before identification. A window first opened at the hand-off takes the
 * game window's size (openpete_game_window_size) from the full
 * resolution.
 * @param game The calling game; must outlive the launcher.
 * @param neutral The game-neutral options; must outlive the launcher.
 * @param ui Non-zero when screens may show (a windowed run); 0 for a headless
 *           run or a batch mode, which then open no window. */
void openpete_launcher_begin(const openpete_launcher_game* game,
                             const openpete_options_t* neutral, int ui);

/** @brief Resolve the disc this boot runs through the library, showing the drop screen or the version selector when one is needed.
 *
 * Before a game is installed (the neutral descriptor, the pick) the
 * launcher also prepares the picked entry's game: the module of every
 * library game whose stamped module path holds no file is rebuilt at
 * launch (in the background while screens show, inline headless, one game
 * at a time, skipping an entry whose failed-build marker names this build),
 * a disc dropped on a screen is ingested, its module built, and the
 * screens return to the selector, and the picked entry's game is installed
 * and its module built before the pick returns. --ingest and a bare image
 * argument ingest, build and boot the ingested entry; --game boots that
 * game's most recently played entry.
 *
 * --ingest copies the image into the library and boots it; an explicit
 * --disc or --exe-path leaves the library untouched; otherwise the selector
 * picks among several entries, and among any number while the launcher
 * names no game (a disc dropped on it is ingested and boots instead), one
 * entry of a named game boots without it, the most recently played boots
 * without screens, and an empty library opens the drop screen. The harness
 * variable OPENPETE_LAUNCHER_DROP acts as a drop on whichever of these
 * applies, and without screens names the disc itself. A second call after an entry booted (the pick made before a game
 * was installed) boots that entry again without a scan or a screen, with
 * the module path the now-installed game names for it. When the launcher's device cannot be created the player is told
 * (openpete_launcher_vk_failure) and the selector falls back to the most
 * recent entry; the drop screen then has no fallback and the run ends.
 * @param opts The options; receives disc_path, and ingest_path from a drop.
 * @param module_path Receives the booted entry's module path, "" for none.
 * @param module_cap Its capacity.
 * @param exit_now Set to 1 when the player quit the drop screen, the
 *                 version selector or a progress view (the copy and build
 *                 stop first, openpete_launcher_quit_taken).
 * @return OPENPETE_EXIT_OK; 1 after telling the player the library could
 *         not be read or the image could not be added; or
 *         OPENPETE_EXIT_SETUP_ERROR when the drop screen is needed and the
 *         device cannot be created, or, without screens, when the picked
 *         entry's module build failed or its failed-build marker names this
 *         build, or the --ingest image was refused before the copy (with
 *         screens a refusal or a failed build shows the game page with its
 *         message panel instead). */
int  openpete_launcher_resolve(openpete_options_t* opts, char* module_path,
                               size_t module_cap, int* exit_now);

/** @brief Take the library lock: one launcher process acts on a data root at a time.
 *
 * An exclusive, non-blocking lock on library/.lock (flock on POSIX,
 * LockFileEx on Windows), held from the pick until the hand-off or
 * openpete_launcher_close. The library scan, every ingest and every module
 * build of the launcher run under it.
 * @return 0 when taken (or already held), -1 when another process holds it,
 *         -2 when the lock file cannot be opened or locked. */
int  openpete_launcher_lock(void);

/** @brief Show a refusal on the launcher's game page and wait for the next command, which quits: the form of a launch that may do nothing (another process holds the library lock).
 *
 * Opens the launcher's window without the pipeline precompile and with the
 * pipeline cache in memory only, so the run writes no pipeline cache; draws
 * the message panel with no box; any command, a click, a dropped disc or
 * the window closing quits. Then closes everything it opened.
 * @param text The message.
 * @return 0 after the quit, -1 when screens cannot show (headless, or no device). */
int  openpete_launcher_refuse(const char* text);

/** @brief Report whether the launcher job running on the calling thread was asked to stop, or the player quit during work.
 *
 * A launcher job (a module rebuild, an asset job) is stopped when the player
 * picks another game or ingests a disc; every job, task and compiler child
 * stops when the player quits a progress view (openpete_launcher_quit_taken).
 * The first-boot build's compiler commands and the mod compile poll this
 * while they run (openpete_host_spawn_argv_stoppable) and are killed on a
 * stop; the ingest copy reads it per chunk.
 * @return 1 when the calling thread's work was asked to stop, else 0. */
int  openpete_launcher_job_cancelled(void);

/** @brief Report the box picture render's progress from its job thread: step @p done of @p total; a total of 0 ends the report.
 *
 * While a report stands, a launcher waiting for its asset job after the
 * build holds the progress screen on a "RENDERING PREVIEW" step with this
 * progress as its bar, and presents, which the render's draw needs.
 * @param done The steps done.
 * @param total The steps, or 0. */
void openpete_launcher_preview_progress(int done, int total);

/** @brief Report from any thread that a game's cached box picture was written or marked failed: the game page rereads every box's picture (openpete_launcher_game.load_picture) at its next present. */
void openpete_launcher_picture_changed(void);

/** @brief Return the stop flag of the job running on the calling thread, for its helper threads to adopt.
 *
 * @return The handle, or NULL when the thread runs no job. */
void* openpete_launcher_job_stop_handle(void);

/** @brief Make the calling thread read a job's stop flag in openpete_launcher_job_cancelled.
 *
 * @param handle A handle from openpete_launcher_job_stop_handle, or NULL to
 *        read none. */
void openpete_launcher_job_stop_adopt(void* handle);

/** @brief Report whether the player quit a progress view: the work is stopping and the run ends in the launcher.
 *
 * @return 1 once the quit is taken, else 0. */
int  openpete_launcher_quit_taken(void);

/** @brief Return this executable's build id: the configured version joined with the executable's size and modification time.
 *
 * Failed-build markers and the launcher asset cache record it, so a
 * relinked executable never matches an older record, even when the
 * configured version is unchanged (a rebuild without a reconfigure).
 * @return The id, valid for the process's life. */
const char* openpete_launcher_build_id(void);

/** @brief Count the launcher jobs in flight: a module build of an installed game, from its start to its end.
 *
 * openpete_game_build_install is refused while it is non-zero, so no job's
 * game changes under it.
 * @return The count. */
int  openpete_launcher_jobs_in_flight(void);

/** @brief Record a failed module build in the library entry this boot resolved: a failed-build marker naming this executable's build id.
 *
 * Does nothing for a boot that named its disc itself (--disc). The launch-
 * time rebuild skips an entry whose marker names the running build, and a
 * pick of the entry refuses it headless. */
void openpete_launcher_mark_build_failed(void);

/** @brief The game recorded on the library entry this boot resolved.
 *
 * @return The game id, "" for an unidentified entry, or NULL when the boot
 *         named its disc itself (--disc, --exe-path) or booted no entry. */
const char* openpete_launcher_selected_game(void);

/** @brief Show a progress stage on the launcher, opening its window when a screen may show.
 *
 * Wired as the progress sink of the ingest copy, the first-boot module
 * build and the mod compile. A no-op without screens and after the
 * hand-off. Called from inside openpete_launcher_run_task's worker it only
 * stores the update, which the runner draws on the launcher's thread.
 * @param stage The stage text.
 * @param done Completed units.
 * @param total Total units, or 0 for no bar. */
void openpete_launcher_progress(const char* stage, int done, int total);

/** @brief Run a blocking stage on a worker thread while the launcher's thread keeps its window drawn and responsive.
 *
 * The stage must not run on the window's thread: a Windows title-bar drag
 * traps that thread in the OS modal move loop. Blocks until fn returns;
 * meanwhile the launcher drains events and redraws the last progress every
 * 16 ms and from an event watch on window expose and move. The window opens
 * at the first progress report. fn runs inline without screens, after the
 * hand-off, or when the worker cannot start. Not reentrant.
 * @param fn The stage.
 * @param userdata Passed to fn.
 * @return fn's return value. */
int  openpete_launcher_run_task(openpete_launcher_task_fn fn, void* userdata);

/** @brief Run a stage that uses every core (the first-boot module build) as openpete_launcher_run_task does, with the launcher's pipeline compile paused for its duration.
 *
 * Each compile worker finishes the pipeline it holds and starts no other
 * until the stage returns (openpete_native_launcher_compile_pause).
 * @param fn The stage.
 * @param userdata Passed to fn.
 * @return fn's return value. */
int  openpete_launcher_run_task_exclusive(openpete_launcher_task_fn fn, void* userdata);

/** @brief Hand the window, the device and the imgui context to the game, creating them now when no screen did.
 *
 * Windowed runs only; a headless run hands over nothing. After the hand-off
 * no launcher screen shows. A fullscreen toggle the player made in the
 * launcher sets opts->fullscreen, and a resize or maximize sets
 * opts->window_w/h or opts->window_maximized, over every other source. When the device cannot be created the player
 * is told and opts->native_unavailable is set: the disc is named by now, so
 * the run continues on PsyCross's GL window.
 * @param opts The options from the full resolution.
 * @return OPENPETE_EXIT_OK. */
int  openpete_launcher_handoff(openpete_options_t* opts);

/** @brief Present one frame of the launcher's progress screen on a device: the title, the step chip and the bar.
 *
 * The launcher's own waits and the renderer's pipeline precompile (after
 * the hand-off, on the device it adopted) draw through this one screen. It
 * reads no launcher state besides the OPENPETE_LAUNCHER_SHOT readback
 * marks, so it draws on a start that never showed a launcher screen. The
 * step chip names the stage's step in sentence case ("COMPILING SHADERS"
 * reads "Compiling shaders"); a counted stage ("COMPILING MODS",
 * "COMPILING SHADERS") appends (done/total), or (done) while total is 0;
 * the bar fills by done/total. The first frame
 * drawn this way is read back as the screen "precompile" when
 * OPENPETE_LAUNCHER_SHOT is set. Display owner only.
 * @param dev The device presented on; NULL for the launcher's own.
 * @param name The game's display name for the subtitle; NULL or "" for none.
 * @param stage The stage text.
 * @param done Completed units.
 * @param total Total units, or 0 for an empty bar.
 * @return 1 when a frame was drawn, 0 when the frame begin was refused or
 *         the device has no imgui context. */
int  openpete_launcher_draw_progress(struct rhi_device* dev, const char* name,
                                     const char* stage, int done, int total);

/** @brief Destroy whatever the launcher opened, for a run that ends before the hand-off. */
void openpete_launcher_close(void);

/** @brief Tell the player the Vulkan device could not be created: a message box naming the reason, and the log.
 *
 * The reason is always logged (and so written to the log file). The box
 * shows in a windowed run, except under gamescope (GAMESCOPE_WAYLAND_DISPLAY
 * set), where SDL's zenity box is not displayed and would block until the
 * compositor exits, and except when the harness variable
 * OPENPETE_MSGBOX_SKIP is set, so an unattended run does not block. The run
 * then takes the same branch as after a dismissed box.
 * @param why The reason, a sentence.
 * @param continues Non-zero when the run continues on PsyCross's GL window,
 *                  0 when it ends. */
void openpete_launcher_vk_failure(const char* why, int continues);

/** @brief Resolve the serial and library hash of a disc, the keys of openpete.toml's [disc.*] scopes.
 *
 * The serial comes from the image's SYSTEM.CNF (a few sectors). The hash is
 * read back from the library entry whose disc.cue or disc.bin is the same
 * file, recorded at ingest; a disc outside the library resolves a serial and
 * no hash, so a [disc.SHA] scope does not apply to it. With no disc nothing
 * is resolved.
 * @param disc_path The identified disc, or NULL or empty for none.
 * @param serial Receives the serial, or NULL.
 * @param serial_cap Its capacity.
 * @param sha Receives the library entry's hash, or NULL.
 * @param sha_cap Its capacity.
 * @return 0 when a serial or a hash was resolved, else -1. */
int  openpete_library_disc_identity(const char* disc_path, char* serial, size_t serial_cap,
                                    char* sha, size_t sha_cap);

/** @brief Find a disc of a game in the library: the most recently played entry recorded for it.
 *
 * Reads each entry's meta.toml; an entry recorded for no game is
 * identified by its disc's serial without rewriting meta.toml. Any disc
 * of the game qualifies; no release is checked. Reads only, so it runs
 * from any thread and outside the launcher.
 * @param game A game id ("spyro-2").
 * @param cue Receives the entry's disc.cue path.
 * @param cue_cap Its capacity.
 * @return 0 when an entry's disc.cue exists, -1 otherwise. */
int  openpete_library_game_disc(const char* game, char* cue, size_t cue_cap);

/* Return to the launcher (the settings menu's EXIT GAME).
 *
 * A game session whose entry the player picked on the game page ends at
 * EXIT GAME through the ordinary teardown (cards, settings, mods, threads),
 * and the process then starts the launcher again from a fresh image: execv
 * of the executable on POSIX (the same process id), a new process (SDL_CreateProcessWithProperties) on
 * Windows. The relaunch carries OPENPETE_LAUNCHER_RETURN, read and removed
 * from the environment at entry (openpete_launcher_return_arm), which names
 * the return count, the game exited and the game window's last state; the
 * returned launcher shows the game page with that game's box focused and
 * its window in that state. Every other start (a --disc or bug-report
 * replay, a --game or --ingest boot that showed no page, headless) exits at
 * EXIT GAME as any quit does. */

/** @brief Arm the return at process entry: keep argv for the relaunch, read and remove OPENPETE_LAUNCHER_RETURN, register the relaunch with atexit.
 *
 * Call first in main, before anything registers an atexit handler, so the
 * relaunch runs after every other handler (the log file's close among them).
 * @param argc The argument count.
 * @param argv The arguments as the process received them. */
void openpete_launcher_return_arm(int argc, char** argv);

/** @brief Ask for the return to the launcher when this session's entry was picked on the game page.
 *
 * The caller then requests the shutdown (openpete_request_shutdown) either way.
 * @return 1 when the process will relaunch the launcher after its teardown, 0 when it exits. */
int  openpete_launcher_return_request(void);

/** @brief Withdraw a requested return and refuse later requests: the window closed, a quit signal or the quit key arrived, so the process ends.
 *
 * Async-signal-safe: two atomic stores. */
void openpete_launcher_return_cancel(void);

/** @brief Withdraw a requested return when the session's exit status is not OPENPETE_EXIT_OK.
 *
 * @param rc The game entry's exit status. */
void openpete_launcher_return_settle(int rc);

/** @brief Report how many returns to the launcher preceded this process image.
 *
 * @return The count read from OPENPETE_LAUNCHER_RETURN, 0 for a first start. */
int  openpete_launcher_return_count(void);

/** @brief Return the game the previous image exited from.
 *
 * @return The game id, or NULL for a first start. */
const char* openpete_launcher_return_game(void);

/** @brief Write the previous image's game window state into the launcher's options: fullscreen, maximized or the windowed size.
 *
 * No-op for a first start. The window's position is handed to the window
 * creation separately (openpete_native_launcher_set_position).
 * @param neutral The game-neutral options the launcher opens with. */
void openpete_launcher_return_apply(openpete_options_t* neutral);

/** @brief Report whether the player picked this session's entry on the game page (and not by --disc, --game, --ingest or without screens).
 *
 * @return 1 when picked on the page, else 0. */
int  openpete_launcher_picked_on_page(void);

#ifdef __cplusplus
}
#endif

#endif /* OPENPETE_LAUNCHER_H */
