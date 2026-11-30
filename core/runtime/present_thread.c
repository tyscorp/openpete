/* The present thread: the consumer half of eager production.
 *
 * The thread running the guest extracts every scene of a span while the
 * guest is idle and publishes them into the scene ring (native_render.c),
 * each tagged with the instant its animation alpha was computed for. This
 * thread sleeps until the earliest pending target, picks the pending scene
 * nearest that instant, composes it and presents it -- through the next
 * tick's execution, which is the whole point: the display no longer waits
 * for the sim thread, and the sim thread never waits for the display.
 *
 * Ownership: from set_active(1) until set_active(0) returns, this thread is
 * the only one issuing RHI frames. The guest-side producer touches the
 * device only through persistently-mapped arena writes, which the terrain
 * cache's retirement window keeps clear of any frame in flight. Everything
 * else the compose reads was copied into the ring slot at publish time.
 *
 * Pacing: the producer put the targets on the grid; decimation shows up as
 * targets that skip slots, and a late scene (its target already passed when
 * it was published) is shown at once rather than held for a slot that is
 * gone. Alpha binds at consume time: pick() takes the nearest pending scene
 * and retires the older ones unpresented.
 *
 * Two steps, like the extraction itself: the scene for the next instant is
 * RENDERED into a stage image right after the previous frame goes out, while
 * the display is still showing that one; at the instant, what is left is an
 * acquire and a blit (rhi_present_stage). The render -- 0.3 ms on a light
 * scene, up to 1.5 ms on a heavy vista, draw-call bound -- was the whole
 * residual when it sat between the instant and the vblank.
 *
 * Under a vsynced (FIFO) swapchain the display's vblanks are the only
 * instants a frame can appear, and every timestamp this engine takes itself
 * is a SUBMIT time. The driver's present_wait returns at the flip, and from
 * those flips this thread fits the vblank LATTICE (a base and a period) the
 * planner then puts its targets on -- so a target IS a vblank, the
 * animation instant (target - lag) is exact, and the scene for vblank k is
 * composed right after vblank k-1 flips: earliest possible, which is free
 * under FIFO (the frame waits in the queue for its vblank), and it turns a
 * late wake-up into slack instead of a doubled refresh. Without flips (no
 * present timing, mailbox/immediate) it falls back to submitting at the
 * target, as the lattice never locks.
 */
#include "openpete_present_thread.h"
#include "openpete_env_rows.h"
#include "openpete_crash.h"

#include "openpete.h"
#include "openpete_time.h"
#include "openpete_native_render.h"
#include "openpete_native_vram.h"
#include "openpete_pace_log.h"
#include "openpete_profile.h"
#include "openpete_eager_ladder.h"  /* op_eager_cost_ema */
#include "openpete_log.h"
#include "openpete_config.h"     /* openpete_config_env */
#include "openpete_psx.h"        /* openpete_psx_get_ram */

#include <SDL3/SDL.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <stdio.h>
#include <math.h>
#include "openpete_thread_roles.h"

static struct {
    SDL_Thread    *thr;
    SDL_Mutex     *mx;
    SDL_Condition *cv;        /* activate / kick / quit */
    SDL_Condition *idle_cv;   /* a compose finished */

    /* The thread owns the display. Written under mx by set_active;
     * read without it by openpete_present_thread_active on every thread,
     * the present thread's own pace records included: atomic. */
    _Atomic int active;
    unsigned activation;      /* bumped by every set_active 0 -> 1 transition */
    int  busy;                /* a compose is in flight right now */
    int  quit;

    openpete_present_thread_cb cb; void *cb_ctx;

    /* census */
    /* Scenes that went out. Written by this thread under mx, read without mx
     * by the sim thread's planner (openpete_present_thread_presents): a
     * relaxed atomic. */
    _Atomic unsigned presents;
    unsigned  presents_inter; /* of those, scenes of kind OP_PACE_INTERMEDIATE */
    unsigned  refused;        /* compose ran but the swapchain declined */
    unsigned  late;           /* compose instant already passed when picked */
    int       late_run;       /* consecutive late presents */
    int       drop_cooldown;  /* presents until another queue-drain drop may fire */
    unsigned  late_drops;     /* staged frames dropped to drain the present queue */
    op_time_t late_ns;        /* summed lateness */
    op_time_t late_max_ns;
    /* The two cost averages. Written by this thread only, read without mx
     * by the sim thread's planner (openpete_present_thread_cost_ns):
     * relaxed atomics, each word read whole, no other data published. */
    _Atomic op_time_t render_ema;  /* render into a stage image, per scene */
    _Atomic op_time_t present_ema; /* acquire + blit + present, per frame */
    _Atomic op_time_t service_ema; /* busy time per present: renders, acquires and present steps, no deliberate wait */
    op_time_t service_acc;    /* busy time since the last present, folded into service_ema at the next one */
    /* Scene picks and the picks that found no pending scene due at the pick
     * instant. Written by this thread only, read without mx by the sim
     * thread's planner: relaxed atomics. */
    _Atomic unsigned picks;
    _Atomic unsigned starved;
    SDL_AtomicInt rewarm;     /* renders left in which a cost below an average replaces it (openpete_present_thread_rewarm) */
    unsigned  render_refused; /* the render frame could not begin (rebuild pending, fence bound) */
    unsigned  discarded;      /* staged frames never presented (deactivated, stages rebuilt) */
    int       acq_first;      /* acquire before rendering: set by a refused present step */
    int       acq_ok_run;     /* consecutive presents made in acquire-first order */
    int       pre_held;       /* an image acquired ahead of the next render is held */
    int       last_kind;      /* kind of the last scene rendered, for a shed with no scene */
    int       staged_on;      /* render into stage images ahead of the instant (OPENPETE_PT_STAGED) */
    int       acq_first_ok;   /* a refused present may switch to acquire-first (OPENPETE_PT_ACQ_FIRST) */
    unsigned  acq_first_entries;  /* switches from render-first to acquire-first order */
    unsigned  acq_first_renders;  /* renders made on an image acquired before them */
    unsigned  acq_first_refused;  /* acquires refused before a render: renders not made */
    int       flip_pending;   /* a present is queued whose flip has not been observed */
    int       flip_holdoff;   /* presents left to make without a flip wait, after a timeout */
    unsigned  flips;          /* flips observed (present_wait returned at one) */
    unsigned  flip_timeouts;  /* the wait ran to its bound without a flip */
    op_time_t flip_over_ns;   /* summed overrun of the wait past its bound */
    op_time_t flip_over_max_ns;
    unsigned  drains;         /* set_active(0) calls */
    op_time_t drain_wait_ns;  /* time the caller spent waiting at a drain */
    op_time_t drain_wait_max_ns;
} s_pt;

static int s_enabled = -1;

/* The present instant's guard after the previous vblank, and the least
 * lead a frame needs to make its vblank (the driver: a submit 0.33 ms
 * before a vblank still made it, one 0.13 ms before did not). The guard is
 * NOT the smallest that keeps the frame off the previous vblank (0.3 ms
 * did): a present issued 0.35 ms after a vblank BLOCKED inside the driver
 * for ~1.5 ms, until ~0.2 ms before the next -- measured at 0.3 (blocks),
 * 0.9 and 1.5 (do not) -- and a thread stuck in the present cannot render
 * the next frame ahead. At 0.9 the present returns in ~20 us and a 1.5 ms
 * render still finishes 0.6 ms before the following instant. */
