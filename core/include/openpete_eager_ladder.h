/* openpete_eager_ladder.h - the eager producer's capacity estimate and
 * decimation ladder, as pure functions of the quantities the producer
 * measures.
 *
 * A span of ns display slots at decimation level L plans at most
 * k(L) = ceil(ns / L) scenes (every L-th slot, op_eager_span_place).
 * afford is the number of scenes the span's production budget prices in. need = ceil(ns / afford) is the lowest level
 * whose plan fits that estimate.
 *
 * Leaf header: no openpete dependencies, so the unit test drives it. */

#ifndef OPENPETE_EAGER_LADDER_H
#define OPENPETE_EAGER_LADDER_H

#include <math.h>
#include <stdint.h>

/* Bound on the scenes one span can afford: the producer's target capacity. */
#define OP_EAGER_LADDER_MAX_AFFORD 128

/* The ladder's standing state. Initialise with level 1 and since_short at
 * the window, so the first shortfall is not a recurrence. */
typedef struct {
    int level;          /* standing divisor: later spans plan every level-th slot */
    int headroom_runs;  /* consecutive clean spans whose estimate covers a lower level */
    int hold_level;     /* the highest level any span of the current run needed */
    int since_short;    /* clean spans since the last shortfall, saturated at the window */
} op_eager_ladder_t;

/** @brief Return how many scenes of mean cost ema and deviation dev fit a budget, priced on their sum.
 *
 * The largest N with N * ema + 2 * sqrt(N) * dev <= budget: the sum of N
 * independent scene costs has mean N * ema and deviation sqrt(N) * dev, so
 * the allowance is two deviations of the sum at the N being priced. At least
 * 1, at most OP_EAGER_LADDER_MAX_AFFORD; with ema 0, the maximum.
 * @param budget The production budget in nanoseconds.
 * @param ema The per-scene production cost mean in nanoseconds.
 * @param dev The per-scene production cost mean absolute deviation in nanoseconds.
 * @return The number of scenes afforded. */
static inline int op_eager_ladder_afford(int64_t budget, int64_t ema, int64_t dev)
{
    if (ema <= 0) return OP_EAGER_LADDER_MAX_AFFORD;
    int n = 0;
    while (n < OP_EAGER_LADDER_MAX_AFFORD) {
        const double m = (double)(n + 1);
        if (m * (double)ema + 2.0 * sqrt(m) * (double)dev > (double)budget) break;
        n++;
    }
    return n < 1 ? 1 : n;
}

/** @brief Return how many scenes a span's production budget affords once one mean cost is reserved for the produce guard's second window.
 *
 * A span produces in two windows, before and after the update VBL, and the
 * produce guard closes each one: it starts no scene whose tail cost (mean
 * plus three deviations) would pass the window's deadline, so each window
 * leaves a remainder of up to one tail unspent. op_eager_ladder_afford
 * prices the budget as one window and floors it once, which covers one
 * remainder; the other is reserved here as one mean cost, the remainder's
 * expected size (the tail less the mean, plus half a mean on average). The
 * budget less ema, floored at 0, is priced by op_eager_ladder_afford.
 * @param budget The span's production budget in nanoseconds.
 * @param ema The per-scene production cost mean in nanoseconds.
 * @param dev The per-scene production cost mean absolute deviation in nanoseconds.
 * @return The number of scenes afforded, at least 1. */
static inline int op_eager_span_afford(int64_t budget, int64_t ema, int64_t dev)
{
    const int64_t priced = ema > 0 && budget > ema ? budget - ema : ema > 0 ? 0 : budget;
    return op_eager_ladder_afford(priced, ema, dev);
}

/** @brief Return the scenes a span's budget affords: the second window's reserve (op_eager_span_afford) on a span the re-plan revisits, else op_eager_ladder_afford.
 *
 * A free span and a fill cadence span are re-planned after the update VBL
 * from the room the produce guard measures then, which adds back a scene
 * the reserve withheld when it fits; the reserve there trades a deadline
 * cut for a scene deferred to that decision. An even cadence span on a
 * display grid is never re-planned, and its afford sets the divisor
 * ladder's level for the whole span: a withheld scene there can raise the
 * level (afford ns - 1 of ns slots needs level 2) with no later step to
 * undo it, so it is priced by op_eager_ladder_afford alone.
 * @param budget The span's production budget in nanoseconds.
 * @param ema The per-scene production cost mean in nanoseconds.
 * @param dev The per-scene production cost mean absolute deviation in nanoseconds.
 * @param replans Nonzero when the re-plan after the update VBL runs on the span.
 * @return The number of scenes afforded, at least 1. */
static inline int op_eager_plan_afford(int64_t budget, int64_t ema, int64_t dev, int replans)
{
    return replans ? op_eager_span_afford(budget, ema, dev) : op_eager_ladder_afford(budget, ema, dev);
}

/** @brief Move the ladder for a span of ns slots of which afford scenes fit, and return the level that span plans at.
 *
 * A shortfall is a span whose estimate needs a higher level than the
 * standing one (need > level) or one that follows a cut span (cut). A
 * shortfall plans its own span at max(level, need); it raises the standing
 * level only when another shortfall came within the last window spans, to
 * need, and by at least one when the span follows a cut. An isolated
 * shortfall therefore costs its own span, not the window of spans a standing
 * raise holds. A clean span whose need is below the standing level extends a
 * headroom run; after window consecutive such spans the level falls in one
 * move to the highest need of the run, since the run measured that level.
 * The estimate already carries its own allowance (two deviations of the sum,
 * see op_eager_ladder_afford), so the fall applies no second margin.
 * @param s The ladder state.
 * @param ns The span's slot count, at least 1.
 * @param afford The scenes the budget affords, at least 1.
 * @param cut Nonzero when the previous span was cut short by its own cost (not a stall).
 * @param window The run length for both a recurrence and a fall, in spans.
 * @return The level this span plans at. */
