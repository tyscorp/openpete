// core/launcher/launcher_update.cpp - the update chip's runtime: the start
// decision (settings, the build gate, the sandbox, the harness pins), one
// worker thread per check running op_http_get, the result slot the game
// page's loop reads, the record's store, and the teardown at hand-off and
// close (contract in launcher_internal.h). The state machine itself is
// openpete_update_check.h.
#include "launcher_internal.h"

#include "openpete.h"
#include "openpete_build_id.h"
#include "openpete_crash.h"
#include "openpete_env_rows.h"
#include "openpete_http_get.h"
#include "openpete_log.h"
#include "openpete_paths.h"
#include "openpete_thread_roles.h"
#include "openpete_update_check.h"

#include <SDL3/SDL.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>

#ifndef _WIN32
#include <csignal>
#include <pthread.h>
#endif

namespace {

/* The endpoint, the site's static latest-release file. */
constexpr const char* kEndpoint = "https://openpete.pages.dev/api/latest";
/* The request's connect bound and whole-request bound, ms. */
constexpr int kConnectMs = 5000, kTotalMs = 10000;
/* HTTPS redirects followed. */
constexpr int kMaxRedirects = 3;
/* How long a teardown waits for a running check before detaching it, ms. */
constexpr Uint64 kJoinBoundMs = 250;
/* Where the site's download is, opened by a click on Available. */
constexpr const char* kSiteUrl = "https://openpete.com";

/* One check's inputs and result. */
struct Job {
    char url[256];
    char user_agent[96];
    bool loopback;
    char sonames[256];                      /* "" for the built-in list */
    bool ok;                                /* a response with status 200 arrived */
    char body[OP_HTTP_BODY_CAP + 1];
    char error[128];
    char backend[160];
    long status;
};

/* The chip's state for the process. The launcher thread and the worker
 * reach it only under s_up_lock; the worker touches only `job`, `abort`
 * and `done`, and never holds the lock across the request. */
struct Update {
    bool started;                           /* launcher_update_start has decided */
    bool live;                              /* checks may run (not hidden, not pinned) */
    bool auto_check;
    op_update_interval interval;
    char running[OP_UPDATE_TAG_CAP];        /* the running release tag */
    char path[1024];                        /* update-check.toml */
    op_update_view view;
    op_update_view before;                  /* the view when the running check started */
    op_update_record record;
    int64_t check_started;
    SDL_Thread* worker;
    Job job;
    bool abort;                             /* the launcher asked the running check to stop */
    bool done;                              /* the worker wrote its result */
};

const op_lock_cap_t s_up_lock = {};
SDL_Mutex* s_mx;
std::atomic<int> s_mx_once{0};
Update u OP_GUARDED_BY_CAP(s_up_lock);

/** @brief Lock the module's mutex, creating it on first use from any thread. */
void up_lock() OP_ACQUIRE_CAP(s_up_lock) OP_NO_THREAD_SAFETY_ANALYSIS {
    if (s_mx_once.load(std::memory_order_acquire) != 2) {
        int expect = 0;
        if (s_mx_once.compare_exchange_strong(expect, 1)) {
            s_mx = SDL_CreateMutex();
            s_mx_once.store(2, std::memory_order_release);
        } else {
            while (s_mx_once.load(std::memory_order_acquire) != 2) SDL_Delay(0);
        }
    }
    SDL_LockMutex(s_mx);
}

/** @brief Unlock the module's mutex. */
void up_unlock() OP_RELEASE_CAP(s_up_lock) OP_NO_THREAD_SAFETY_ANALYSIS { SDL_UnlockMutex(s_mx); }

/** @brief The abort callback op_http_get polls: true once the launcher asked the running check to stop.
 *
 * @param ud Unused.
 * @return true when aborted. */
bool job_aborted(void* ud) {
    (void)ud;
    up_lock();
    const bool a = u.abort;
    up_unlock();
    return a;
}

/** @brief Block the signals libcurl may raise on the worker (SIGPIPE on a reset peer, SIGALRM from a resolver timeout), as the log pump does. */
void block_worker_signals() {
#ifndef _WIN32
    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGPIPE);
    sigaddset(&mask, SIGALRM);
    pthread_sigmask(SIG_BLOCK, &mask, nullptr);
#endif
}

