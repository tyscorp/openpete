// games/common/renderer/late_switch.c - the late switch's per-present verdict
// (late_switch.h).
//
// Determinism: never writes PSX RAM; the verdict is host state the record
// passes read.

#include "renderer/late_switch.h"

#include "openpete_env_rows.h"

/* The verdict of the present in flight, and its bracket alpha. */
static int s_active OP_GUARDED_BY(sim);
static double s_alpha OP_GUARDED_BY(sim);

/** @brief Whether OPENPETE_LATE_SWITCH leaves the switch on: unset or nonzero, read once.
 *
 * @return 1 when on, else 0. */
static int late_switch_enabled(void) OP_REQUIRES(sim) {
    static int v OP_GUARDED_BY(sim) = -1;
    if (v < 0) { const char* e = op_envrow_get("OPENPETE_LATE_SWITCH"); v = (e && *e) ? (*e != '0') : 1; }
    return v;
}

/* The mobys the present in flight deferred (late_switch_defer), distinct. */
#define LATE_DEFER_MAX 1024
static uint32_t s_deferred[LATE_DEFER_MAX] OP_GUARDED_BY(sim);
static int s_deferred_n OP_GUARDED_BY(sim);

int late_switch_present_begin(int bracketed, double alpha, int hold) OP_REQUIRES(sim) {
    s_active = bracketed && alpha < 1.0 && !hold && late_switch_enabled();
    s_alpha = alpha;
    s_deferred_n = 0;
    return s_active;
}

void late_switch_present_end(void) OP_REQUIRES(sim) { s_active = 0; s_deferred_n = 0; }

int late_switch_active(void) OP_REQUIRES_SHARED(sim) { return s_active; }

double late_switch_alpha(void) OP_REQUIRES_SHARED(sim) { return s_alpha; }

int late_switch_defer(uint32_t moby) OP_REQUIRES(sim) {
    if (late_switch_deferred(moby)) return 1;
    if (s_deferred_n >= LATE_DEFER_MAX) return 0;
    s_deferred[s_deferred_n++] = moby;
    return 1;
}

int late_switch_deferred(uint32_t moby) OP_REQUIRES_SHARED(sim) {
    for (int i = 0; i < s_deferred_n; i++)
        if (s_deferred[i] == moby) return 1;
    return 0;
}