static inline int op_eager_ladder_step(op_eager_ladder_t *s, int ns, int afford, int cut, int window)
{
    if (afford < 1) afford = 1;
    int need = (ns + afford - 1) / afford;
    if (need < 1) need = 1;
    if (need > s->level || cut) {
        const int recur = s->since_short < window;
        s->since_short = 0;
        s->headroom_runs = 0; s->hold_level = 0;
        if (!recur) return need > s->level ? need : s->level;
        if (cut && need <= s->level) need = s->level + 1;
        if (need > s->level) s->level = need;
        return s->level;
    }
    if (s->since_short < window) s->since_short++;
    if (need >= s->level) { s->headroom_runs = 0; s->hold_level = 0; return s->level; }
    if (need > s->hold_level) s->hold_level = need;
    if (++s->headroom_runs < window) return s->level;
    s->level = s->hold_level;
    s->headroom_runs = 0; s->hold_level = 0;
    return s->level;
}

/** @brief Return 1 when presents are shown on a fixed refresh grid: vsync on and the display not variable-refresh.
 *
 * @param vsync Nonzero when the swapchain is vsynced (FIFO).
 * @param vrr Nonzero when the display refreshes on a present's arrival (--vrr).
 * @return 1 on a fixed grid, else 0. */
static inline int op_eager_display_grid(int vsync, int vrr)
{
    return vsync && !vrr;
}

/** @brief Return a span's planned period off the vblank lattice, and whether the span is free of a display grid.
 *
 * On a fixed grid (op_eager_display_grid) refreshing more than an eighth
 * slower than the render grid, the period becomes the whole number of
 * render periods nearest one refresh; the span is not free. Without vsync
 * the span is free at the render period. Under vsync with vrr the display
 * shows each present when it arrives, at most once per refresh: the span is
 * free and its period is at least refresh_ns, since FIFO holds a present
 * issued sooner. A refresh_ns of 0 (unknown) leaves the period unchanged.
 * @param period The render grid period in nanoseconds.
 * @param refresh_ns The display's refresh period in nanoseconds, or 0 when unknown.
 * @param vsync Nonzero when the swapchain is vsynced.
 * @param vrr Nonzero when the display refreshes on a present's arrival.
 * @param free_grid Receives 1 when no display grid constrains the span's instants, else 0.
 * @return The period in nanoseconds. */
static inline int64_t op_eager_display_period(int64_t period, int64_t refresh_ns, int vsync, int vrr,
                                              int *free_grid)
{
    *free_grid = !op_eager_display_grid(vsync, vrr);
    if (refresh_ns <= 0 || !vsync) return period;
    if (vrr) return refresh_ns > period ? refresh_ns : period;
    if (refresh_ns > period + period / 8) {
        const int64_t k = (refresh_ns + period / 2) / period;   /* whole slots per refresh */
        if (k > 1) period *= k;
    }
    return period;
}

/** @brief Return the period that spaces a free span's affordable scenes evenly over its length, and their count.
 *
 * A free span is one with no display grid to stay on (vsync off, or --vrr): its
 * instants are placed by the budget alone. With after nonzero the span
 * continues the previous one and its instants are start + k * period for k
 * = 1 .. count, the last at or before start + len; otherwise the first is at
 * start and the instants are start + k * period for k = 0 .. count - 1. The
 * count is afford, lowered until the period is at least floor_ns (the
 * render rate cap or the display side's per-scene cost), and at least 1. The period is
 * the largest whole nanosecond that fits count instants in len, so a span
 * of count instants never asks the ladder for a level above 1.
 * @param len The span's length in nanoseconds, from its anchor to its last admissible instant.
 * @param afford The scenes the budget affords, at least 1.
 * @param floor_ns The least period in nanoseconds, or 0 for none.
 * @param after Nonzero when the anchor is the previous span's last instant, which this span does not repeat.
 * @param count Receives the number of instants, at least 1.
 * @return The period in nanoseconds, at least 1. */
static inline int64_t op_eager_ladder_fill(int64_t len, int afford, int64_t floor_ns, int after, int *count)
{
    if (len < 0) len = 0;
    int n = afford < 1 ? 1 : afford;
    if (floor_ns > 0) {
        const int64_t fit = len / floor_ns + (after ? 0 : 1);   /* instants at floor_ns spacing */
        if (fit < n) n = fit < 1 ? 1 : (int)fit;
    }
    const int gaps = after ? n : n - 1;
    int64_t period = gaps > 0 ? len / gaps : len;
    if (period < floor_ns) period = floor_ns;
    if (period < 1) period = 1;
    *count = n;
    return period;
}

/** @brief Return a span's first instant when it continues the previous span's grid, and the instant that grid placed before it.
 *
 * The continuation is the previous span's last instant plus one period.
 * When that lies more than a period past the span's own first slot, the old
 * grid ran ahead of the plan instant (a period floored at a present-thread
 * cost above the tick advances the chain faster than time), and only its
 * phase is kept: the instant lands in [first, first + period), so the lead
 * of a span's first instant over its own first slot stays under one period
 * whatever the previous lead was. The caller checks last + period > first.
 * @param last The previous span's last instant.
 * @param first The span's first render-grid slot.
 * @param period The planned grid period, positive.
 * @param prev Receives the old grid's instant one period before the result:
 *        last itself, or the instant the phase-only case continues after.
 * @return The span's first instant. */
static inline int64_t op_eager_span_continue(int64_t last, int64_t first, int64_t period, int64_t *prev)
{
    int64_t f = last + period;
    *prev = last;
    if (f - first > period) {
        f = first + (f - first) % period;
        *prev = f - period;
    }
    return f;
}

