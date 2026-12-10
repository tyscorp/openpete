/* log_line_integrity_test - every line reaching a file that stdout and
 * stderr share arrives whole.
 *
 * fd 1 and fd 2 are pointed at one open file, as a shell's `> f 2>&1` does,
 * and the stderr file sink (openpete_log_file_open) is started, so stderr
 * reaches the file through the pipe and the pump thread while stdout writes
 * it directly. Logger threads write distinct records with openpete_logf,
 * first in the plain format and then in the JSON format, while stdout
 * threads write distinct records with openpete_log_stdoutf. Each record's
 * padding length depends on its id, so a record cut short or spliced with
 * another is recognised.
 *
 * The verdict counts, in the shared file and in the sink's log file (which
 * carries the logger records only): lines that are not exactly one whole
 * record, records seen twice, and records missing. Any nonzero count fails.
 *
 * Usage: log_line_integrity_test [logger_threads] [stdout_threads] [records]
 * POSIX only: threads, dup2 and mkdtemp. */

#include "openpete_log.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Link stubs for log_file.c's dependencies the test never reaches: the
 * sink path is always given, and the pump needs no crash stack. */
/** @brief Report no config value: the test passes the sink path explicitly. */
const char* openpete_config_env(const char* name) { (void)name; return NULL; }
/** @brief Refuse the state directory: the test passes the sink path explicitly. */
int openpete_paths_state_dir(const char* leaf, char* out, size_t cap, int create) {
    (void)leaf; (void)out; (void)cap; (void)create;
    return -1;
}
/** @brief Do nothing: the pump thread needs no crash alternate stack here. */
void openpete_crash_thread_attach(void) {}

#define MAX_THREADS 16
#define KINDS 3  /* 0 plain logger, 1 JSON logger, 2 stdout */

static int g_records = 2000;
static unsigned char* g_seen[KINDS][MAX_THREADS];

typedef struct { int kind, id; } worker_t;

/** @brief Return the padding length of record n of thread t: 0 to 299 bytes, so lines cross pipe and stdio buffer boundaries at varying offsets. */
static int pad_len(int t, int n) { return (n * 37 + t * 101) % 300; }

static char g_pad[400];

/** @brief Thread body: write g_records records of one kind, each naming its thread and index. */
static void* worker(void* arg) {
    const worker_t* w = (const worker_t*)arg;
    const char tag = "PJS"[w->kind];
    for (int n = 0; n < g_records; n++) {
        const int p = pad_len(w->id, n);
        if (w->kind == 2)
            openpete_log_stdoutf("stdout-rec=%c%02d.%06d pad=%.*s end\n", tag, w->id, n, p, g_pad);
        else
            OPL_INFO_F("lt", "rec=%c%02d.%06d pad=%.*s end", tag, w->id, n, p, g_pad);
    }
    return NULL;
}

/** @brief Run nthreads workers of one kind to completion. */
static void run_phase(int kind, int nthreads, worker_t* ws, pthread_t* th) {
    for (int i = 0; i < nthreads; i++) {
        ws[i].kind = kind;
        ws[i].id = i;
        pthread_create(&th[i], NULL, worker, &ws[i]);
    }
}

/** @brief Return 1 and mark the record seen when s is exactly one whole record body of the given kind followed by tail and the end of the line.
 *
 * The body is `rec=<tag><tt>.<nnnnnn> pad=<x * pad_len> end`. */
static int take_body(const char* s, int kind, const char* tail) {
    int t, n, used = 0;
    char tag;
    if (sscanf(s, "rec=%c%2d.%6d pad=%n", &tag, &t, &n, &used) != 3 || used == 0) return 0;
    if (tag != "PJS"[kind] || t < 0 || t >= MAX_THREADS || n < 0 || n >= g_records) return 0;
    if (!g_seen[kind][t]) return 0;
    const int p = pad_len(t, n);
    const char* q = s + used;
    for (int i = 0; i < p; i++)
        if (q[i] != 'x') return 0;
    q += p;
    if (strncmp(q, " end", 4) != 0 || strcmp(q + 4, tail) != 0) return 0;
    if (g_seen[kind][t][n] < 255) g_seen[kind][t][n]++;
    return 1;
}

