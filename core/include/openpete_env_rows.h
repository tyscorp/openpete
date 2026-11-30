/* openpete_env_rows.h - the values of the OPENPETE_* environment variables
 * the program sets or edits, held apart from the process environment.
 *
 * glibc's setenv of a name the environment does not hold reallocates the
 * environ array and frees the old one, and getenv walks that array with no
 * lock, so a setenv on one thread can free the array a getenv on another
 * thread (a renderer worker, a driver thread) is reading. The process
 * environment is therefore written only at boot, before the first thread
 * starts. A variable the program sets after that is a slot here instead:
 * a live knob registry row (core/config/knob_registry.c), seeded once from
 * the environment; every variable the game-neutral config stage
 * (openpete_config_apply_neutral) sets, published before the launcher
 * starts; and every variable the identified config stage
 * (openpete_config_apply) or a flag that stands for a variable
 * (--freecam-pose, --freecam-path, --player-pose) sets, published here when
 * the game is known, after the launcher's window, device and threads may
 * exist. Every reader of an OPENPETE_* variable reads op_envrow_get, which
 * answers from the slot when there is one and from the process environment
 * otherwise. A write publishes an immutable copy of the value with one
 * atomic pointer store, so a reader on any thread sees the old value or the
 * new one, never a partial one.
 *
 * Copies are never freed: each slot keeps every distinct value it has held
 * and a write of a value held before republishes that copy, so the memory a
 * slot holds is bounded by the distinct values written to it, and a pointer
 * a reader received stays valid for the life of the process.
 */
#ifndef OPENPETE_ENV_ROWS_H
#define OPENPETE_ENV_ROWS_H

#ifdef __cplusplus
extern "C" {
#endif

/* Slots the store holds: the live registry rows, the config stage's
 * [env] winners (at most 128 in one stage) and the flag variables. */
#define OP_ENVROW_MAX 256

/** @brief Create the slot for an environment variable, holding its value in the process environment now.
 *
 * Called at boot, after the last write to the process environment and
 * before a thread reads the variable through op_envrow_get. The slot is
 * published with release order, so a reader on another thread that finds
 * it sees its seeded value. A name that already has a slot keeps the value
 * published there (op_envrow_publish); a released slot (op_envrow_release)
 * takes the environment's value.
 * @param name The variable.
 * @return 0, or -1 when the name is NULL or every slot is taken. */
int op_envrow_seed(const char* name);

/** @brief Read a variable: its slot's current value, else the process environment.
 *
 * A set-but-empty value reads as "" and an unset one as NULL, in the slot
 * as in the environment. A name with no slot, and a released slot, read
 * getenv, which is safe because nothing writes the process environment
 * after boot.
 * @param name The variable.
 * @return The value, valid for the life of the process when it came from a slot; NULL when unset. */
const char* op_envrow_get(const char* name);

/** @brief Report whether a variable has a slot.
 *
 * @param name The variable.
 * @return 1 when op_envrow_seed or op_envrow_publish created a slot for it, else 0. */
int op_envrow_has(const char* name);

/** @brief Publish a new value for a variable's slot.
 *
 * The value is copied (or a copy the slot held before is reused) and the
 * copy's pointer stored with release order. Writers on several threads are
 * serialized; readers never wait.
 * @param name The variable.
 * @param value The new value; NULL unsets it, "" sets it empty.
 * @return 0, or -1 when the name has no slot or the copy cannot be allocated. */
int op_envrow_set(const char* name, const char* value);

/** @brief Publish a value for a variable, creating its slot when it has none.
 *
 * The slot's value shadows the process environment from then on: NULL
 * reads as unset even where the environment holds the variable. Called by
 * the config stages and the option parser on the main thread; any thread
 * may read concurrently.
 * @param name The variable.
 * @param value The value; NULL unsets it, "" sets it empty.
 * @return 0, or -1 when the name is NULL, every slot is taken or the copy cannot be allocated. */
int op_envrow_publish(const char* name, const char* value);

/** @brief Return a variable's slot to the process environment: op_envrow_get reads getenv for it again.
 *
 * A later resolution that no longer sets the variable releases it, so the
 * environment the user exported shows through.
 * @param name The variable; a name with no slot is left alone. */
void op_envrow_release(const char* name);

/** @brief Call fn for every slot with its variable and the value op_envrow_get returns for it now.
 *
 * Slots are visited in creation order. A slot whose value is unset is
 * passed with NULL.
 * @param fn The callback.
 * @param ctx Passed to fn. */
void op_envrow_each(void (*fn)(const char* name, const char* value, void* ctx), void* ctx);

#ifdef __cplusplus
}
#endif

#endif /* OPENPETE_ENV_ROWS_H */