enum { PT_COMPOSE_GUARD_NS = 900000, PT_MIN_LEAD_NS = 800000, PT_FLIP_HOLDOFF = 3 };

/* Presents the thread makes in acquire-first order after a refused present
 * step before it returns to render-first order; any refusal in between
 * restarts the count. */
enum { PT_ACQ_FIRST_EXIT = 8 };

/** @brief Report whether OPENPETE_PT_DBG enables the present thread's timing trace.
 *
 * The trace writes the thread's waits, composes and lattice fits to stderr
 * in microseconds relative to the lattice origin, bounded at PT_DBG_MAX
 * lines. Any value not starting with '0' enables it; read once.
 * @return 1 when the trace is on, else 0. */
static int pt_dbg(void)
{
    static int on = -1;
    if (on < 0) { const char *e = op_envrow_get("OPENPETE_PT_DBG"); on = (e && *e && *e != '0'); }
    return on;
}
static int s_dbg_n;
#define PT_DBG_MAX 60000

/* The vblank lattice: v(n) = base + n * period, least-squares over the last
 * LAT_WINDOW observed flips. Each flip's n is the nearest lattice index
 * under the current fit, so a refresh that showed nothing (a doubled frame)
 * simply skips an n -- the fit is of the DISPLAY's clock, not of our
 * presents. The period from the display mode (479.990 Hz) is only the seed:
 * the measured one differed from it by 2e-5, which walked the submit phase
 * a full slot every ~50 s and put a doubled refresh at every wrap. */
enum { LAT_WINDOW = 128, LAT_FIT_MIN = 32, LAT_LOCK_MIN = 48, LAT_CLEAN_RUN = 24, LAT_OUT_RUN = 8 };
static struct {
    int64_t  t[LAT_WINDOW];   /* flip time, relative to t0 */
    int64_t  n[LAT_WINDOW];   /* lattice index */
    int      cnt, head;
    int64_t  t0;              /* the first flip of this fit */
    double   base, period;    /* v(n) = t0 + base + n * period */
    int      locked;
    int      run_out;         /* consecutive rejected flips */
    int      run_clean;       /* consecutive flips within an eighth of a slot */
    uint64_t last_id;
    unsigned outliers, resets;
} s_lat;

/** @brief Convert an op_now() time to microseconds relative to the lattice origin, for the debug trace.
 *
 * @param t Time on the op_now() clock.
 * @return t - s_lat.t0 in microseconds. */
static double dbg_rel(op_time_t t) { return (double)(t - s_lat.t0) / 1000.0; }

/** @brief Trace the reason for a lattice reset on stderr when the debug trace is on and a fit exists.
 *
 * Writes nothing when the fit is empty or PT_DBG_MAX lines have been written.
 * @param why The reason.
 * @param id The flip id that triggered the reset, 0 when none. */
static void lattice_reset_why(const char *why, uint64_t id)
{
    if (pt_dbg() && s_lat.cnt && s_dbg_n < PT_DBG_MAX) {
        s_dbg_n++;
        fprintf(stderr, "[pt] lattice RESET (%s) id=%llu last=%llu cnt=%d period=%.2f\n",
                why, (unsigned long long)id, (unsigned long long)s_lat.last_id, s_lat.cnt, s_lat.period / 1000.0);
    }
}
/** @brief Discard the lattice fit and its lock, counting a reset when a fit existed.
 *
 * Empties the flip window and clears the lock, the last flip id and the
 * outlier and clean-run counters. The next flip re-seeds the origin and
 * period. */
static void lattice_reset(void)
{
    if (s_lat.cnt) s_lat.resets++;
    s_lat.cnt = s_lat.head = 0; s_lat.locked = 0; s_lat.last_id = 0;
    s_lat.run_out = s_lat.run_clean = 0;
}

/** @brief Feed one observed flip into the vblank lattice fit and update its lock state.
 *
 * The mutex is held. A flip id at or below the last one (ids restart on a
 * swapchain rebuild) resets the fit. The first flip sets the origin and takes
 * seed_period as the period (a seed of 0 or less leaves the fit empty). Later
 * flips take the nearest lattice index. Once LAT_FIT_MIN flips are held, a
 * flip more than a quarter period off the fit is an outlier and is dropped;
 * LAT_OUT_RUN in a row reset the fit. An accepted flip enters a
 * LAT_WINDOW-entry window and the base and period are refitted by least
 * squares, the period only from LAT_FIT_MIN flips on; a period outside 1 %
 * of seed_period resets the fit. The lattice locks at LAT_LOCK_MIN flips
 * after LAT_CLEAN_RUN consecutive flips within an eighth of a period of the
 * fit.
 * @param id Flip id from the present wait.
 * @param t Flip time on the op_now() clock.
 * @param seed_period The display mode's refresh period in nanoseconds. */
static void lattice_observe(uint64_t id, op_time_t t, double seed_period)
{
    /* Ids restart at 1 on a swapchain rebuild: a new surface, a new clock. */
    if (s_lat.cnt && id <= s_lat.last_id) { lattice_reset_why("id", id); lattice_reset(); }
    s_lat.last_id = id;
    if (!s_lat.cnt) {
        if (seed_period <= 0.0) return;
        s_lat.t0 = t; s_lat.base = 0.0; s_lat.period = seed_period;
        s_lat.t[0] = 0; s_lat.n[0] = 0; s_lat.cnt = 1; s_lat.head = 1;
        return;
    }
    const double rel = (double)(t - s_lat.t0);
    const double fn = (rel - s_lat.base) / s_lat.period;
    const int64_t n = (int64_t)floor(fn + 0.5);
    const double resid = rel - (s_lat.base + (double)n * s_lat.period);
    /* A flip a quarter-slot off the lattice is the thread waking late from
     * the wait (or a frame the display took a refresh late), not the
     * display moving; it would drag the fit. Judged once the fit has
     * something to judge against. */
    if (s_lat.cnt >= LAT_FIT_MIN && fabs(resid) > s_lat.period * 0.25) {
        s_lat.outliers++;
        /* A run of them is not noise but a fit that is wrong (locked on a
         * level-load transient, where frames miss vblanks and the driver
         * signals a superseded present when it is discarded, not when
         * anything flipped): the flips are where they are, and a lattice
         * that keeps rejecting them would stay wrong for good. */
        if (++s_lat.run_out >= LAT_OUT_RUN) { lattice_reset_why("outliers", id); lattice_reset(); }
        return;
    }
    s_lat.run_out = 0;
    s_lat.run_clean = fabs(resid) < s_lat.period * 0.125 ? s_lat.run_clean + 1 : 0;
    s_lat.t[s_lat.head] = (int64_t)rel; s_lat.n[s_lat.head] = n;
    s_lat.head = (s_lat.head + 1) % LAT_WINDOW;
    if (s_lat.cnt < LAT_WINDOW) s_lat.cnt++;
    double sn = 0, st = 0;
    for (int i = 0; i < s_lat.cnt; i++) { sn += (double)s_lat.n[i]; st += (double)s_lat.t[i]; }
    const double mn = sn / s_lat.cnt, mt = st / s_lat.cnt;
    /* Until the window holds enough refreshes to carry a slope, the period
     * stays the display mode's and only the phase is fitted: a period from
     * a handful of flips, each +-50 us, is off by tenths of a percent, which
     * across thirty refreshes is a phase error of a slot -- and a lattice
     * that keeps re-seeding never locks. */
    double p = s_lat.period;
    if (s_lat.cnt >= LAT_FIT_MIN) {
        double sxx = 0, sxy = 0;
        for (int i = 0; i < s_lat.cnt; i++) {
            const double dn = (double)s_lat.n[i] - mn;
            sxx += dn * dn; sxy += dn * ((double)s_lat.t[i] - mt);
        }
        if (sxx > 0.0) p = sxy / sxx;
        /* A fit that left the mode's rate by more than 1 % is not this
         * display (the mode changed under us): start over. */
        if (p < seed_period * 0.99 || p > seed_period * 1.01) { lattice_reset_why("period", id); lattice_reset(); return; }
    }
    s_lat.period = p; s_lat.base = mt - p * mn;
    /* Lock on a run of flips the fit already predicts to an eighth of a
     * slot: a lock taken on the first window that happens to fit would as
     * readily be a lock on a transient. */
    if (!s_lat.locked && s_lat.cnt >= LAT_LOCK_MIN && s_lat.run_clean >= LAT_CLEAN_RUN) s_lat.locked = 1;
    if (pt_dbg() && s_dbg_n < PT_DBG_MAX)
        fprintf(stderr, "[pt] lattice id=%llu n=%lld resid=%.0f period=%.2f base=%.0f cnt=%d locked=%d\n",
                (unsigned long long)id, (long long)n, resid / 1000.0, p / 1000.0, s_lat.base / 1000.0, s_lat.cnt, s_lat.locked);
}