/** @brief Return a span's first instant when it continues the previous span's grid, keeping that grid while its next instant lies inside the span.
 *
 * The continuation is the previous span's last instant plus one period,
 * strictly after every instant the previous span planned. It stands while
 * it lies at or before the span's lag-extended end or within a period of
 * the span's first slot: the old span's scenes then cover every instant
 * before it and the new span retargets none of them. Past both, the old
 * grid ran ahead of the plan instant (a period floored at a present-thread
 * cost above the tick advances the chain faster than time) and only its
 * phase is kept, as op_eager_span_continue does: the instant lands in
 * [first, first + period). The first instant thus lies at or before
 * max(end, first + period) whatever the previous lead was. The caller
 * checks last + period > first.
 * @param last The previous span's last instant.
 * @param first The span's first render-grid slot.
 * @param end The span's last admissible instant, lag extension included.
 * @param period The planned grid period, positive.
 * @param prev Receives the old grid's instant one period before the result.
 * @return The span's first instant. */
static inline int64_t op_eager_span_continue_in(int64_t last, int64_t first, int64_t end, int64_t period,
                                                int64_t *prev)
{
    const int64_t f = last + period;
    if (f <= end) { *prev = last; return f; }
    return op_eager_span_continue(last, first, period, prev);
}

/* Why a span ended with planned scenes unproduced. Only a deadline cut says
 * the plan held more scenes than their cost lets the budget produce. */
typedef enum {
    OP_EAGER_CUT_NONE = 0,   /* the span produced its plan */
    OP_EAGER_CUT_DEADLINE,   /* the produce guard stopped before a scene whose cost would pass the deadline */
    OP_EAGER_CUT_RING,       /* the scene ring stayed full: the present thread drained slower than the plan's spacing */
    OP_EAGER_CUT_WITHHELD,   /* production was withheld: the world was not live, or the span was never resumed */
    OP_EAGER_CUT_LATE        /* the span was planned after a stalled tick start, which the guard absorbs */
} op_eager_cut_t;

/* The count controller's unit: a deficit of OP_EAGER_COUNT_ONE plans none of
 * afford. The deficit never passes half of it. */
#define OP_EAGER_COUNT_ONE 65536
#define OP_EAGER_COUNT_MAX_DEFICIT (OP_EAGER_COUNT_ONE / 2)

/* A free span's count controller: with no display grid the span plans the
 * fraction 1 - deficit of afford, and its instants are spaced no closer than
 * the present thread's measured drain while a ring cut is recent.
 * Initialise zeroed. */
typedef struct {
    int     deficit;     /* fraction of afford left unplanned, in 1/OP_EAGER_COUNT_ONE */
    int     clean;       /* consecutive produced spans that finished with room to spare */
    int64_t drain_ns;    /* the last ring-cut span's length over the scenes it produced */
    int     drain_left;  /* spans drain_ns still floors the spacing for */
} op_eager_count_t;

/** @brief Return the deficit step worth one scene at afford: OP_EAGER_COUNT_ONE / afford, rounded up.
 * @param afford The scenes the budget affords; below 1 counts as 1.
 * @return The step, in 1/OP_EAGER_COUNT_ONE. */
static inline int op_eager_count_unit(int afford)
{
    if (afford < 1) afford = 1;
    return (OP_EAGER_COUNT_ONE + afford - 1) / afford;
}

/** @brief Return the scenes a free span plans: afford scaled by 1 - deficit, rounded to nearest, at least 1.
 *
 * The rounding makes k steps of op_eager_count_unit(afford) plan exactly
 * afford - k at that afford (the unit's excess over ONE / afford, summed over
 * at most afford / 2 steps, stays under half a scene for afford up to
 * OP_EAGER_LADDER_MAX_AFFORD), and a change of afford rescales the plan with
 * it, so no correction outlives the budget it was measured against.
 * @param c The controller.
 * @param afford The scenes the budget affords.
 * @return The scene count. */
static inline int op_eager_count_plan(const op_eager_count_t *c, int afford)
{
    const int64_t n = ((int64_t)afford * (OP_EAGER_COUNT_ONE - c->deficit) + OP_EAGER_COUNT_ONE / 2) /
                      OP_EAGER_COUNT_ONE;
    return n < 1 ? 1 : (int)n;
}

/** @brief Return the least spacing in nanoseconds a free span's instants keep for the present thread's drain, or 0 for none.
 * @param c The controller.
 * @return drain_ns while a ring cut is recent, else 0. */
static inline int64_t op_eager_count_floor(const op_eager_count_t *c)
{
    return c->drain_left > 0 ? c->drain_ns : 0;
}

/** @brief Move the free-span count controller for the span just closed, by the cause of its cut.
 *
 * A deadline cut raises the deficit by one scene at the span's afford, up to
 * OP_EAGER_COUNT_MAX_DEFICIT, and ends the clean run. A ring cut is the
 * present thread's limit, not the budget's: it sets the drain floor to the
 * span's length over the scenes it produced, for drain_runs spans, and leaves
 * the deficit alone. A withheld or late cut carries no measurement and
 * changes nothing. A produced span counts down the drain floor; with room
 * for at least need_spare more scenes it extends the clean run, and window
 * consecutive such spans lower the deficit by one scene at that span's
 * afford; with less room it ends the run (the plan sits at the guard's
 * edge, and probing past it would cut). From any state, a run of spans with
 * room reaches the plan with less than need_spare room in at most window
 * spans per scene of deficit, and the deficit is at most half of afford.
 * @param c The controller.
 * @param cause Why the span ended with scenes unproduced, or OP_EAGER_CUT_NONE.
 * @param afford The scenes the span's budget afforded.
 * @param spare The further scenes the guard would have started when the plan finished; read when not cut.
 * @param made The scenes the span produced; read on a ring cut.
 * @param len_ns The span's length in nanoseconds; read on a ring cut.
 * @param window The clean run that gives back one scene, in spans.
 * @param need_spare The room a span must leave to count as clean, in scenes.
 * @param drain_runs The spans a ring cut's drain floor applies for. */
