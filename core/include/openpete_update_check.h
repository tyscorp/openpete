/* openpete_update_check.h - the launcher's update check as pure functions:
 * the release-tag parse and compare, the build gate, the persisted record
 * (update-check.toml) and the chip's state machine. No I/O besides the
 * record's load and store, no threads, no imgui; the launcher's pump and
 * tests/unit/update_check_test.c drive it. */
#ifndef OPENPETE_UPDATE_CHECK_H
#define OPENPETE_UPDATE_CHECK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* A release tag's capacity, "v" and three numbers and the NUL. */
#define OP_UPDATE_TAG_CAP 32

/* What the chip shows. */
typedef enum op_update_state {
    OP_UPDATE_HIDDEN = 0,  /* no chip */
    OP_UPDATE_IDLE,        /* "Check for updates" */
    OP_UPDATE_CHECKING,    /* spinner, "Checking for updates..." */
    OP_UPDATE_FAILED,      /* red light, "Failed to check for updates" */
    OP_UPDATE_UP_TO_DATE,  /* dim green light, "Up to date (vX.Y.Z)" */
    OP_UPDATE_AVAILABLE    /* amber light, "Update available (vX.Y.Z)" */
} op_update_state;

/* The automatic check's interval. */
typedef enum op_update_interval {
    OP_UPDATE_EVERY_LAUNCH = 0,
    OP_UPDATE_DAILY,
    OP_UPDATE_WEEKLY
} op_update_interval;

/* The persisted outcome of the last check. */
typedef enum op_update_result {
    OP_UPDATE_RESULT_NONE = 0,
    OP_UPDATE_RESULT_UP_TO_DATE,
    OP_UPDATE_RESULT_AVAILABLE,
    OP_UPDATE_RESULT_FAILED
} op_update_result;

/* update-check.toml: when the last check started, its outcome, and the
 * latest tag it read (empty unless the outcome is AVAILABLE). */
typedef struct op_update_record {
    int64_t last_check;              /* Unix seconds; 0 for never */
    op_update_result result;
    char latest[OP_UPDATE_TAG_CAP];  /* "vX.Y.Z" or "" */
} op_update_record;

/* The chip's state with the tag it names (the running version for
 * UP_TO_DATE, the latest for AVAILABLE, else ""). */
typedef struct op_update_view {
    op_update_state state;
    char tag[OP_UPDATE_TAG_CAP];
} op_update_view;

/** @brief Parse a release tag `vX.Y.Z` (decimal, no sign, no suffix), ignoring trailing whitespace when @p trim is true.
 *
 * Each number fits in an int; a longer digit run is refused.
 * @param s The text; NULL is refused.
 * @param trim true to drop trailing spaces, tabs, CR and LF first (a
 *        response body), false to require the text to end at the tag.
 * @param out Receives major, minor, patch on success.
 * @return true when @p s is a release tag. */
bool op_update_parse_tag(const char* s, bool trim, int out[3]);

/** @brief Compare two parsed tags by major, minor, then patch.
 *
 * @param a The first tag.
 * @param b The second tag.
 * @return Negative, zero or positive as @p a is older, equal or newer. */
int op_update_cmp(const int a[3], const int b[3]);

/** @brief Report whether a build may show the chip and make requests: a distributed build whose version is a release tag.
 *
 * A dev build's `git describe` form (`v0.4.1-2286-g8aed4e`), a tester
 * package's `<sha>-test` and a `-dirty` version all fail.
 * @param distributed openpete_build_distributed().
 * @param version openpete_build_version().
 * @return true when the gate holds. */
bool op_update_build_gate(bool distributed, const char* version);

/** @brief Parse an interval name ("launch", "daily", "weekly").
 *
 * @param s The name.
 * @param out Receives the interval.
 * @return true for a known name. */
bool op_update_interval_parse(const char* s, op_update_interval* out);

/** @brief Report whether an automatic check is due: every launch, or the interval elapsed since the last check, or a last check stamped in the future.
 *
 * @param iv The interval.
 * @param last_check The record's last_check (0 for never).
 * @param now Unix seconds.
 * @return true when a check is due. */
bool op_update_due(op_update_interval iv, int64_t last_check, int64_t now);

/** @brief Write a record as update-check.toml text.
 *
 * @param r The record.
 * @param out Receives the text, NUL-terminated.
 * @param cap Capacity of @p out.
 * @return The text's length, or -1 when it does not fit. */
int op_update_record_format(const op_update_record* r, char* out, size_t cap);

/** @brief Read update-check.toml text into a record; unknown keys are skipped, and a malformed or missing value leaves the record as never checked.
 *
 * A result of `available` without a valid `latest` tag is NONE.
 * @param text The file's text, NUL-terminated; NULL reads as empty.
 * @param r Receives the record. */
void op_update_record_parse(const char* text, op_update_record* r);

/** @brief Load the record from a file; a missing or unreadable file is never checked.
 *
 * @param path The file.
 * @param r Receives the record. */
void op_update_record_load(const char* path, op_update_record* r);

/** @brief Replace the record's file atomically.
 *
 * @param path The file.
 * @param r The record.
 * @return 0 on success, -1 on failure. */
int op_update_record_store(const char* path, const op_update_record* r);

/** @brief The chip's state at launcher start from the stored record and the running version.
 *
 * A stored update the running build has reached (its latest not newer than
 * @p running) shows as idle.
 * @param r The loaded record.
 * @param running The running release tag (the build gate held).
 * @return The view. */
op_update_view op_update_initial(const op_update_record* r, const char* running);

/** @brief The chip's state when a check starts.
 *
 * An automatic check leaves a known update showing; every other check
 * shows Checking.
 * @param cur The current view.
 * @param automatic true for an automatic check, false for a click.
 * @return The view while the check runs. */
op_update_view op_update_on_start(op_update_view cur, bool automatic);

/** @brief Fold a finished check into the view and the record.
 *
 * A tag newer than @p running shows Available, keeping a stored newer tag
 * over an older one; an older or equal tag shows Up to date and a failure
 * Failed, except that a known update (@p before Available) stays showing
 * through both. The record's last_check becomes @p started.
 * @param before The view when the check started (before op_update_on_start).
 * @param body The response body, or NULL for a failed request.
 * @param running The running release tag.
 * @param started Unix seconds when the check started.
 * @param r The record, updated.
 * @return The view after the check. */
op_update_view op_update_fold(op_update_view before, const char* body, const char* running, int64_t started,
                              op_update_record* r);

/** @brief The state's name, for logs and the element manifest ("idle", "checking", ...).
 *
 * @param s The state.
 * @return A static string. */
const char* op_update_state_name(op_update_state s);

#ifdef __cplusplus
}
#endif

#endif /* OPENPETE_UPDATE_CHECK_H */