/** @brief Return the first lattice instant at or after t; the mutex is held.
 *
 * An instant up to a millionth of a slot before t counts as at t, so a t
 * computed from the lattice does not round up a whole slot.
 * @param t Time on the op_now() clock.
 * @return The lattice instant in nanoseconds. */
static op_time_t lattice_ceil_locked(op_time_t t)
{
    const double rel = (double)(t - s_lat.t0);
    const double n = ceil((rel - s_lat.base) / s_lat.period - 1e-6);
    return s_lat.t0 + (op_time_t)(s_lat.base + n * s_lat.period + 0.5);
}

int openpete_present_thread_lattice(int64_t *base_ns, double *period_ns)
{
    if (!s_pt.thr) return 0;
    SDL_LockMutex(s_pt.mx);
    const int ok = s_lat.locked;
    if (ok) {
        if (base_ns)   *base_ns   = s_lat.t0 + (int64_t)(s_lat.base + 0.5);
        if (period_ns) *period_ns = s_lat.period;
    }
    SDL_UnlockMutex(s_pt.mx);
    return ok;
}

/* Eager production is the shipped default: the span is extracted ahead of
 * the tick and presented from this thread's scene ring, so the tick's own
 * execution no longer opens a hole in the display. OPENPETE_EAGER=0 puts the
 * present back on the sim thread (the first diagnostic for a pacing
 * regression: it removes the ring, the lag and this thread in one move). */
int openpete_present_thread_enabled(void)
{
    if (s_enabled < 0) {
        const char *e = op_envrow_get("OPENPETE_EAGER");
        s_enabled = (e && *e) ? (*e != '0') : 1;
    }
    return s_enabled;
}

/* Documented at the declaration. */
int openpete_present_thread_display_grid(void)
{
    return op_eager_display_grid(openpete_native_display_vsync(), openpete_get_vrr());
}

/* OPENPETE_EAGER_LATTICE gate; documented at the declaration. */
int openpete_present_thread_lattice_enabled(void)
{
    static int on = -1;
    if (on < 0) { const char *e = openpete_config_env("OPENPETE_EAGER_LATTICE"); on = (e && *e && *e != '0') ? 1 : 0; }
    return on;
}

/** @brief Wait toward t with the mutex held, returning early on a kick, a deactivation or quit.
 *
 * Returns at once when the thread is quitting or inactive or t has passed.
 * With more than 4 ms left it makes one condition-variable wait of the time
 * left less 3 ms, in whole milliseconds, and returns so the caller
 * re-evaluates its target, since a kick may have published an earlier one.
 * With 4 ms or less left it releases the mutex for an op_sleep_until(t),
 * whose spin tail lands within tens of microseconds: at 480 Hz a slot is
 * 2.08 ms and a condition-variable timeout oversleeps by a millisecond or
 * more on Windows. Returns with the mutex held.
 * @param t Target time on the op_now() clock. */
static void wait_until_locked(op_time_t t)
{
    for (;;) {
        if (s_pt.quit || !s_pt.active) return;
        const op_time_t now = op_now();
        if (now >= t) return;
        const op_time_t left = t - now;
        /* A condvar timeout is a coarse timer (a millisecond or more of
         * oversleep on Windows), so it covers only the bulk, and only when
         * there is bulk: with less than 4 ms left the whole wait goes to the
         * hybrid sleep, which lands within tens of microseconds. A condvar
         * wait through the last 4 ms put ~10 % of presents 1.8 ms late, each
         * followed by one immediately -- the display saw pairs where the
         * grid had two slots. */
        if (left > 4000000) {
            SDL_WaitConditionTimeout(s_pt.cv, s_pt.mx, (Sint32)((left - 3000000) / 1000000));
            /* re-evaluate: a kick may have published an earlier target */
            return;
        }
        SDL_UnlockMutex(s_pt.mx);
        op_sleep_until(t);
        SDL_LockMutex(s_pt.mx);
        return;
    }
}

/** @brief Return the display refresh period that composes lead their vblank by.
 *
 * A display without a fixed refresh grid (vsync off, or --vrr on) has no
 * vblank to lead: presents go out at their targets, and the lattice fit,
 * fed a 0 seed, resets and stays unlocked.
 * @return 1e9 / the swapchain refresh rate in nanoseconds; 0 when
 *         OPENPETE_EAGER_LATTICE is off, the refresh rate is unknown, or
 *         there is no fixed refresh grid (openpete_present_thread_display_grid). */
static double display_slot_ns(void)
{
    if (!openpete_present_thread_lattice_enabled()) return 0.0;
    const float hz = openpete_native_display_refresh_hz();
    if (hz <= 1.0f || !openpete_present_thread_display_grid()) return 0.0;
    return 1e9 / (double)hz;
}

/** @brief Wait for the flip of the newest queued present, at most until bound; the mutex is held.
 *
 * Returns at once when bound has passed. Otherwise it marks the thread busy
 * (the swapchain is externally synchronised, so a deactivating thread must
 * not present while this wait is inside the driver), releases the mutex
 * for one blocking present wait, then relocks and signals idle. An observed
 * flip feeds the lattice fit and the pace log; this is also the thread's
 * wake-up, since the scene for the next vblank is composed as soon as the
 * previous one has flipped. A wait that runs to its bound is counted with
 * its overrun and suppresses flip waits for the next PT_FLIP_HOLDOFF
 * presents. Every outcome clears flip_pending.
 * @param bound Latest wake time on the op_now() clock. */
