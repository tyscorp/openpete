// games/common/renderer/late_switch.c - the late switch's per-present verdict
// (late_switch.h).
//
// Determinism: never writes PSX RAM; the verdict is host state the record
// passes read.

#include "renderer/late_switch.h"

#include "openpete_env_rows.h"

/* The verdict of the present in flight. */
static int s_active OP_GUARDED_BY(sim);

/** @brief Whether OPENPETE_LATE_SWITCH leaves the switch on: unset or nonzero, read once.
 *
 * @return 1 when on, else 0. */
static int late_switch_enabled(void) OP_REQUIRES(sim) {
    static int v OP_GUARDED_BY(sim) = -1;
    if (v < 0) { const char* e = op_envrow_get("OPENPETE_LATE_SWITCH"); v = (e && *e) ? (*e != '0') : 1; }
    return v;
}

int late_switch_present_begin(int bracketed, double alpha, int hold) OP_REQUIRES(sim) {
    s_active = bracketed && alpha < 1.0 && !hold && late_switch_enabled();
    return s_active;
}

void late_switch_present_end(void) OP_REQUIRES(sim) { s_active = 0; }

int late_switch_active(void) OP_REQUIRES_SHARED(sim) { return s_active; }