/** @brief Return 1 when line is exactly one whole plain-format logger record, `<t> [info ] lt: <body>`. */
static int plain_record(const char* line) {
    const char* s = line;
    while (*s == ' ') s++;
    const char* d = s;
    while (*s >= '0' && *s <= '9') s++;
    if (s == d || *s++ != '.') return 0;
    for (int i = 0; i < 4; i++, s++)
        if (*s < '0' || *s > '9') return 0;
    static const char mid[] = " [info ] lt: ";
    if (strncmp(s, mid, sizeof mid - 1) != 0) return 0;
    return take_body(s + sizeof mid - 1, 0, "");
}

/** @brief Return 1 when line is exactly one whole JSON-format logger record. */
static int json_record(const char* line) {
    static const char head[] = "{\"t\":";
    static const char mid[] = ",\"level\":\"info\",\"subsystem\":\"lt\",\"msg\":\"";
    if (strncmp(line, head, sizeof head - 1) != 0) return 0;
    const char* s = line + sizeof head - 1;
    const char* d = s;
    while ((*s >= '0' && *s <= '9') || *s == '.') s++;
    if (s == d || strncmp(s, mid, sizeof mid - 1) != 0) return 0;
    return take_body(s + sizeof mid - 1, 1, "\"}");
}

/** @brief Return 1 when line is exactly one whole stdout record. */
static int stdout_record(const char* line) {
    static const char head[] = "stdout-";
    if (strncmp(line, head, sizeof head - 1) != 0) return 0;
    return take_body(line + sizeof head - 1, 2, "");
}

/** @brief Return 1 when line is exactly one whole record of a kind in kinds_mask (bit k for kind k). */
static int whole_record(const char* line, int kinds_mask) {
    return ((kinds_mask & 1) && plain_record(line)) ||
           ((kinds_mask & 2) && json_record(line)) ||
           ((kinds_mask & 4) && stdout_record(line));
}

/** @brief Count the records of the kinds in kinds_mask seen more than once into *dup and never into *missing.
 *
 * Kinds 0 and 1 have nlog writer threads, kind 2 has nout. */
static void tally_records(int kinds_mask, int nlog, int nout, long* dup, long* missing) {
    for (int k = 0; k < KINDS; k++) {
        if (!(kinds_mask & (1 << k))) continue;
        const int nt = k == 2 ? nout : nlog;
        for (int t = 0; t < nt; t++)
            for (int n = 0; n < g_records; n++) {
                *missing += g_seen[k][t][n] == 0;
                *dup += g_seen[k][t][n] > 1;
            }
    }
}

/** @brief Count the malformed lines of path, then the duplicate and missing records of the kinds it must carry; print the tallies under label.
 *
 * @param kinds_mask Bit k set when the file must carry kind k's records.
 * @return The sum of malformed lines, duplicates and missing records. */
static long verify_file(const char* path, const char* label, int kinds_mask, int nlog, int nout) {
    for (int k = 0; k < KINDS; k++)
        for (int t = 0; t < MAX_THREADS; t++)
            memset(g_seen[k][t], 0, (size_t)g_records);
    FILE* f = fopen(path, "rb");
    if (!f) { printf("FAIL: cannot read %s\n", path); return 1; }
    static char line[1 << 16];
    long lines = 0, bad = 0;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\n")] = '\0';
        lines++;
        if (whole_record(line, kinds_mask)) continue;
        if (bad < 3) printf("  %s malformed: %.160s\n", label, line);
        bad++;
    }
    fclose(f);
    long dup = 0, missing = 0;
    tally_records(kinds_mask, nlog, nout, &dup, &missing);
    printf("%s: lines=%ld malformed=%ld duplicate=%ld missing=%ld\n",
           label, lines, bad, dup, missing);
    return bad + dup + missing;
}

/** @brief Make a fresh directory under $TMPDIR (else /tmp) into out.
 *
 * @return 0 on success, -1 when the name does not fit or mkdtemp fails. */
static int make_scratch_dir(char* out, size_t cap) {
    const char* tmp = getenv("TMPDIR");
    if (!tmp || !*tmp) tmp = "/tmp";
    if (snprintf(out, cap, "%s/openpete-log-integrity.XXXXXX", tmp) >= (int)cap) return -1;
    return mkdtemp(out) ? 0 : -1;
}