static void wait_flip_locked(op_time_t bound)
{
    const op_time_t now = op_now();
    if (bound <= now) return;
    s_pt.busy = 1;
    SDL_UnlockMutex(s_pt.mx);
    uint64_t id = 0, waited = 0;
    /* One BLOCKING wait, a millisecond or more long, on the newest id
     * only. Polling is not an option on this path: the driver answers a
     * wait with a timeout under about a millisecond with VK_SUCCESS at
     * once, for a present it has not displayed (every first poll after a
     * present, measured), so a poll would confirm every frame the moment
     * it was queued. The older ids ARE confirmed first, in order (see
     * rhi_present_wait): a wait on the newest with an older one still
     * unconfirmed returns coarse, 0.5 ms-quantised times. */
    const int r = openpete_native_render_present_wait((uint64_t)(bound - now), &id, &waited);
    const op_time_t after = op_now();
    SDL_LockMutex(s_pt.mx);
    s_pt.busy = 0;
    SDL_SignalCondition(s_pt.idle_cv);
    if (pt_dbg() && s_dbg_n < PT_DBG_MAX) {
        s_dbg_n++;
        fprintf(stderr, "[pt] wait id=%llu r=%d from=%.0f bound=%.0f ret=%.0f waited=%.0f outstanding=%d\n",
                (unsigned long long)id, r, dbg_rel(now), dbg_rel(bound), dbg_rel(after),
                (double)waited / 1000.0, openpete_native_render_present_outstanding());  /* after: confirmed by this wait */
    }
    if (r == 1) {
        s_pt.flips++;
        s_pt.flip_pending = 0;
        lattice_observe(id, after, display_slot_ns());
        openpete_pace_flip(id, (int64_t)after, (int64_t)waited);
    } else {
        /* 0: still not displayed by the bound (a late flip; the next scene
         * goes ahead regardless). -1: nothing outstanding or no timing. */
        if (r == 0) {
            s_pt.flip_timeouts++;
            if (after > bound) {
                s_pt.flip_over_ns += after - bound;
                if (after - bound > s_pt.flip_over_max_ns) s_pt.flip_over_max_ns = after - bound;
            }
            /* ONE wait per present. Re-waiting on an id that has timed out
             * (and polling it) turned the driver's flip reports coarse --
             * 0.5 ms-quantised return times, against +-40 us when each id
             * is waited on once -- and the lattice fed on those reports
             * fell apart. The id is confirmed, stale, at a later wait.
             *
             * And no wait at all for the next few presents. The driver's
             * timeout is coarse -- a wait bounded at the compose instant
             * came back up to a millisecond after it -- so a late flip
             * makes the next compose late, its frame misses too, and a
             * heavy scene (a 48k-prim vista: compose and submit 1-1.9 ms)
             * never gets back on the lattice: every wait ran to its bound
             * for the rest of the leg. The lattice does not need every
             * flip; the compose does need its instant. */
            s_pt.flip_pending = 0;
            s_pt.flip_holdoff = PT_FLIP_HOLDOFF;
        } else s_pt.flip_pending = 0;
    }
}

/** @brief Return how long after the vblank before a target the present is issued.
 *
 * compose_at_locked places the present one slot before the target plus this
 * guard: earlier, a lattice fit error could put the image on the previous
 * vblank; later, the acquire and blit could miss the target's own.
 * PT_COMPOSE_GUARD_NS, or OPENPETE_PT_GUARD_US in microseconds, read once.
 * @return The guard in nanoseconds. */

static op_time_t compose_guard_ns(void)
{
    static op_time_t g = -1;
    if (g < 0) { const char *e = op_envrow_get("OPENPETE_PT_GUARD_US"); g = (e && *e) ? (op_time_t)atoll(e) * 1000 : PT_COMPOSE_GUARD_NS; }
    return g;
}
/** @brief Return the instant to present a scene aimed at target, a slot earlier plus the guard.
 *
 * Runs on the present thread, the only writer of the lattice fit, so it
 * reads the fit with or without the mutex held. With slot <= 0 (no vsync, or
 * the lattice disabled) the result is the target itself. Otherwise the lead
 * is the fitted lattice period when the lattice is locked and slot when not,
 * so a locked and an unlocked thread use the same lead; the result is
 * target - round(period) + compose_guard_ns().
 * @param target A display instant on the op_now() clock.
 * @param slot The display refresh period in nanoseconds, or 0.
 * @return The present instant on the op_now() clock. */
static op_time_t compose_at_locked(op_time_t target, double slot)
{
    if (slot <= 0.0) return target;                 /* not vsynced: no lattice to lead */
    /* The same lead whether or not the lattice is locked: a slot less a
     * guard. Unlocked, the target is some unknown phase of a refresh, and
     * a frame ready a slot early still takes the first vblank after it --
     * one per refresh, which is what the lattice is fitted from. A shorter
     * lead there (0.8 ms) is not enough for a heavy scene's
     * compose, every frame then misses, and the lattice never locks. */
    const double period = s_lat.locked ? s_lat.period : slot;
    return target - (op_time_t)(period + 0.5) + compose_guard_ns();
}

/* The frame rendered ahead, waiting for its instant. */
static struct {
    int       valid;
    int       stage;          /* stage image it was rendered into */
    uint32_t  gen;            /* rhi stage generation at render time */
    op_time_t target;
    double    alpha; int paired, kind;
} s_staged;
static int s_stage_next;

/** @brief Sleep OPENPETE_PRESENT_STALL_MS milliseconds before a scene render.
 *
 * Harness knob: a present thread slower than the producer lets published
 * scenes fill the scene ring, as a loaded machine does. Read once; unset
 * or 0 sleeps nothing. Called with the mutex released.
 * @return The nanoseconds slept, which the caller counts as busy time. */
static op_time_t pt_stall(void)
{
    static op_time_t ns = -1;
    if (ns < 0) { const char *e = op_envrow_get("OPENPETE_PRESENT_STALL_MS"); ns = (e && *e) ? (op_time_t)atoll(e) * 1000000 : 0; }
    if (ns <= 0) return 0;
    const op_time_t t0 = op_now();
    op_sleep_until(t0 + ns);
    return op_now() - t0;
}

/** @brief Fault injection: rewrite one guest word through a host pointer from the present thread.
 *
 * The negative control of the present-thread write refusal
 * (OPENPETE_PRESENT_RAM_ASSERT, core/psx/cpu.c). With
 * OPENPETE_PRESENT_FAULT_STORE set, each scene render first stores the word
 * already at RAM offset 0x10000 (the start of the main executable's load
 * area) through the pointer openpete_psx_get_ram resolves on this thread, so
 * no byte changes and only the refusal can see the store; with the refusal
 * armed the store aborts the process. Read once; unset or 0 does nothing.
 * Called with the mutex released. */