static inline void op_eager_count_step(op_eager_count_t *c, op_eager_cut_t cause, int afford, int spare,
                                       int made, int64_t len_ns, int window, int need_spare, int drain_runs)
{
    switch (cause) {
    case OP_EAGER_CUT_DEADLINE:
        c->deficit += op_eager_count_unit(afford);
        if (c->deficit > OP_EAGER_COUNT_MAX_DEFICIT) c->deficit = OP_EAGER_COUNT_MAX_DEFICIT;
        c->clean = 0;
        return;
    case OP_EAGER_CUT_RING:
        c->drain_ns = len_ns / (made > 0 ? made : 1);
        c->drain_left = drain_runs;
        return;
    case OP_EAGER_CUT_WITHHELD:
    case OP_EAGER_CUT_LATE:
        return;
    case OP_EAGER_CUT_NONE:
        break;
    }
    if (c->drain_left > 0) c->drain_left--;
    if (spare < need_spare) { c->clean = 0; return; }
    if (++c->clean < window) return;
    c->clean = 0;
    c->deficit -= op_eager_count_unit(afford);
    if (c->deficit < 0) c->deficit = 0;
}

/** @brief Return how many scenes the produce guard starts in room nanoseconds: the last needs the tail cost, each other one the mean cost.
 *
 * The guard starts a scene while its start plus the tail cost is at or
 * before the deadline, so the room holds 1 plus the mean costs that fit in
 * room - tail, or 0 when room is below tail. Capped at
 * OP_EAGER_LADDER_MAX_AFFORD.
 * @param room The time left before the deadline, in nanoseconds.
 * @param ema The per-scene production cost mean in nanoseconds; below 1 counts as 1.
 * @param tail The per-scene tail cost in nanoseconds.
 * @return The scene count, 0 to OP_EAGER_LADDER_MAX_AFFORD. */
static inline int op_eager_guard_room(int64_t room, int64_t ema, int64_t tail)
{
    if (room < 0 || room < tail) return 0;
    if (ema < 1) ema = 1;
    const int64_t n = 1 + (room - tail) / ema;
    return n > OP_EAGER_LADDER_MAX_AFFORD ? OP_EAGER_LADDER_MAX_AFFORD : (int)n;
}

/** @brief Re-space a free span's unproduced instants to m scenes, evenly between its last produced instant and its last instant, and return the new count.
 *
 * target[0 .. i-1] are produced and stay; target[n-1], the span's last
 * instant, stays, so the next span continues after the same instant. The
 * m instants are prev + k * (last - prev) / m for k = 1 .. m, prev being
 * target[i-1], the m-th exactly last. m is lowered until the spacing is at
 * least floor_ns and at least 1 ns, and until i + m is at most max_n; it is
 * at least 1, which keeps the last instant even when it lies closer than
 * floor_ns to prev. With nothing produced (i < 1), nothing left (i >= n),
 * m below 1 (the guard stops before another scene and the plan is cut as
 * planned) or last not after prev, the plan is unchanged.
 * @param target The span's instants; entries i .. return value - 1 are rewritten.
 * @param i The number of instants produced, the index of the next one.
 * @param n The number of instants planned.
 * @param m The scenes the room left affords (op_eager_guard_room).
 * @param floor_ns The least spacing in nanoseconds, or 0 for none.
 * @param max_n The capacity of target.
 * @return The number of instants planned after the re-plan. */
static inline int op_eager_replan(int64_t *target, int i, int n, int m, int64_t floor_ns, int max_n)
{
    if (i < 1 || i >= n || m < 1) return n;
    const int64_t prev = target[i - 1], len = target[n - 1] - prev;
    if (len <= 0) return n;
    if (floor_ns > 0 && len / floor_ns < m) m = (int)(len / floor_ns);
    if (len < m) m = (int)len;
    if (i + m > max_n) m = max_n - i;
    if (m < 1) m = 1;
    const int64_t last = target[n - 1];
    for (int k = 1; k < m; k++) target[i - 1 + k] = prev + len * k / m;
    target[i + m - 1] = last;
    return i + m;
}

/** @brief Return the cut cause a free span's seed plan of seed scenes would have closed with, and its spare, from the span the re-plan reshaped.
 *
 * The re-plan changes the count after the update VBL, so the count
 * controller, which only seeds the plan, is stepped on the seed: a span
 * whose produce walk passed fewer than seed instants (produced, or skipped
 * because their instant had gone) would have cut the seed at the deadline;
 * one that passed seed or more would have finished it with done - seed
 * scenes of room, plus the guard's room at the end when the reshaped plan
 * was not cut. A ring, withheld or late cut is passed through with spare.
 * A span the re-plan did not reshape passes all seed instants unless cut,
 * so the view is then the span's own cause and spare.
 * @param cause Why the span ended with scenes unproduced, or OP_EAGER_CUT_NONE.
 * @param seed The scenes the span's seed plan held.
 * @param done The instants the span's produce walk passed.
 * @param spare The guard's room when the span's plan finished; 0 when cut.
 * @param seed_spare Receives the spare the seed plan would have finished with.
 * @return The cause the seed plan would have closed with. */
