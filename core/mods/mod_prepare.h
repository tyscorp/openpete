/* core/mods/mod_prepare.h - the mod prepare worker: one thread that runs a
 * mod's blocking file work (shader compiles) for a live enable, so the sim
 * thread's tick boundary never waits on it. The live-toggle drain submits a
 * job and keeps the enable request queued until the job is done; entry then
 * runs on the sim thread against a warm cache. A job is an opaque step
 * function and its argument, so any work an enable must finish before entry
 * (a code-object compile included) rides the same queue.
 * Engine-internal (mod_loader.c). */
#ifndef OPENPETE_MOD_PREPARE_H
#define OPENPETE_MOD_PREPARE_H

/* One submitted job. Shared by the submitter and the worker; freed by
 * whichever of them lets go of it last. */
typedef struct mod_prep_job mod_prep_job_t;

/* A job's step: runs on the worker with the job's argument.
 * Returns 0 on success, nonzero on failure. */
typedef int (*mod_prep_fn)(void* arg);

/** @brief Queue a job on the prepare worker, starting the worker on first use.
 *
 * The worker runs @p run with @p arg and then frees @p arg with
 * @p free_arg (when not NULL). Without a worker (its creation failed) the
 * job runs on the calling thread before return.
 * @param tag A name for the worker's log lines (a mod id); copied.
 * @param run The step.
 * @param arg Its argument, owned by the job from here.
 * @param free_arg Frees @p arg after the run, or NULL.
 * @return The job, which the caller releases with mod_prep_release; NULL on
 *         allocation failure, when @p arg has been freed and nothing ran. */
mod_prep_job_t* mod_prep_submit(const char* tag, mod_prep_fn run, void* arg,
                                void (*free_arg)(void*));

/** @brief Return whether a job's step has finished; an atomic read.
 *
 * @param job The job.
 * @return 1 when finished, 0 while queued or running. */
int mod_prep_done(const mod_prep_job_t* job);

/** @brief Return a finished job's step result.
 *
 * @param job The job; mod_prep_done must have returned 1.
 * @return The step's result. */
int mod_prep_result(const mod_prep_job_t* job);

/** @brief Drop the submitter's hold on a job; a job still queued or running is freed by the worker when it finishes.
 *
 * @param job The job, or NULL. */
void mod_prep_release(mod_prep_job_t* job);

/** @brief Return whether the calling thread is the prepare worker.
 *
 * @return 1 on the worker, else 0. */
int mod_prep_on_worker(void);

/** @brief Stop the worker: drop every queued job unrun, let the running one finish, and join the thread.
 *
 * A dropped job reads as done with result -1. Safe without a worker. */
void mod_prep_shutdown(void);

#endif