static void pt_fault_store(void)
{
    static int on = -1;
    if (on < 0) { const char *e = op_envrow_get("OPENPETE_PRESENT_FAULT_STORE"); on = (e && *e && *e != '0'); }
    if (!on) return;
    uint8_t *ram = openpete_psx_get_ram();
    if (!ram) return;
    volatile uint32_t *w = (volatile uint32_t *)(void *)(ram + 0x10000u);
    *w = *w;
}

/** @brief Begin serving a new activation: drop the state the previous one left and claim the display; the mutex is held.
 *
 * Resets the vblank lattice, the flip wait state and any staged frame, since
 * another thread may have presented in between, then claims the display
 * before the thread's next device call. Runs once per activation number,
 * including for a take-back and handback pair that completed while the
 * thread waited with the mutex released and so never saw active == 0. */
static void pt_begin_activation(void)
{
    lattice_reset_why("activation", 0);
    lattice_reset();
    s_pt.flip_pending = 0; s_pt.flip_holdoff = 0;
    s_pt.service_acc = 0;
    if (s_staged.valid) { s_staged.valid = 0; s_pt.discarded++; }
    s_pt.pre_held = 0;   /* the deactivation released any held image */
    openpete_native_display_claim();
}

/** @brief Load one present-thread cost average (relaxed).
 * @param ema s_pt.render_ema, s_pt.present_ema or s_pt.service_ema.
 * @return The average in nanoseconds. */
static op_time_t pt_ema(const _Atomic op_time_t *ema) {
    return atomic_load_explicit(ema, memory_order_relaxed);
}

/** @brief Fold one cost sample into a present-thread average: during a re-warm window a sample below the average replaces it, otherwise op_eager_cost_ema.
 *
 * The window (openpete_present_thread_rewarm) covers the first renders after
 * the world goes live, whose average a slow first scene of a level would
 * otherwise hold high for dozens of renders at one render per span. The
 * present thread is the only writer, so the load and the store need no
 * read-modify-write.
 * @param ema The running average in nanoseconds, updated in place.
 * @param c The sample in nanoseconds.
 * @param render Nonzero for a render sample, which counts one render off the window. */
static void pt_cost_fold(_Atomic op_time_t *ema, op_time_t c, int render) {
    const op_time_t old = pt_ema(ema);
    const int warm = SDL_GetAtomicInt(&s_pt.rewarm);
    if (warm > 0 && render) SDL_AddAtomicInt(&s_pt.rewarm, -1);
    const op_time_t next = (warm > 0 && old > 0 && c < old) ? c : op_eager_cost_ema(old, c);
    atomic_store_explicit(ema, next, memory_order_relaxed);
}

/* Documented at the declaration in openpete_present_thread.h. */
void openpete_present_thread_rewarm(int renders) { SDL_SetAtomicInt(&s_pt.rewarm, renders > 0 ? renders : 0); }

/* One step of the present thread's loop; pt_next_step_locked chooses it.
 * Render-first order runs RENDER (which also takes the image) then
 * PRESENT; acquire-first order runs ACQUIRE, RENDER, PRESENT. */
enum pt_step { PT_STEP_IDLE, PT_STEP_ACQUIRE, PT_STEP_RENDER, PT_STEP_PRESENT };

/** @brief Mark the thread busy and release the mutex before a call that touches the renderer or the swapchain.
 *
 * A deactivation waits for busy == 0 before the sim thread presents on the
 * same swapchain and queue, which are externally synchronised. Called with
 * the mutex held; returns with it released. */
static void pt_busy_enter_locked(void)
{
    s_pt.busy = 1;
    SDL_UnlockMutex(s_pt.mx);
}

/** @brief Retake the mutex, clear busy and wake a deactivation waiting for it.
 *
 * Called with the mutex released; returns with it held. */
static void pt_busy_leave(void)
{
    SDL_LockMutex(s_pt.mx);
    s_pt.busy = 0;
    SDL_SignalCondition(s_pt.idle_cv);
}

/** @brief Count one present that went out and arm the flip wait unless a holdoff remains; the mutex is held.
 * @param kind Scene kind of the present. */
static void pt_count_present_locked(int kind)
{
    atomic_fetch_add_explicit(&s_pt.presents, 1u, memory_order_relaxed);
    s_pt.presents_inter += kind == OP_PACE_INTERMEDIATE;
    if (s_pt.flip_holdoff > 0) s_pt.flip_holdoff--;
    else s_pt.flip_pending = 1;
}

/** @brief Choose the loop's next step from the staged frame, the scene ring and the acquire order; the mutex is held.
 *
 * A staged frame is presented first. With nothing pending the thread idles.
 * In acquire-first order (s_pt.acq_first, staged renders only) the image is
 * taken before the scene is picked: a refused acquire then costs no render,
 * and the pick that follows takes the scene nearest the present that can
 * now go out. Render-first order is the default because under FIFO the
 * acquire blocks until a vblank frees an image, and rendering first keeps
 * the render inside that wait.
 * @return The step to run. */
static enum pt_step pt_next_step_locked(void)
{
    if (s_staged.valid) return PT_STEP_PRESENT;
    if (!openpete_native_scene_next_target()) return PT_STEP_IDLE;
    if (s_pt.acq_first && !s_pt.pre_held && s_pt.staged_on && openpete_native_stage_count() > 0)
        return PT_STEP_ACQUIRE;
    return PT_STEP_RENDER;
}

/** @brief Idle step: nothing is pending; the mutex is held.
 *
 * The flip of the last present is still worth observing (it keeps the
 * lattice current); otherwise sleep until a publish kicks the thread.
 * Bounded so a lost kick cannot park the display for good.
 * @param now The loop's clock reading. */
static void pt_step_idle_locked(op_time_t now)
{
    if (s_pt.flip_pending) wait_flip_locked(now + 4000000);
    else SDL_WaitConditionTimeout(s_pt.cv, s_pt.mx, 4);
}

/** @brief Acquire step: take the swapchain image before rendering, in acquire-first order; the mutex is held and released around the acquire.
 *
 * A refusal makes no render, so no finished render is discarded. It drains
 * the RHI shed counters into SHED records under the kind of the last scene
 * rendered, so the next present's record is a PRESENT. A refusal that
 * returned in under 1 ms (a pending rebuild, a settling resize, a
 * minimized window) waits on the kick condition up to 4 ms, so the thread
 * does not spin. */
static void pt_step_acquire_locked(void)
{
    pt_busy_enter_locked();
    const op_time_t t0 = op_now();
    const int ok = openpete_native_present_stage_acquire();
    const op_time_t dt = op_now() - t0;
    if (!ok) openpete_pace_record_sheds((uint8_t)s_pt.last_kind);
    pt_busy_leave();
    s_pt.service_acc += dt;
    if (ok) { s_pt.pre_held = 1; return; }
    s_pt.acq_first_refused++;
    if (dt < 1000000) SDL_WaitConditionTimeout(s_pt.cv, s_pt.mx, 4);
}

/** @brief Render a picked ring slot into a stage image, or unstaged at its instant straight to the swapchain; the mutex is released.
 * @param slot_idx Ring slot the pick returned.
 * @param stage Stage image, or -1 for the unstaged path.
 * @param kind Scene kind, for the profiler flag.
 * @param at The unstaged path's compose instant; unused when staged.
 * @param c0 The render's start, the staged path's capture instant for --record.
 * @return 1 when the render went out, else 0. */