/** @brief The worker: copy the job's inputs, run one GET without the lock, then write the outcome and set `done`.
 *
 * @param p Unused.
 * @return 0. */
int SDLCALL update_worker(void* p) {
    (void)p;
    OP_ROLE_BIND(updcheck);
    openpete_crash_thread_attach();
    block_worker_signals();
    up_lock();
    Job in = u.job;
    up_unlock();
    const op_http_request req = {in.url, in.user_agent, kConnectMs, kTotalMs, kMaxRedirects, in.loopback,
                                 job_aborted, nullptr, in.sonames[0] ? in.sonames : nullptr};
    op_http_response r;
    const int rc = op_http_get(&req, &r);
    up_lock();
    Job& j = u.job;
    j.status = r.status;
    j.ok = rc == 0 && r.status == 200;
    memcpy(j.body, r.body, sizeof j.body);
    snprintf(j.error, sizeof j.error, "%s", rc != 0 ? r.error : j.ok ? "" : "HTTP status not 200");
    snprintf(j.backend, sizeof j.backend, "%s", r.backend);
    u.done = true;
    up_unlock();
    return 0;
}

/** @brief Report whether a URL override names exactly the loopback host 127.0.0.1, over http or https.
 *
 * @param url The override.
 * @param http Receives true for plain http.
 * @return true when admitted. */
bool loopback_override(const char* url, bool* http) {
    static const char* const kPrefix[] = {"http://127.0.0.1", "https://127.0.0.1"};
    for (int i = 0; i < 2; ++i) {
        const size_t n = strlen(kPrefix[i]);
        const char next = url[n];
        if (strncmp(url, kPrefix[i], n) == 0 && (next == ':' || next == '/' || next == '\0')) {
            *http = i == 0;
            return true;
        }
    }
    return false;
}

/** @brief A view of a state naming a tag.
 *
 * @param st The state.
 * @param tag The tag, "" for none.
 * @return The view. */
op_update_view make_view(op_update_state st, const char* tag) {
    op_update_view v{};
    v.state = st;
    snprintf(v.tag, sizeof v.tag, "%s", tag);
    return v;
}

/** @brief Show a new view and log it.
 *
 * @param v The view.
 * @param why What changed it, for the log. */
void show(op_update_view v, const char* why) OP_REQUIRES_CAP(s_up_lock) {
    u.view = v;
    OPL_INFO_F("launcher", "update chip: %s%s%s (%s)", op_update_state_name(v.state), v.tag[0] ? " " : "", v.tag,
               why);
}

/** @brief Hide the chip and log why.
 *
 * @param why The reason.
 * @return false, for the caller's decision. */
bool hide(const char* why) OP_REQUIRES_CAP(s_up_lock) {
    show(make_view(OP_UPDATE_HIDDEN, ""), why);
    return false;
}

/** @brief Start a check on the worker unless one runs.
 *
 * @param automatic true for the launcher-start check, false for a click. */
void start_check(bool automatic) OP_REQUIRES_CAP(s_up_lock) {
    if (u.worker) return;
    u.before = u.view;
    u.check_started = (int64_t)time(nullptr);
    u.abort = false;
    u.done = false;
    OPL_INFO_F("launcher", "update check: GET %s (%s)", u.job.url, automatic ? "automatic" : "clicked");
    show(op_update_on_start(u.view, automatic), automatic ? "automatic check started" : "check clicked");
    u.worker = SDL_CreateThread(update_worker, "openpete-updcheck", nullptr);
    if (u.worker) return;
    OPL_WARN_F("launcher", "update check: the worker did not start: %s", SDL_GetError());
    show(op_update_fold(u.before, nullptr, u.running, u.check_started, &u.record), "worker failed");
}