static inline op_eager_cut_t op_eager_seed_view(op_eager_cut_t cause, int seed, int done, int spare,
                                                int *seed_spare)
{
    if (cause != OP_EAGER_CUT_NONE && cause != OP_EAGER_CUT_DEADLINE) { *seed_spare = spare; return cause; }
    if (done < seed) { *seed_spare = 0; return OP_EAGER_CUT_DEADLINE; }
    *seed_spare = done - seed + (cause == OP_EAGER_CUT_NONE ? spare : 0);
    return OP_EAGER_CUT_NONE;
}

/** @brief Place a span's scenes on one grid of step num / den slots that runs on from the previous span, and return their count.
 *
 * The span's ns slots follow the previous span's slots without a gap or an
 * overlap, so one grid runs across spans: *phase is the slot of the span's
 * first scene, the scenes sit at phase + ceil(q * num / den) for q = 0, 1,
 * ... while below ns, and *phase receives the next grid point's slot less
 * ns, the next span's first scene. Rounding up puts the longer intervals
 * first and, at k above ns / 2, the last scene on the span's last slot: a
 * deadline cut removes scenes from the span's tail, and a cut of a last
 * scene that sat before a skipped slot would leave a three-slot hole. The fill cadence passes num = ns and den
 * = k: k scenes take the span (q = k lands on phase + ns) and the phase
 * carries unchanged. A step of L slots is num = L and den = 1: the span
 * holds the steps of L that fit after the phase. phase is first
 * lowered to floor(num / den) - 1, which a change of step can leave it above
 * (a higher phase plans fewer than k scenes), and to ns - 1, so the span
 * holds at least its canonical scene. While no clamp applies, consecutive
 * scenes, across a span boundary included, lie the floor or the ceiling of
 * num / den slots apart. At num = den every slot is taken and the phase is
 * 0, the plan of level 1.
 * @param ns The span's slot count, at least 1.
 * @param num The step's numerator, raised to den when below it.
 * @param den The step's denominator, at least 1.
 * @param phase The slot of the span's first scene; receives the next span's.
 * @param slot Receives the scenes' slots, ascending; room for ns.
 * @return The number of scenes, 1 to ns. */
static inline int op_eager_grid_spread(int ns, int num, int den, int *phase, int *slot)
{
    if (ns < 1) ns = 1;
    if (den < 1) den = 1;
    if (num < den) num = den;
    int ph = *phase;
    const int top = num / den - 1;
    if (ph > top) ph = top;
    if (ph > ns - 1) ph = ns - 1;
    if (ph < 0) ph = 0;
    int k = 0;
    for (;;) {
        const int s = ph + (int)(((int64_t)k * num + den - 1) / den);
        if (s >= ns) { *phase = s - ns; return k; }
        slot[k++] = s;
    }
}

/** @brief Return nonzero when an interval of iv slots is the floor or the ceiling of the mean ns / k: |iv * k - ns| < k.
 *
 * At a whole mean (k divides ns) only iv = ns / k passes.
 * @param iv The interval in slots.
 * @param ns The span's slot count.
 * @param k The span's scene count, at least 1.
 * @return Nonzero when iv is floor(ns / k) or ceil(ns / k). */
static inline int op_eager_grid_on_mean(int iv, int ns, int k)
{
    const int e = iv * k - ns;
    return e < k && e > -k;
}

/** @brief Return nonzero when a grid span raised to i + r scenes keeps every interval at the floor or the ceiling of ns / (i + r).
 *
 * The intervals are those between the i produced scenes, slot[0 .. i-1],
 * and the r + 1 pieces of the run of d slots from slot[i-1] to the next
 * span's first scene, which op_eager_grid_replan splits evenly: each piece
 * is the floor or the ceiling of d / (r + 1).
 * @param slot The span's scene slots; entries 0 .. i-1 are read.
 * @param i The number of scenes produced, at least 1.
 * @param r The scenes placed after slot[i-1], at least 1.
 * @param d The slots from slot[i-1] to the next span's first scene.
 * @param ns The span's slot count.
 * @return Nonzero when every interval is the floor or the ceiling of the new mean. */
static inline int op_eager_grid_raise_fits(const int *slot, int i, int r, int d, int ns)
{
    const int k = i + r;
    for (int q = 1; q < i; q++)
        if (!op_eager_grid_on_mean(slot[q] - slot[q - 1], ns, k)) return 0;
    return op_eager_grid_on_mean(d / (r + 1), ns, k) && op_eager_grid_on_mean((d + r) / (r + 1), ns, k);
}

/** @brief Return nonzero when r scenes appended after a fill plan of k scenes at phase ph keep every interval at the floor or the ceiling of ns / (k + r) on a span of ns slots.
 *
 * The plan is op_eager_grid_spread's k scenes of a span of ns slots at
 * phase ph, which also gives the next span's first scene, ns + phase_next;
 * the r scenes split the run from the plan's last scene to it evenly
 * (op_eager_grid_replan's placement), and the last of them lies below ns.
 * @param k The scenes the plan places, at least 1.
 * @param r The scenes appended, at least 1.
 * @param ns The span's slot count, at least 1.
 * @param ph The slot of the span's first scene.
 * @return Nonzero when the appended span keeps every interval on the pair. */
static inline int op_eager_grid_append_on_pair(int k, int r, int ns, int ph)
{
    int slot[OP_EAGER_LADDER_MAX_AFFORD], phase = ph;
    if (ns < 1 || k + r > OP_EAGER_LADDER_MAX_AFFORD || ns > OP_EAGER_LADDER_MAX_AFFORD) return 0;
    const int n = op_eager_grid_spread(ns, ns, k, &phase, slot);
    const int s0 = slot[n - 1], d = ns + phase - s0, kk = n + r;
    if (s0 + (int)(((int64_t)r * d + r) / (r + 1)) >= ns) return 0;
    for (int q = 1; q < n; q++)
        if (!op_eager_grid_on_mean(slot[q] - slot[q - 1], ns, kk)) return 0;
    return op_eager_grid_on_mean(d / (r + 1), ns, kk) && op_eager_grid_on_mean((d + r) / (r + 1), ns, kk);
}