static int pt_render_slot(int slot_idx, int stage, int kind, op_time_t at, op_time_t c0)
{
    const uint32_t pflags = kind == OP_PACE_INTERMEDIATE ? OP_PROF_F_INTERMEDIATE : 0u;
    if (stage >= 0) {
        /* One scene's render: the profiler's root region "render". */
        OP_PROF_FLAGS_SCOPE("render", pflags);
        return openpete_native_render_scene_to_stage(slot_idx, stage, (uint64_t)(c0 / 1000));
    }
    /* Unstaged: wait for the instant here, then render and present in one. */
    if (op_now() < at) op_sleep_until(at);
    OP_PROF_FLAGS_SCOPE("render", pflags);
    return openpete_native_render_scene(slot_idx, (uint64_t)(op_now() / 1000));
}

/** @brief Take the swapchain image for a staged render and record the staged frame; the mutex is held and released around the acquire.
 *
 * An image the display let go of at the last vblank is not available until
 * the driver has processed the release, and a present on it blocks until
 * then (1.3-1.7 ms, measured); held here, it is ready by the instant. In
 * acquire-first order the image is held already and the call returns at
 * once. A refusal drains its shed now: the present step retries the
 * acquire, and a present that then goes out is recorded as a PRESENT
 * rather than consumed by this shed.
 * @param stage Stage image the render filled.
 * @param gen Stage generation the render was made under.
 * @param target Present instant of the scene.
 * @param alpha Sub-tick alpha of the scene.
 * @param paired Paired flag of the scene.
 * @param kind Scene kind. */
static void pt_stage_hold_locked(int stage, uint32_t gen, op_time_t target, double alpha, int paired, int kind)
{
    s_pt.acq_first_renders += s_pt.pre_held;
    s_pt.pre_held = 0;
    pt_busy_enter_locked();
    const op_time_t a0 = op_now();
    if (!openpete_native_present_stage_acquire()) openpete_pace_record_sheds((uint8_t)kind);
    const op_time_t a = op_now() - a0;
    pt_busy_leave();
    s_pt.service_acc += a;
    s_staged.valid = 1; s_staged.stage = stage; s_staged.gen = gen;
    s_staged.target = target; s_staged.alpha = alpha; s_staged.paired = paired; s_staged.kind = kind;
}

/** @brief Render step: pick the scene for the next present instant and render it ahead, while the display still shows the last one; the mutex is held and released around the render.
 *
 * The render (0.3 ms on a light scene, up to 1.5 ms on a heavy vista) is
 * then off the path between the compose instant and the vblank; what
 * remains there is an acquire and a blit. The pick is made against the
 * first vblank whose present instant (a guard after the vblank before it) a
 * render started now can meet, else against now: the animation moment
 * nearest the flip. Picking by the earliest target would, once behind,
 * render every stale scene in turn and never catch up; this retires the
 * older ones instead.
 * @param now The loop's clock reading.
 * @param slot The display slot in nanoseconds, 0 when unknown. */
static void pt_step_render_locked(op_time_t now, double slot)
{
    const op_time_t pick_at = (s_lat.locked && slot > 0.0)
        ? lattice_ceil_locked(now + pt_ema(&s_pt.render_ema) + 100000
                              + (op_time_t)(s_lat.period + 0.5) - compose_guard_ns())
        : now;
    int due = 0;
    const int slot_idx = openpete_native_scene_pick(pick_at, &due);
    if (slot_idx < 0) return;
    atomic_fetch_add_explicit(&s_pt.picks, 1u, memory_order_relaxed);
    if (due == 0) atomic_fetch_add_explicit(&s_pt.starved, 1u, memory_order_relaxed);
    op_time_t t_ns = 0; double alpha = 0.0; int paired = 0, kind = OP_PACE_INTERMEDIATE;
    openpete_native_scene_slot_info(slot_idx, &t_ns, &alpha, &paired, &kind);
    const int nstages = s_pt.staged_on ? openpete_native_stage_count() : 0;
    const int stage = nstages > 0 ? (s_stage_next++ % nstages) : -1;
    const op_time_t at1 = stage < 0 ? compose_at_locked(t_ns, slot) : 0;
    if (pt_dbg() && s_dbg_n < PT_DBG_MAX) {
        s_dbg_n++;
        fprintf(stderr, "[pt] render target=%.0f now=%.0f stage=%d\n", dbg_rel(t_ns), dbg_rel(now), stage);
    }
    pt_busy_enter_locked();
    const op_time_t stalled = pt_stall();
    pt_fault_store();
    const op_time_t c0 = op_now();
    const uint32_t gen = openpete_native_stage_gen();
    const int did = pt_render_slot(slot_idx, stage, kind, at1, c0);
    const op_time_t c = op_now() - c0;
    openpete_pace_split_add(OP_PACE_SPLIT_RENDER, c);
    pt_busy_leave();
    if (stage >= 0) s_pt.service_acc += c + stalled;   /* unstaged, c holds the wait for the instant */
    if (!did) { s_pt.render_refused++; return; }
    s_pt.last_kind = kind;
    if (stage < 0) {
        openpete_pace_record_present((uint8_t)kind, alpha, paired);
        if (s_pt.cb) s_pt.cb(s_pt.cb_ctx, kind, alpha, paired);
        pt_count_present_locked(kind);
        return;
    }
    pt_cost_fold(&s_pt.render_ema, c, 1);
    pt_stage_hold_locked(stage, gen, t_ns, alpha, paired, kind);
}

/** @brief Wait toward the staged frame's present instant; the mutex is held.
 *
 * With a flip pending, the previous flip is due a guard before @p at: wait
 * for it, never past @p at (the present instant is the lattice's, not the
 * flip's: a present that waited for a late flip would itself be late, and
 * so would every one after it), and never longer than a slot.
 * @param now The loop's clock reading.
 * @param at The present instant.
 * @param slot The display slot in nanoseconds, 0 when unknown. */
static void pt_wait_instant_locked(op_time_t now, op_time_t at, double slot)
{
    if (!s_pt.flip_pending) { wait_until_locked(at); return; }
    op_time_t bound = at;
    const op_time_t cap = now + (op_time_t)(slot > 0.0 ? slot : 4e6) + PT_COMPOSE_GUARD_NS;
    if (bound > cap) bound = cap;
    wait_flip_locked(bound);
}

/** @brief Account a present's lateness and drop the staged frame when the deep-queue pattern has accrued; the mutex is held.
 *
 * Sustained lateness with newer scenes already pending is the deep-queue
 * equilibrium, not load: after a stall (a swapchain rebuild is ~40 ms) the
 * backlog goes out back-to-back, stacking presents with no vblank between,
 * and a FIFO queue that deep never drains on its own - the blocking acquire
 * then eats a whole refresh per frame, and from then on presents run a slot
 * late in a stable alternating pattern (one a slot late, the next fired at
 * once). Because it alternates, the detector is a leaky counter, not a
 * consecutive run: +2 on a present more than 1 ms late, -1 on a punctual
 * one, so the pattern accrues while healthy jitter decays. One dropped
 * frame shrinks the queue by one; the cooldown keeps this off a machine
 * that is merely slow (its lateness survives any number of drops, so
 * dropping would only shed frames it could have shown).
 * @param late How far past its present instant the frame is, nanoseconds.
 * @return 1 when the staged frame was dropped, else 0. */
