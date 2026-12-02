/* late_switch.h - which record set a sub-tick present draws (the late switch).
 *
 * A sub-tick present between ticks N-1 and N shows tick N-1's set of moby and
 * particle records before alpha 1: a record both ticks hold lerps, a record
 * tick N freed or handed to a new record holds its N-1 state, and a record
 * tick N spawned is absent. At alpha 1 the present shows tick N's set, the
 * instant every other channel reaches tick N. The display already lags one
 * tick (alpha 0 shows N-1), so the switch adds no latency.
 *
 * A game's re-extract opens each present with late_switch_present_begin and
 * closes it with late_switch_present_end; the record passes read the verdict
 * (late_switch_active): moby_reextract (spawn deferral and the despawned-record
 * replay, renderer/moby.c) and shadow_reextract, which leaves out the shadow of
 * each moby moby_reextract deferred (late_switch_deferred). A game supplies only the
 * inputs those passes read: the object capture (spawned and evicted entries,
 * keyed with the slot's allocation serial where game_layout.moby.alloc_respawn
 * is set) and tick N-1's queue (a snapshot copy, or a scratch capture the
 * orchestrator's prev_recs returns). */
#ifndef OPENPETE_RENDERER_LATE_SWITCH_H
#define OPENPETE_RENDERER_LATE_SWITCH_H

#include <stdint.h>

#include "openpete_thread_roles.h"   /* OP_REQUIRES */

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Decide whether the present in flight shows tick N-1's record sets, and hold that verdict until late_switch_present_end.
 *
 * The switch applies to a camera-bracketed present before alpha 1 outside a
 * held cut (a held cut shows tick N-1's sets already), with
 * OPENPETE_LATE_SWITCH unset or nonzero (read once; 0 shows tick N's set at
 * every alpha, for a same-binary A/B).
 * @param bracketed Nonzero when the present's camera is bracketed between the tick pair.
 * @param alpha The present's bracket alpha.
 * @param hold Nonzero on a held camera cut.
 * @return 1 when the present shows tick N-1's sets, else 0. */
int late_switch_present_begin(int bracketed, double alpha, int hold) OP_REQUIRES(sim);

/** @brief Close the present late_switch_present_begin opened: the verdict reads 0 again. */
void late_switch_present_end(void) OP_REQUIRES(sim);

/** @brief The verdict late_switch_present_begin took for the present in flight, 0 outside one.
 *
 * @return 1 when the present shows tick N-1's record sets, else 0. */
int late_switch_active(void) OP_REQUIRES_SHARED(sim);

/** @brief The bracket alpha late_switch_present_begin was given for the last present it opened.
 *
 * @return The alpha. */
double late_switch_alpha(void) OP_REQUIRES_SHARED(sim);

/** @brief Record that the present in flight leaves a moby out as new in tick N's capture.
 *
 * The moby passes record each moby they defer (moby_native_late_spawned); the
 * drop-shadow walk reads the record (late_switch_deferred), so a shadow is
 * left out exactly when its moby was. The record is cleared when a present
 * opens and when it closes. A full record refuses the moby, which the caller
 * then draws.
 * @param moby The moby's PSX address.
 * @return 1 when recorded (or already recorded), 0 when the record is full. */
int late_switch_defer(uint32_t moby) OP_REQUIRES(sim);

/** @brief Whether the moby passes of the present in flight left @p moby out (late_switch_defer).
 *
 * @param moby The moby's PSX address.
 * @return 1 when deferred, else 0. */
int late_switch_deferred(uint32_t moby) OP_REQUIRES_SHARED(sim);

#ifdef __cplusplus
}
#endif

#endif /* OPENPETE_RENDERER_LATE_SWITCH_H */