/** @brief Re-spread a grid span's unproduced scenes to m, or append scenes after a plan produced whole, evenly from its last produced slot to the next span's first scene, and return the new count.
 *
 * slot[0 .. i-1] are produced and stay. The run from s0 = slot[i-1] to the
 * next span's first scene, at slot ns + phase_next (op_eager_grid_spread's
 * carried phase, which this does not move), is d = ns + phase_next - s0
 * slots; r scenes take slots s0 + ceil(j * d / (r + 1)) for j = 1 .. r, so
 * the r + 1 intervals from s0 to the next span's first scene differ by at
 * most one slot. With only the first scene produced (i = 1, s0 the phase,
 * phase_next equal to it) these are op_eager_grid_spread's slots for 1 + r
 * scenes at that phase, unless its clamp lowers the phase, and the next
 * span continues that grid. r is m, lowered to the slots left after s0 and
 * until the last of them lies below ns.
 *
 * A raise (i + r above n) of a plan not produced whole must put every
 * interval of the span, the produced ones included, at the floor or the
 * ceiling of the new mean ns / (i + r) (op_eager_grid_raise_fits), the
 * spacing op_eager_grid_spread gives i + r scenes (2 of 5 produced at 0 and
 * 3 plus one gives 3, 1, 1). An append after a plan produced whole (i = n)
 * must do so on every span length the tick can take, ns_lo, ns_hi and ns,
 * for the plan placed at the span's phase slot[0]
 * (op_eager_grid_append_on_pair): whether a tick gains a scene then never
 * depends on which length its span has, so the count per tick does not
 * alternate (2 of 4 or 5 slots plus one passes on 4, 2 1 1, and fails on 5,
 * 3 1 1, so it never fires; 1 of 4 or 5 plus one gives 2 2 or 3 2 and
 * always fires). r is lowered until the rule holds; a raise or append that
 * holds at no r leaves the plan unchanged. With nothing produced (i < 1),
 * i past n, m below 1 (the guard stops before another scene and the plan is
 * cut as planned) or no r of at least 1, the plan is unchanged.
 * @param slot The span's scene slots, room for ns; entries i .. return value - 1 are rewritten.
 * @param i The number of scenes produced.
 * @param n The number of scenes planned.
 * @param m The scenes the room left affords (op_eager_guard_room).
 * @param ns The span's slot count.
 * @param phase_next The next span's first scene, in slots past the span's last slot plus one.
 * @param ns_lo The fewest slots a span of the tick takes, floor(tick / slot period).
 * @param ns_hi The most slots a span of the tick takes, ceil(tick / slot period).
 * @return The number of scenes planned after the re-plan. */
static inline int op_eager_grid_replan(int *slot, int i, int n, int m, int ns, int phase_next, int ns_lo, int ns_hi)
{
    if (i < 1 || i > n || m < 1) return n;
    const int s0 = slot[i - 1], d = ns + phase_next - s0;
    int r = m < ns - 1 - s0 ? m : ns - 1 - s0;
    while (r > 0 && s0 + (int)(((int64_t)r * d + r) / (r + 1)) >= ns) r--;
    const int raise = r > n - i;
    if (i == n)
        while (r > 0 && !(op_eager_grid_append_on_pair(n, r, ns, slot[0]) &&
                          op_eager_grid_append_on_pair(n, r, ns_lo, slot[0]) &&
                          op_eager_grid_append_on_pair(n, r, ns_hi, slot[0]))) r--;
    else
        while (r > n - i && !op_eager_grid_raise_fits(slot, i, r, d, ns)) r--;
    if (r < 1 || (raise && r == n - i)) return n;
    for (int j = 1; j <= r; j++) slot[i - 1 + j] = s0 + (int)(((int64_t)j * d + r) / (r + 1));
    return i + r;
}

/** @brief Place a grid span's scenes and return their count: fill_k scenes on the carried scene grid, or every level-th slot from slot 0.
 *
 * A fill span (fill_k at least 1) places fill_k scenes on one grid of step
 * ns / fill_k slots that runs on from the previous span
 * (op_eager_grid_spread, *phase carried), and *tail receives ns - 1: the
 * next span continues after the span's last slot, so consecutive fill spans
 * tile the slots. Otherwise (fill_k 0: the divisor ladder, or a free span)
 * the scenes take slots 0, level, 2 * level, ... below ns, *phase receives
 * 0 and *tail the last scene's slot: the next span continues after the last
 * scene, so the slots a decimated span skips at its tail are enumerated
 * again by the next span.
 * @param ns The span's slot count, at least 1.
 * @param level The divisor ladder's level where fill_k is 0, raised to 1 when below it.
 * @param fill_k The fill cadence's scene count, or 0 for every level-th slot.
 * @param phase The slot of the span's first scene, read on a fill span; receives the next span's.
 * @param slot Receives the scenes' slots, ascending; room for ns.
 * @param tail Receives the slot the next span continues after.
 * @return The number of scenes, 1 to ns. */
static inline int op_eager_span_place(int ns, int level, int fill_k, int *phase, int *slot, int *tail)
{
    if (ns < 1) ns = 1;
    if (fill_k > 0) {
        *tail = ns - 1;
        return op_eager_grid_spread(ns, ns, fill_k, phase, slot);
    }
    if (level < 1) level = 1;
    int k = 0;
    for (int s = 0; s < ns; s += level) slot[k++] = s;
    *phase = 0;
    *tail = slot[k - 1];
    return k;
}