static int pt_late_drop_locked(op_time_t late)
{
    if (late <= 1000000) {
        if (s_pt.late_run > 0) s_pt.late_run--;
        return 0;
    }
    s_pt.late++; s_pt.late_ns += late;
    if (late > s_pt.late_max_ns) s_pt.late_max_ns = late;
    if (s_pt.drop_cooldown > 0) { s_pt.drop_cooldown--; return 0; }
    if ((s_pt.late_run += 2) < 16) return 0;
    const int64_t nt = openpete_native_scene_next_target();
    if (!nt || nt <= s_staged.target) return 0;
    s_staged.valid = 0;
    s_pt.late_drops++;
    s_pt.late_run = 0;
    s_pt.drop_cooldown = 16;
    return 1;
}

/** @brief Account a present step's outcome and move the acquire order; the mutex is held.
 *
 * A refused present discards its render and switches to acquire-first order
 * (when OPENPETE_PT_ACQ_FIRST allows); PT_ACQ_FIRST_EXIT consecutive
 * presents in that order return to render-first order.
 * @param did Nonzero when the present went out.
 * @param kind Scene kind of the present.
 * @param cost The present step's duration in nanoseconds. */
static void pt_present_outcome_locked(int did, int kind, op_time_t cost)
{
    if (!did) {
        s_pt.refused++;
        s_pt.acq_ok_run = 0;
        if (!s_pt.acq_first && s_pt.acq_first_ok) { s_pt.acq_first = 1; s_pt.acq_first_entries++; }
        return;
    }
    pt_count_present_locked(kind);
    pt_cost_fold(&s_pt.present_ema, cost, 0);
    /* Every render, acquire and present step since the last present,
     * dropped and refused ones included, is the price of this one. */
    pt_cost_fold(&s_pt.service_ema, s_pt.service_acc, 0);
    s_pt.service_acc = 0;
    if (s_pt.acq_first && ++s_pt.acq_ok_run >= PT_ACQ_FIRST_EXIT) { s_pt.acq_first = 0; s_pt.acq_ok_run = 0; }
}

/** @brief Present step: present the staged frame at its instant, a guard after the previous vblank on the lattice, else at its target; the mutex is held and released around the present.
 * @param now The loop's clock reading.
 * @param slot The display slot in nanoseconds, 0 when unknown. */
static void pt_step_present_locked(op_time_t now, double slot)
{
    const op_time_t at = compose_at_locked(s_staged.target, slot);
    if (now < at) { pt_wait_instant_locked(now, at, slot); return; }
    if (pt_dbg() && s_dbg_n < PT_DBG_MAX) {
        s_dbg_n++;
        fprintf(stderr, "[pt] present target=%.0f at=%.0f now=%.0f stage=%d\n",
                dbg_rel(s_staged.target), dbg_rel(at), dbg_rel(now), s_staged.stage);
    }
    if (pt_late_drop_locked(now - at)) return;
    const int kind = s_staged.kind, paired = s_staged.paired, stage = s_staged.stage;
    const double alpha = s_staged.alpha;
    s_staged.valid = 0;
    if (s_staged.gen != openpete_native_stage_gen()) { s_pt.discarded++; return; }   /* the stages were rebuilt under it */
    pt_busy_enter_locked();
    const op_time_t c0 = op_now();
    int did;
    { OP_PROF_FLAGS_SCOPE("present", kind == OP_PACE_INTERMEDIATE ? OP_PROF_F_INTERMEDIATE : 0u);
      did = openpete_native_present_stage(stage); }
    const op_time_t c = op_now() - c0;
    openpete_pace_split_add(OP_PACE_SPLIT_PRESENT, c);
    /* The refusal ledger is what turns a declined swapchain into SHED
     * records; run it even without a present. */
    openpete_pace_record_present((uint8_t)kind, alpha, paired);
    if (did && s_pt.cb) s_pt.cb(s_pt.cb_ctx, kind, alpha, paired);
    pt_busy_leave();
    s_pt.service_acc += c;
    pt_present_outcome_locked(did, kind, c);
}

/** @brief Body of the present thread: present scenes from the ring while eager production is active. */
static int present_thread_main(void *unused)
{
    OP_ROLE_BIND(present);
    (void)unused;
    openpete_crash_thread_attach();
    /* Compose-time VRAM reads see the scene's journaled texels, not the
     * model the guest rewrites while this thread draws. */
    openpete_vram_bind_composed();
    unsigned served = 0;   /* the activation this thread last claimed the display for; 0 = none */
    /* OPENPETE_PT_STAGED=0: render at the instant instead (A/B).
     * OPENPETE_PT_ACQ_FIRST=0 (A/B): keep render-first order through refused presents. */
    const char *staged_env = op_envrow_get("OPENPETE_PT_STAGED");
    const char *acq_first_env = op_envrow_get("OPENPETE_PT_ACQ_FIRST");
    SDL_LockMutex(s_pt.mx);
    s_pt.staged_on = !(staged_env && *staged_env == '0');
    s_pt.acq_first_ok = !(acq_first_env && *acq_first_env == '0');
    for (;;) {
        if (s_pt.quit) break;
        if (!s_pt.active) { SDL_WaitCondition(s_pt.cv, s_pt.mx); continue; }
        if (served != s_pt.activation) { served = s_pt.activation; pt_begin_activation(); }
        /* Every step returns to here: the clock and the activation are
         * re-read after any step that released the mutex. */
        const double slot = display_slot_ns();
        const op_time_t now = op_now();
        switch (pt_next_step_locked()) {
        case PT_STEP_IDLE:    pt_step_idle_locked(now); break;
        case PT_STEP_ACQUIRE: pt_step_acquire_locked(); break;
        case PT_STEP_RENDER:  pt_step_render_locked(now, slot); break;
        case PT_STEP_PRESENT: pt_step_present_locked(now, slot); break;
        }
    }
    SDL_UnlockMutex(s_pt.mx);
    return 0;
}

int openpete_present_thread_start(void)
{
    if (!openpete_present_thread_enabled()) return 0;
    if (s_pt.thr) return 1;
    s_pt.mx      = SDL_CreateMutex();
    s_pt.cv      = SDL_CreateCondition();
    s_pt.idle_cv = SDL_CreateCondition();
    if (!s_pt.mx || !s_pt.cv || !s_pt.idle_cv) return 0;
    s_pt.thr = SDL_CreateThread(present_thread_main, "openpete-present", NULL);
    if (!s_pt.thr) {
        OPL_WARN_F("present-thread", "SDL_CreateThread failed: %s", SDL_GetError());
        return 0;
    }
    OPL_INFO_F("present-thread", "%s", "started: eager scenes present on their own targets");
    return 1;
}

void openpete_present_thread_set_callback(openpete_present_thread_cb cb, void *ctx)
{
    s_pt.cb = cb; s_pt.cb_ctx = ctx;
}

