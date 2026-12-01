/* core/mods/mod_prepare.c - the mod prepare worker (mod_prepare.h).
 *
 * One SDL thread takes jobs off a FIFO under a mutex and runs each step.
 * A job carries two holds, the submitter's and the worker's (or the
 * dropping shutdown's); the last release frees it. `done` is published
 * with release order after `result` is written, so a submitter that reads
 * done == 1 reads the step's result and everything the step wrote. */
#include "mod_prepare.h"
#include "openpete_log.h"
#include "openpete_thread_roles.h"

#include <SDL3/SDL.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>

struct mod_prep_job {
    mod_prep_job_t* next;          /* FIFO link, under the queue lock */
    mod_prep_fn     run;
    void*           arg;
    void          (*free_arg)(void*);
    char            tag[64];
    int             result;        /* written before done is published */
    _Atomic int     done;
    _Atomic int     holds;         /* submitter + worker */
};

/* The queue's lock: s_wk_mx, created once from the first submit. */
static const op_lock_cap_t s_wk_lock;
static SDL_Mutex* s_wk_mx;
static atomic_int s_wk_mx_once;

static struct {
    SDL_Condition*  cv;
    SDL_Thread*     th;
    mod_prep_job_t* head;
    mod_prep_job_t* tail;
    int             quit;
    int             failed;        /* thread creation failed: run inline */
} s_wk OP_GUARDED_BY_CAP(s_wk_lock);

/** @brief Lock the queue, creating its mutex on first use from any thread. */
static void wk_lock(void) OP_ACQUIRE_CAP(s_wk_lock) OP_NO_THREAD_SAFETY_ANALYSIS {
    if (atomic_load_explicit(&s_wk_mx_once, memory_order_acquire) != 2) {
        if (atomic_compare_exchange_strong(&s_wk_mx_once, &(int){0}, 1)) {
            s_wk_mx = SDL_CreateMutex();
            atomic_store_explicit(&s_wk_mx_once, 2, memory_order_release);
        } else {
            while (atomic_load_explicit(&s_wk_mx_once, memory_order_acquire) != 2) SDL_Delay(0);
        }
    }
    SDL_LockMutex(s_wk_mx);
}

/** @brief Unlock the queue. */
static void wk_unlock(void) OP_RELEASE_CAP(s_wk_lock) OP_NO_THREAD_SAFETY_ANALYSIS {
    SDL_UnlockMutex(s_wk_mx);
}

static _Thread_local int t_on_worker;

/** @brief Drop one hold on a job, freeing it when it was the last. */
static void job_unhold(mod_prep_job_t* job) {
    if (atomic_fetch_sub(&job->holds, 1) == 1) free(job);
}

/** @brief Run a job's step, free its argument and publish its result; the runner's hold, when it has one, is dropped by its caller. */
static void job_run(mod_prep_job_t* job) {
    const Uint64 t0 = SDL_GetTicksNS(); /* clock-guard: wall */
    job->result = job->run(job->arg);
    if (job->free_arg) job->free_arg(job->arg);
    job->arg = NULL;
    OPL_INFO_F("mods", "%s: prepare finished (result %d) in %.1f ms on the prepare worker",
               job->tag, job->result,
               (double)(SDL_GetTicksNS() - t0) / 1e6); /* clock-guard: wall */
    atomic_store_explicit(&job->done, 1, memory_order_release);
}

/** @brief Body of the prepare worker thread: run queued jobs in order until shutdown.
 *
 * @param ud Unused.
 * @return 0. */
static int SDLCALL prep_worker_main(void* ud) {
    OP_ROLE_BIND(modprep);
    (void)ud;
    t_on_worker = 1;
    for (;;) {
        wk_lock();
        while (!s_wk.head && !s_wk.quit) SDL_WaitCondition(s_wk.cv, s_wk_mx);
        if (s_wk.quit) { wk_unlock(); return 0; }
        mod_prep_job_t* job = s_wk.head;
        s_wk.head = job->next;
        if (!s_wk.head) s_wk.tail = NULL;
        wk_unlock();
        job_run(job);
        job_unhold(job);
    }
}

/** @brief Create the worker's condition and thread on first use; called under the queue lock.
 *
 * @return 1 when the worker runs, 0 when jobs must run inline (creation
 *         failed, or the worker was shut down). */
static int prep_worker_start(void) OP_REQUIRES_CAP(s_wk_lock) {
    if (s_wk.th) return 1;
    if (s_wk.failed || s_wk.quit) return 0;   /* after shutdown: inline */
    if (!s_wk.cv) s_wk.cv = SDL_CreateCondition();
    if (s_wk_mx && s_wk.cv)
        s_wk.th = SDL_CreateThread(prep_worker_main, "openpete-modprep", NULL);
    if (!s_wk.th) {
        OPL_WARN_F("mods", "prepare worker: thread creation failed (%s) - "
                   "enables prepare on the calling thread", SDL_GetError());
        s_wk.failed = 1;
        return 0;
    }
    return 1;
}

mod_prep_job_t* mod_prep_submit(const char* tag, mod_prep_fn run, void* arg,
                                void (*free_arg)(void*)) {
    mod_prep_job_t* job = (mod_prep_job_t*)calloc(1, sizeof *job);
    if (!job) {
        if (free_arg) free_arg(arg);
        return NULL;
    }
    job->run = run;
    job->arg = arg;
    job->free_arg = free_arg;
    snprintf(job->tag, sizeof job->tag, "%s", tag ? tag : "?");
    atomic_init(&job->done, 0);
    wk_lock();
    if (!prep_worker_start()) {
        wk_unlock();
        atomic_init(&job->holds, 1);   /* the submitter's alone */
        job_run(job);
        return job;
    }
    atomic_init(&job->holds, 2);
    if (s_wk.tail) s_wk.tail->next = job;
    else s_wk.head = job;
    s_wk.tail = job;
    SDL_SignalCondition(s_wk.cv);
    wk_unlock();
    return job;
}

int mod_prep_done(const mod_prep_job_t* job) {
    return atomic_load_explicit(&job->done, memory_order_acquire);
}

int mod_prep_result(const mod_prep_job_t* job) { return job->result; }

void mod_prep_release(mod_prep_job_t* job) {
    if (job) job_unhold(job);
}

int mod_prep_on_worker(void) { return t_on_worker; }

void mod_prep_shutdown(void) {
    wk_lock();
    SDL_Thread* th = s_wk.th;
    s_wk.quit = 1;
    mod_prep_job_t* drop = s_wk.head;
    s_wk.head = s_wk.tail = NULL;
    s_wk.th = NULL;
    if (s_wk.cv) SDL_SignalCondition(s_wk.cv);
    wk_unlock();
    if (th) SDL_WaitThread(th, NULL);
    while (drop) {
        mod_prep_job_t* next = drop->next;
        if (drop->free_arg) drop->free_arg(drop->arg);
        drop->arg = NULL;
        drop->result = -1;
        atomic_store_explicit(&drop->done, 1, memory_order_release);
        job_unhold(drop);
        drop = next;
    }
}