/** @brief Take a finished check: fold it into the view and the record, store the record, and reap the worker. */
void take_result() OP_REQUIRES_CAP(s_up_lock) {
    const Job& j = u.job;
    OPL_INFO_F("launcher", "update check: %s, status %ld%s%s, backend %s", j.ok ? "answered" : "failed", j.status,
               j.error[0] ? ", " : "", j.error, j.backend[0] ? j.backend : "none");
    show(op_update_fold(u.before, j.ok ? j.body : nullptr, u.running, u.check_started, &u.record), "check finished");
    if (op_update_record_store(u.path, &u.record) != 0)
        OPL_WARN_F("launcher", "update check: could not write %s", u.path);
    SDL_WaitThread(u.worker, nullptr);
    u.worker = nullptr;
}

/** @brief Apply OPENPETE_UPDATE_CHECK_FAKE: off hides, a state name pins the view, version:vX.Y.Z stands in for the running version and the build gate.
 *
 * @param fake The value.
 * @return true when the value decided the chip (hidden or pinned); false for a version stand-in. */
bool apply_fake(const char* fake) OP_REQUIRES_CAP(s_up_lock) {
    int t[3];
    if (strncmp(fake, "version:", 8) == 0 && op_update_parse_tag(fake + 8, false, t)) {
        snprintf(u.running, sizeof u.running, "%s", fake + 8);
        return false;
    }
    static const struct { const char* name; op_update_state s; } kPins[] = {
        {"off", OP_UPDATE_HIDDEN},        {"idle", OP_UPDATE_IDLE},          {"checking", OP_UPDATE_CHECKING},
        {"failed", OP_UPDATE_FAILED},     {"uptodate", OP_UPDATE_UP_TO_DATE}, {"available:", OP_UPDATE_AVAILABLE}};
    for (const auto& k : kPins) {
        const size_t n = strlen(k.name);
        const bool prefix = k.name[n - 1] == ':';
        if (prefix ? strncmp(fake, k.name, n) != 0 : strcmp(fake, k.name) != 0) continue;
        show(make_view(k.s, prefix ? fake + n : (k.s == OP_UPDATE_UP_TO_DATE ? "v0.0.0" : "")),
             "OPENPETE_UPDATE_CHECK_FAKE");
        return true;
    }
    OPL_WARN_F("launcher", "update check: OPENPETE_UPDATE_CHECK_FAKE=%s not understood; the chip is off", fake);
    (void)hide("OPENPETE_UPDATE_CHECK_FAKE not understood");
    return true;
}

/** @brief Fill the job's endpoint from the harness override when it names the loopback host, else the built-in endpoint.
 *
 * @return false when an override names another host: the chip is off. */
bool choose_endpoint() OP_REQUIRES_CAP(s_up_lock) {
    const char* over = op_envrow_get("OPENPETE_UPDATE_CHECK_URL");
    u.job.loopback = false;
    if (!over || !*over) {
        snprintf(u.job.url, sizeof u.job.url, "%s", kEndpoint);
        return true;
    }
    bool http = false;
    if (!loopback_override(over, &http)) {
        OPL_WARN_F("launcher", "update check: OPENPETE_UPDATE_CHECK_URL=%s is not 127.0.0.1; the chip is off", over);
        return hide("URL override refused");
    }
    snprintf(u.job.url, sizeof u.job.url, "%s", over);
    u.job.loopback = http;
    return true;
}

/** @brief Decide whether the chip shows and checks: the settings, the sandbox, the harness variables and the build gate, in that order.
 *
 * @param opts The launcher's options.
 * @return true when checks may run. */