void openpete_present_thread_kick(void)
{
    if (!s_pt.thr) return;
    SDL_LockMutex(s_pt.mx);
    SDL_SignalCondition(s_pt.cv);
    SDL_UnlockMutex(s_pt.mx);
}

int openpete_present_thread_active(void) { return s_pt.thr && s_pt.active; }

/* Documented at the declaration in openpete_present_thread.h. */
int openpete_present_thread_borrow(void)
{
    const int was = openpete_present_thread_active();
    if (was) openpete_present_thread_set_active(0);
    return was;
}

/* Documented at the declaration in openpete_present_thread.h. */
void openpete_present_thread_return(int was)
{
    if (was) openpete_present_thread_set_active(1);
}

void openpete_present_thread_set_active(int on)
{
    if (!s_pt.thr) return;
    SDL_LockMutex(s_pt.mx);
    if (on) {
        if (!s_pt.active) {
            s_pt.active = 1;
            /* Never 0, which the thread's served number starts at. */
            if (++s_pt.activation == 0) s_pt.activation = 1;
            SDL_SignalCondition(s_pt.cv);
        }
        SDL_UnlockMutex(s_pt.mx);
        return;
    }
    if (s_pt.active) {
        s_pt.active = 0;
        SDL_SignalCondition(s_pt.cv);
        s_pt.drains++;
        /* Nothing pending survives: a scene extracted for a moment the
         * inline path is about to present would be shown twice. */
        openpete_native_scene_ring_flush();
        const op_time_t t0 = op_now();
        while (s_pt.busy) SDL_WaitCondition(s_pt.idle_cv, s_pt.mx);
        const op_time_t w = op_now() - t0;
        s_pt.drain_wait_ns += w;
        if (w > s_pt.drain_wait_max_ns) s_pt.drain_wait_max_ns = w;
        /* The staged frame will never be submitted; drop it here rather
         * than on the thread's next wake, and give back the swapchain
         * image its acquire holds. Vulkan has no un-acquire, so the
         * release presents the image with the stale frame it already
         * carries (one repeated refresh). Left dangling, the armed
         * semaphore pairs with whatever image a LATER submit finds in
         * image_index -- by then the inline path has moved it -- and the
         * driver faults the process after a few engage/disengage cycles
         * (interpolation toggled in play). */
        if (s_staged.valid) { s_staged.valid = 0; s_pt.discarded++; }
        SDL_UnlockMutex(s_pt.mx);
        /* This thread owns the display from here (seam fence) - including
         * for the release below, which touches the swapchain. */
        openpete_native_display_claim();
        openpete_native_present_stage_release();
        SDL_LockMutex(s_pt.mx);
    }
    SDL_UnlockMutex(s_pt.mx);
}

void openpete_present_thread_stop(void)
{
    if (!s_pt.thr) return;
    openpete_present_thread_set_active(0);
    SDL_LockMutex(s_pt.mx);
    s_pt.quit = 1;
    SDL_SignalCondition(s_pt.cv);
    SDL_UnlockMutex(s_pt.mx);
    SDL_WaitThread(s_pt.thr, NULL);
    s_pt.thr = NULL;
    SDL_DestroyCondition(s_pt.idle_cv);
    SDL_DestroyCondition(s_pt.cv);
    SDL_DestroyMutex(s_pt.mx);
}

void openpete_present_thread_report(void)
{
    const unsigned presents = atomic_load_explicit(&s_pt.presents, memory_order_relaxed);
    if (!presents && !s_pt.refused) return;
    OPL_INFO_F("present-thread",
               "%u scene(s) presented, %u refused by the swapchain, %u render(s) refused, %u staged frame(s) discarded; "
               "%u presented late (%.3f ms mean, %.3f ms max), %u dropped to drain the queue; render %.3f ms ema, present step %.3f ms ema; "
               "%u drain(s), %.3f ms waited total, %.3f ms max; %u intermediate scene(s) presented",
               presents, s_pt.refused, s_pt.render_refused, s_pt.discarded, s_pt.late,
               s_pt.late ? (double)s_pt.late_ns / s_pt.late / 1e6 : 0.0,
               (double)s_pt.late_max_ns / 1e6, s_pt.late_drops,
               (double)pt_ema(&s_pt.render_ema) / 1e6, (double)pt_ema(&s_pt.present_ema) / 1e6, s_pt.drains,
               (double)s_pt.drain_wait_ns / 1e6, (double)s_pt.drain_wait_max_ns / 1e6, s_pt.presents_inter);
    OPL_INFO_F("present-thread",
               "acquire order: %u switch(es) to acquire-first, %u render(s) made on an image acquired first, "
               "%u acquire(s) refused before a render (renders not made), %u render(s) discarded by a refused present",
               s_pt.acq_first_entries, s_pt.acq_first_renders, s_pt.acq_first_refused, s_pt.refused);
    OPL_INFO_F("present-thread",
               "consumption: service %.3f ms ema; %u scene pick(s), %u found no scene due at the pick instant (starved)",
               (double)pt_ema(&s_pt.service_ema) / 1e6,
               atomic_load_explicit(&s_pt.picks, memory_order_relaxed),
               atomic_load_explicit(&s_pt.starved, memory_order_relaxed));
    if (s_pt.flips || s_pt.flip_timeouts)
        OPL_INFO_F("present-thread",
                   "display: %u flip(s) observed, %u wait(s) ran to their bound (overrun %.3f ms mean, %.3f ms max); "
                   "lattice %s, period %.4f ms (%.3f Hz), %u outlier(s), %u reset(s)",
                   s_pt.flips, s_pt.flip_timeouts,
                   s_pt.flip_timeouts ? (double)s_pt.flip_over_ns / s_pt.flip_timeouts / 1e6 : 0.0,
                   (double)s_pt.flip_over_max_ns / 1e6,
                   s_lat.locked ? "locked" : "unlocked", s_lat.period / 1e6,
                   s_lat.period > 0.0 ? 1e9 / s_lat.period : 0.0, s_lat.outliers, s_lat.resets);
    openpete_native_scene_ring_report();
}

unsigned openpete_present_thread_presents(void) { return atomic_load_explicit(&s_pt.presents, memory_order_relaxed); }
/* What one present costs this thread, compose to submit, EMA. With vsync
 * off this is the display's real throughput ceiling; the planner spaces
 * targets no denser than it, or most scenes are made only to be superseded. */
int64_t openpete_present_thread_cost_ns(void) { return pt_ema(&s_pt.render_ema) + pt_ema(&s_pt.present_ema); }

/* Documented at the declaration in openpete_present_thread.h. */
int64_t openpete_present_thread_service_ns(void) { return pt_ema(&s_pt.service_ema); }

/* Documented at the declaration in openpete_present_thread.h. */
void openpete_present_thread_picks(unsigned *picks, unsigned *starved)
{
    *picks = atomic_load_explicit(&s_pt.picks, memory_order_relaxed);
    *starved = atomic_load_explicit(&s_pt.starved, memory_order_relaxed);
}

/* Documented at the declaration in openpete_present_thread.h. */
void openpete_present_thread_emas(int64_t *render_ns, int64_t *present_ns)
{
    *render_ns = pt_ema(&s_pt.render_ema);
    *present_ns = pt_ema(&s_pt.present_ema);
}