/** @brief Return the scenes a fill span plans on a display grid of ns slots: the count controller's plan of min(afford, ns), at most ns.
 *
 * The controller (op_eager_count_plan) is priced on the slots the span can
 * show, not on an afford above them, so one deadline cut at a full plan
 * removes one slot's scene; at deficit 0 a span that affords its slots plans
 * all of them, the plan of the divisor ladder at level 1.
 * @param c The grid's count controller.
 * @param afford The scenes the budget affords, at least 1.
 * @param ns The span's slot count, at least 1.
 * @return The scene count, 1 to ns. */
static inline int op_eager_fill_count(const op_eager_count_t *c, int afford, int ns)
{
    const int k = op_eager_count_plan(c, afford < ns ? afford : ns);
    return k > ns ? ns : k;
}

/** @brief Move a grid fill span's count controller for the span just closed: one scene fewer per cut, all of them back after a clean run.
 *
 * The ladder's hysteresis in count space. A deadline cut, or a ring cut (on
 * a display grid the slots' spacing is the refresh, so a ring that stays full
 * says the present thread shows fewer scenes than the plan holds), raises
 * the deficit by one scene at the span's afford, up to
 * OP_EAGER_COUNT_MAX_DEFICIT, and ends the clean run. A withheld or late cut
 * carries no measurement and changes nothing. A produced span with room for
 * at least need_spare more scenes extends the clean run, and window
 * consecutive such spans clear the deficit in one move, as the divisor
 * ladder falls in one move to the level its run measured; with less room it
 * ends the run. A stall's cuts, priced at the small afford the stall left,
 * then cost window spans once the spans clear, not window spans per scene.
 * The ring cut's drain floor (drain_ns, drain_left) is not used.
 * @param c The grid's count controller.
 * @param cause Why the span ended with scenes unproduced, or OP_EAGER_CUT_NONE.
 * @param afford The afford the span's count was planned from (min(afford, ns)).
 * @param spare The further scenes the guard would have started when the plan finished; read when not cut.
 * @param window The clean run that clears the deficit, in spans.
 * @param need_spare The room a span must leave to count as clean, in scenes. */
static inline void op_eager_fill_step(op_eager_count_t *c, op_eager_cut_t cause, int afford, int spare,
                                      int window, int need_spare)
{
    switch (cause) {
    case OP_EAGER_CUT_DEADLINE:
    case OP_EAGER_CUT_RING:
        c->deficit += op_eager_count_unit(afford);
        if (c->deficit > OP_EAGER_COUNT_MAX_DEFICIT) c->deficit = OP_EAGER_COUNT_MAX_DEFICIT;
        c->clean = 0;
        return;
    case OP_EAGER_CUT_WITHHELD:
    case OP_EAGER_CUT_LATE:
        return;
    case OP_EAGER_CUT_NONE:
        break;
    }
    if (spare < need_spare) { c->clean = 0; return; }
    if (++c->clean < window) return;
    c->clean = 0;
    c->deficit = 0;
}

/* A cost sample above this multiple of the running mean enters the mean at
 * the multiple. One stall (a debugger stop, a suspend, a blocked present)
 * then moves the mean by at most (OP_EAGER_COST_SAMPLE_CAP - 1) / 8 of it,
 * and a sustained rise still grows the mean by up to
 * (7 + OP_EAGER_COST_SAMPLE_CAP) / 8 per sample until the cap no longer
 * binds. */
#define OP_EAGER_COST_SAMPLE_CAP 4

/** @brief Return a cost sample bounded at OP_EAGER_COST_SAMPLE_CAP times the running mean; the sample whole while the mean is 0.
 *
 * @param ema The running mean in nanoseconds, 0 before the first sample.
 * @param sample The measured cost in nanoseconds.
 * @return The sample the mean and its deviation take. */
static inline int64_t op_eager_cost_sample(int64_t ema, int64_t sample)
{
    if (ema <= 0) return sample;
    const int64_t cap = ema * OP_EAGER_COST_SAMPLE_CAP;
    return sample > cap ? cap : sample;
}

/** @brief Fold one cost sample into an 8-sample exponential mean: the first sample seeds it, each later one enters bounded by op_eager_cost_sample.
 *
 * @param ema The running mean in nanoseconds, 0 before the first sample.
 * @param sample The measured cost in nanoseconds.
 * @return The new mean. */
static inline int64_t op_eager_cost_ema(int64_t ema, int64_t sample)
{
    if (ema <= 0) return sample;
    return (ema * 7 + op_eager_cost_sample(ema, sample)) / 8;
}

/* The presenter cap's backlog gate. The cap lowers a span's scenes only
 * while the present thread is behind the producer, judged per block of
 * spans with picks: a block is behind when at most a quarter of its picks
 * found no scene due at the pick instant (starved) and the ring retired at
 * least one scene per span unpresented. A presenter behind the producer
 * still starves some picks: an acquire that finds its image's previous
 * submission retired returns without the image-fence wait, and the next
 * pick comes before the next scene's target; and a pick that took the
 * nearest scene ahead of its instant leaves the next pick nothing due. A
 * presenter that keeps up starves most of its picks. The gate arms after
 * `need` spans of behind blocks in a row.
 *
 * Armed, a block the cap lowered no span of disarms the gate when it is
 * not behind. A block the cap lowered a span of is judged by the
 * presenter's busy fraction instead of its starved picks: picks times the
 * service time per present over the block's wall time. The cap's surplus
 * over consumption is a fixed scene count, a small fraction of a span's
 * scenes when service is short, so a saturated presenter under the cap
 * takes the nearest scene ahead at each pick and the next pick finds
 * nothing due; starvation there is no evidence of keeping up. Such a block
 * disarms the gate below three quarters busy and raises the cap by one
 * scene (slack) below 0.95 busy. A disarm doubles the evidence the next
 * arming needs, up to max_need. An armed block that changes neither gives
 * back one scene of slack when the ring retired a surplus: one or more
 * scenes per span in a capped block, the presenter saturated; two or more
 * with at most an eighth of the picks starved in an uncapped one. A run
 * of max_need armed spans with no disarm restores the base need. */