bool decide(const openpete_options_t* opts) OP_REQUIRES_CAP(s_up_lock) {
    const char* fake = op_envrow_get("OPENPETE_UPDATE_CHECK_FAKE");
    const bool faked = fake && *fake;
    if (opts->update_check == 0) return hide("--update-check 0");
    if (!faked && openpete_paths_sandbox()) return hide("sandboxed run");
    if (faked && apply_fake(fake)) return false;
    if (!u.running[0]) {
        const char* v = openpete_build_version();
        if (!op_update_build_gate(openpete_build_distributed() != 0, v)) return hide("not a release build");
        snprintf(u.running, sizeof u.running, "%s", v);
    }
    if (!op_http_available()) return hide("no HTTP backend");
    return choose_endpoint();
}

/** @brief Load the record, show the start state, and start the automatic check when due.
 *
 * @param opts The launcher's options. */
void begin(const openpete_options_t* opts) OP_REQUIRES_CAP(s_up_lock) {
    u.auto_check = opts->update_auto_check != 0;
    u.interval = opts->update_check_interval >= 0 ? (op_update_interval)opts->update_check_interval : OP_UPDATE_DAILY;
    snprintf(u.job.user_agent, sizeof u.job.user_agent, "openpete/%s", u.running);
    const char* sonames = op_envrow_get("OPENPETE_UPDATE_CHECK_LIBCURL");
    snprintf(u.job.sonames, sizeof u.job.sonames, "%s", sonames ? sonames : "");
    if (openpete_paths_state_file("update-check.toml", u.path, sizeof u.path, 1) != 0) u.path[0] = '\0';
    op_update_record_load(u.path[0] ? u.path : nullptr, &u.record);
    show(op_update_initial(&u.record, u.running), "launcher start");
    if (u.auto_check && op_update_due(u.interval, u.record.last_check, (int64_t)time(nullptr))) start_check(true);
}

/** @brief Wait up to the join bound for a stopped worker to set `done`.
 *
 * @return true when it did. */
bool wait_done() OP_REQUIRES_CAP(s_up_lock) {
    const Uint64 until = SDL_GetTicks() + kJoinBoundMs;
    while (!u.done && SDL_GetTicks() < until) {
        up_unlock();
        SDL_Delay(5);
        up_lock();
    }
    return u.done;
}

}  // namespace

void launcher_update_start(const openpete_options_t* opts) {
    up_lock();
    if (!u.started) {
        u.started = true;
        u.live = decide(opts);
        if (u.live) begin(opts);
    }
    up_unlock();
}

void launcher_update_pump(void) {
    up_lock();
    if (u.worker && u.done) take_result();
    up_unlock();
}

op_update_view launcher_update_view(void) {
    up_lock();
    const op_update_view v = u.view;
    up_unlock();
    return v;
}

void launcher_update_press(const char* how) {
    up_lock();
    OPL_INFO_F("launcher", "update chip: pressed (%s) in state %s", how, op_update_state_name(u.view.state));
    if (u.view.state == OP_UPDATE_AVAILABLE) launcher_open_url(kSiteUrl, "update chip");
    else if (u.view.state == OP_UPDATE_CHECKING) OPL_INFO_F("launcher", "%s", "update chip: a check is running; nothing to do");
    else if (!u.live) OPL_INFO_F("launcher", "%s", "update chip: pinned by the harness; no check");
    else start_check(false);
    up_unlock();
}

void launcher_update_teardown(const char* why) {
    up_lock();
    if (u.worker && u.done) {
        OPL_INFO_F("launcher", "update check: finished before the %s; stored", why);
        take_result();
    } else if (u.worker) {
        u.abort = true;
        if (wait_done()) {
            SDL_WaitThread(u.worker, nullptr);
            OPL_INFO_F("launcher", "update check: stopped by the %s; nothing written, still due", why);
        } else {
            SDL_DetachThread(u.worker);
            OPL_INFO_F("launcher", "update check: still running at the %s; detached, result discarded, still due", why);
        }
        u.worker = nullptr;
    }
    up_unlock();
}