/** @brief Point fd 1 and fd 2 at one open file description of path, as `> path 2>&1` does, keeping the originals in keep[0] and keep[1].
 *
 * stdout is made fully buffered first, as it is behind a file redirect.
 * @return 0 on success, -1 when the file or a duplicate cannot be opened. */
static int redirect_std(const char* path, int keep[2]) {
    setvbuf(stdout, NULL, _IOFBF, BUFSIZ);
    fflush(stdout);
    keep[0] = dup(1);
    keep[1] = dup(2);
    FILE* sf = fopen(path, "wb");
    if (!sf || keep[0] < 0 || keep[1] < 0) return -1;
    dup2(fileno(sf), 1);
    dup2(fileno(sf), 2);
    fclose(sf);
    return 0;
}

/** @brief Flush stdout and point fd 1 and fd 2 back at keep[0] and keep[1]. */
static void restore_std(const int keep[2]) {
    fflush(stdout);
    dup2(keep[0], 1);
    dup2(keep[1], 2);
    close(keep[0]);
    close(keep[1]);
}

/** @brief Run the plain-format phase (nlog logger and nout stdout threads), then the JSON-format phase (nlog logger threads), each to completion. */
static void run_writers(int nlog, int nout) {
    worker_t ws[2 * MAX_THREADS];
    pthread_t th[2 * MAX_THREADS];
    memset(th, 0, sizeof th);
    openpete_log_set_format(OPENPETE_LOG_PLAIN);
    run_phase(0, nlog, ws, th);
    run_phase(2, nout, ws + nlog, th + nlog);
    for (int i = 0; i < nlog + nout; i++) pthread_join(th[i], NULL);
    openpete_log_set_format(OPENPETE_LOG_JSON);
    run_phase(1, nlog, ws, th);
    for (int i = 0; i < nlog; i++) pthread_join(th[i], NULL);
}

int main(int argc, char** argv) {
    int nlog = argc > 1 ? atoi(argv[1]) : 6;
    int nout = argc > 2 ? atoi(argv[2]) : 2;
    if (argc > 3) g_records = atoi(argv[3]);
    if (nlog < 1 || nlog > MAX_THREADS || nout < 1 || nout > MAX_THREADS || g_records < 1) {
        printf("usage: log_line_integrity_test [logger_threads 1-16] [stdout_threads 1-16] [records]\n");
        return 2;
    }
    memset(g_pad, 'x', sizeof g_pad);
    for (int k = 0; k < KINDS; k++)
        for (int t = 0; t < MAX_THREADS; t++)
            g_seen[k][t] = (unsigned char*)calloc((size_t)g_records, 1);

    char dir[512], shared[600], sink[600], lock[620];
    if (make_scratch_dir(dir, sizeof dir) != 0) { printf("FAIL: cannot make a scratch directory\n"); return 1; }
    snprintf(shared, sizeof shared, "%s/shared.txt", dir);
    snprintf(sink, sizeof sink, "%s/sink.log", dir);
    snprintf(lock, sizeof lock, "%s.lock", sink);

    int keep[2];
    if (redirect_std(shared, keep) != 0) { printf("FAIL: cannot open %s\n", shared); return 1; }
    openpete_log_init(OPENPETE_LOG_PLAIN, "*:info");
    const int sink_rc = openpete_log_file_open(sink);
    run_writers(nlog, nout);
    openpete_log_file_close();
    restore_std(keep);

    if (sink_rc != 0) { printf("FAIL: the stderr file sink did not start\n"); return 1; }
    printf("log_line_integrity: %d logger threads, %d stdout threads, %d records each\n",
           nlog, nout, g_records);
    long errs = verify_file(shared, "shared stdout+stderr file", 7, nlog, nout);
    errs += verify_file(sink, "stderr sink log", 3, nlog, nout);
    printf("%s\n", errs ? "FAIL" : "PASS");
    unlink(shared);
    unlink(sink);
    unlink(lock);
    rmdir(dir);
    return errs ? 1 : 0;
}