typedef struct {
    int      armed;        /* the evidence holds: the cap applies */
    int      run;          /* spans of behind blocks (disarmed) or of armed service (armed) */
    int      need;         /* spans of evidence the next arming needs; 0 = the base */
    int      slack;        /* scenes added to the cap over the presenter's measured consumption */
    int      b_spans, b_capped;              /* the open block: spans with picks, spans the cap lowered */
    unsigned b_picks, b_starved, b_sup;      /* the open block: picks, starved picks, scenes retired unpresented */
    int64_t  b_busy_ns, b_wall_ns;           /* the open block: picks times service, and wall time, in ns */
    unsigned arms, disarms, loosened;        /* armings, disarmings, blocks that raised the slack */
} op_eager_cap_t;

/** @brief Close one block of the presenter cap's backlog gate (op_eager_cap_step) and clear the block's sums.
 *
 * The busy fraction is b_busy_ns / b_wall_ns; a block with no wall time
 * reads idle.
 * @param c The gate, its block full.
 * @param base_need The spans of evidence the first arming needs; also the block length.
 * @param max_need The most spans of evidence an arming needs. */
static inline void op_eager_cap_block(op_eager_cap_t *c, int base_need, int max_need)
{
    const unsigned p = c->b_picks, z = c->b_starved;
    const int behind = z * 4 <= p, spans = c->b_spans;
    const unsigned sup = c->b_sup;
    const int capped = c->b_capped;
    const int64_t busy = c->b_busy_ns, wall = c->b_wall_ns;
    const int idle = wall <= 0 || busy * 4 < wall * 3, unsaturated = wall <= 0 || busy * 100 < wall * 95;
    c->b_spans = 0; c->b_capped = 0; c->b_picks = 0; c->b_starved = 0; c->b_sup = 0;
    c->b_busy_ns = 0; c->b_wall_ns = 0;
    if (!c->armed) {
        if (!behind || sup < (unsigned)spans) { c->run = 0; return; }
        c->run += spans;
        if (c->run < c->need) return;
        c->armed = 1; c->arms++; c->slack = 0; c->run = 0;
        return;
    }
    if (capped ? idle : !behind) {
        c->armed = 0; c->disarms++; c->slack = 0; c->run = 0;
        c->need = c->need * 2 > max_need ? max_need : c->need * 2;
        return;
    }
    if (capped && unsaturated) { c->slack++; c->loosened++; return; }
    const int surplus = capped ? sup >= (unsigned)spans : z * 8 <= p && sup >= 2u * (unsigned)spans;
    if (surplus && c->slack > 0) c->slack--;
    c->run += spans;
    if (c->run >= max_need) c->need = base_need;
}

/** @brief Step the presenter cap's backlog gate on the picks, starved picks, retired scenes and presenter busy time since the previous plan.
 *
 * A span with no pick carries no evidence and changes nothing. Every other
 * span adds to the open block, and the block closes after base_need such
 * spans (op_eager_cap_block); the gate changes state only at a close.
 * @param c The gate, zero-initialised before the first step.
 * @param picks The present thread's picks since the previous plan.
 * @param starved Of those, the picks that found no scene due.
 * @param sup The scenes the ring retired unpresented since the previous plan.
 * @param capped Nonzero when the cap lowered the span those picks consumed.
 * @param service_ns The present thread's service time per present; picks times it is the span's busy time.
 * @param wall_ns The wall time since the previous plan.
 * @param base_need The spans of evidence the first arming needs and the block length, at least 1.
 * @param max_need The most spans of evidence an arming needs, at least base_need. */
static inline void op_eager_cap_step(op_eager_cap_t *c, unsigned picks, unsigned starved, unsigned sup,
                                     int capped, int64_t service_ns, int64_t wall_ns, int base_need, int max_need)
{
    if (c->need < base_need) c->need = base_need;
    if (picks == 0) return;
    c->b_spans++; c->b_capped += capped != 0;
    c->b_picks += picks; c->b_starved += starved; c->b_sup += sup;
    c->b_busy_ns += (int64_t)picks * (service_ns > 0 ? service_ns : 0);
    c->b_wall_ns += wall_ns > 0 ? wall_ns : 0;
    if (c->b_spans >= base_need) op_eager_cap_block(c, base_need, max_need);
}

/** @brief Return the presenter cap on a span's scenes: the scenes the present thread consumes over len at its service time, plus the slack, plus one for the pick's phase.
 *
 * @param len The span's presentation length in nanoseconds.
 * @param service_ns The present thread's service time per present, positive.
 * @param slack The gate's slack in scenes.
 * @param max_n The most scenes a span plans.
 * @param spacing_ns Receives len over the consumed scenes: the least spacing of a free span's instants under the cap.
 * @return The cap, at least 2. */
static inline int op_eager_cap_count(int64_t len, int64_t service_ns, int slack, int max_n, int64_t *spacing_ns)
{
    if (len < 0) len = 0;
    int64_t k = (len + service_ns - 1) / service_ns + slack;
    if (k < 1) k = 1;
    if (k > max_n) k = max_n;
    *spacing_ns = len / k;
    return (int)k + 1;
}

#endif /* OPENPETE_EAGER_LADDER_H */
