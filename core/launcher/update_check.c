/* update_check.c - the launcher's update check as pure functions: tag parse
 * and compare, the build gate, the update-check.toml record and the chip's
 * state machine (openpete_update_check.h). */
#include "openpete_update_check.h"

#include "openpete_atomic_file.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* A tag number's longest digit run: nine digits always fit an int. */
#define TAG_DIGITS_MAX 9

/** @brief Parse one run of decimal digits into a number.
 *
 * @param p The text cursor, advanced past the digits.
 * @param out Receives the number.
 * @return true when one to nine digits were read. */
static bool parse_num(const char** p, int* out) {
    int n = 0, v = 0;
    while (**p >= '0' && **p <= '9') {
        if (++n > TAG_DIGITS_MAX) return false;
        v = v * 10 + (**p - '0');
        ++*p;
    }
    *out = v;
    return n > 0;
}

/** @brief Report whether a character is trailing whitespace a response body may carry.
 *
 * @param c The character.
 * @return true for space, tab, CR or LF. */
static bool is_trail_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

bool op_update_parse_tag(const char* s, bool trim, int out[3]) {
    if (!s || *s != 'v') return false;
    const char* p = s + 1;
    for (int i = 0; i < 3; ++i) {
        if (!parse_num(&p, &out[i])) return false;
        if (i < 2 && *p++ != '.') return false;
    }
    if (trim)
        while (is_trail_space(*p)) ++p;
    return *p == '\0';
}

int op_update_cmp(const int a[3], const int b[3]) {
    for (int i = 0; i < 3; ++i)
        if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    return 0;
}

bool op_update_build_gate(bool distributed, const char* version) {
    int v[3];
    return distributed && op_update_parse_tag(version, false, v);
}

bool op_update_interval_parse(const char* s, op_update_interval* out) {
    static const struct { const char* name; op_update_interval iv; } k[] = {
        {"launch", OP_UPDATE_EVERY_LAUNCH}, {"daily", OP_UPDATE_DAILY}, {"weekly", OP_UPDATE_WEEKLY}};
    for (size_t i = 0; s && i < sizeof k / sizeof k[0]; ++i)
        if (strcmp(s, k[i].name) == 0) {
            *out = k[i].iv;
            return true;
        }
    return false;
}

bool op_update_due(op_update_interval iv, int64_t last_check, int64_t now) {
    if (iv == OP_UPDATE_EVERY_LAUNCH || last_check <= 0 || last_check > now) return true;
    const int64_t period = iv == OP_UPDATE_WEEKLY ? 604800 : 86400;
    return now - last_check >= period;
}

/** @brief The record file's spelling of a result.
 *
 * @param r The result.
 * @return A static string. */
static const char* result_name(op_update_result r) {
    switch (r) {
        case OP_UPDATE_RESULT_UP_TO_DATE: return "up_to_date";
        case OP_UPDATE_RESULT_AVAILABLE: return "available";
        case OP_UPDATE_RESULT_FAILED: return "failed";
        default: return "none";
    }
}

int op_update_record_format(const op_update_record* r, char* out, size_t cap) {
    const int n = snprintf(out, cap, "last_check = %lld\nresult = \"%s\"\nlatest = \"%s\"\n",
                           (long long)r->last_check, result_name(r->result), r->latest);
    return (n < 0 || (size_t)n >= cap) ? -1 : n;
}

/** @brief Copy a quoted TOML string value (no escapes) into a buffer.
 *
 * @param v The text after `=`, leading spaces skipped by the caller.
 * @param out Receives the value.
 * @param cap Capacity of @p out.
 * @return true when the value was a complete quoted string that fit. */
static bool quoted(const char* v, char* out, size_t cap) {
    if (*v != '"') return false;
    const char* end = strchr(v + 1, '"');
    if (!end || (size_t)(end - v - 1) >= cap) return false;
    memcpy(out, v + 1, (size_t)(end - v - 1));
    out[end - v - 1] = '\0';
    return true;
}

/** @brief Apply one `key = value` line to a record; other lines are ignored.
 *
 * @param line The line, NUL-terminated, without its newline.
 * @param r The record. */
static void parse_line(const char* line, op_update_record* r) {
    char key[16], val[OP_UPDATE_TAG_CAP];
    const char* eq = strchr(line, '=');
    if (!eq || (size_t)(eq - line) >= sizeof key) return;
    size_t k = (size_t)(eq - line);
    while (k > 0 && line[k - 1] == ' ') --k;
    memcpy(key, line, k);
    key[k] = '\0';
    const char* v = eq + 1;
    while (*v == ' ') ++v;
    if (strcmp(key, "last_check") == 0) {
        char* e = NULL;
        const long long t = strtoll(v, &e, 10);
        if (e != v && t > 0) r->last_check = (int64_t)t;
    } else if (strcmp(key, "result") == 0 && quoted(v, val, sizeof val)) {
        for (int i = OP_UPDATE_RESULT_NONE; i <= OP_UPDATE_RESULT_FAILED; ++i)
            if (strcmp(val, result_name((op_update_result)i)) == 0) r->result = (op_update_result)i;
    } else if (strcmp(key, "latest") == 0 && quoted(v, val, sizeof val)) {
        memcpy(r->latest, val, sizeof r->latest);
    }
}

void op_update_record_parse(const char* text, op_update_record* r) {
    memset(r, 0, sizeof *r);
    char line[128];
    for (const char* p = text ? text : ""; *p;) {
        const char* nl = strchr(p, '\n');
        const size_t n = nl ? (size_t)(nl - p) : strlen(p);
        if (n < sizeof line) {
            memcpy(line, p, n);
            line[n] = '\0';
            if (n > 0 && line[n - 1] == '\r') line[n - 1] = '\0';
            parse_line(line, r);
        }
        p += n + (nl ? 1 : 0);
    }
    int t[3];
    if (r->result == OP_UPDATE_RESULT_AVAILABLE && !op_update_parse_tag(r->latest, false, t))
        r->result = OP_UPDATE_RESULT_NONE;
    if (r->result != OP_UPDATE_RESULT_AVAILABLE) r->latest[0] = '\0';
}

void op_update_record_load(const char* path, op_update_record* r) {
    char text[512];
    size_t n = 0;
    FILE* f = path ? fopen(path, "rb") : NULL;
    if (f) {
        n = fread(text, 1, sizeof text - 1, f);
        fclose(f);
    }
    text[n] = '\0';
    op_update_record_parse(text, r);
}

int op_update_record_store(const char* path, const op_update_record* r) {
    char text[256];
    const int n = op_update_record_format(r, text, sizeof text);
    if (n < 0) return -1;
    return op_atomic_write_file(path, text, (size_t)n) == 0 ? 0 : -1;
}

/** @brief A view with a state and a tag copied in.
 *
 * @param s The state.
 * @param tag The tag, or NULL for none.
 * @return The view. */
static op_update_view view_of(op_update_state s, const char* tag) {
    op_update_view v;
    v.state = s;
    snprintf(v.tag, sizeof v.tag, "%s", tag ? tag : "");
    return v;
}

/** @brief Report whether tag @p a parses and is newer than tag @p b.
 *
 * @param a The candidate (trailing whitespace allowed when @p trim).
 * @param trim true when @p a is a response body.
 * @param b A release tag.
 * @return true when @p a is newer. */
static bool newer(const char* a, bool trim, const char* b) {
    int ta[3], tb[3];
    return op_update_parse_tag(a, trim, ta) && op_update_parse_tag(b, false, tb) && op_update_cmp(ta, tb) > 0;
}

op_update_view op_update_initial(const op_update_record* r, const char* running) {
    switch (r->result) {
        case OP_UPDATE_RESULT_AVAILABLE:
            return newer(r->latest, false, running) ? view_of(OP_UPDATE_AVAILABLE, r->latest)
                                                    : view_of(OP_UPDATE_IDLE, NULL);
        case OP_UPDATE_RESULT_UP_TO_DATE: return view_of(OP_UPDATE_UP_TO_DATE, running);
        case OP_UPDATE_RESULT_FAILED: return view_of(OP_UPDATE_FAILED, NULL);
        default: return view_of(OP_UPDATE_IDLE, NULL);
    }
}

op_update_view op_update_on_start(op_update_view cur, bool automatic) {
    if (automatic && cur.state == OP_UPDATE_AVAILABLE) return cur;
    return view_of(OP_UPDATE_CHECKING, NULL);
}

/** @brief Copy a response body's tag without its trailing whitespace.
 *
 * @param body A body that parsed as a tag.
 * @param out Receives the tag. */
static void body_tag(const char* body, char out[OP_UPDATE_TAG_CAP]) {
    size_t n = strlen(body);
    while (n > 0 && is_trail_space(body[n - 1])) --n;
    if (n >= OP_UPDATE_TAG_CAP) n = OP_UPDATE_TAG_CAP - 1;
    memcpy(out, body, n);
    out[n] = '\0';
}

op_update_view op_update_fold(op_update_view before, const char* body, const char* running, int64_t started,
                              op_update_record* r) {
    int t[3];
    const bool ok = body && op_update_parse_tag(body, true, t);
    char tag[OP_UPDATE_TAG_CAP] = "";
    if (ok) body_tag(body, tag);
    r->last_check = started;
    op_update_view v;
    if (before.state == OP_UPDATE_AVAILABLE && !(ok && newer(tag, false, before.tag)))
        v = before;
    else if (ok && newer(tag, false, running))
        v = view_of(OP_UPDATE_AVAILABLE, tag);
    else if (ok)
        v = view_of(OP_UPDATE_UP_TO_DATE, running);
    else
        v = view_of(OP_UPDATE_FAILED, NULL);
    r->result = v.state == OP_UPDATE_AVAILABLE   ? OP_UPDATE_RESULT_AVAILABLE
                : v.state == OP_UPDATE_UP_TO_DATE ? OP_UPDATE_RESULT_UP_TO_DATE
                                                  : OP_UPDATE_RESULT_FAILED;
    snprintf(r->latest, sizeof r->latest, "%s", v.state == OP_UPDATE_AVAILABLE ? v.tag : "");
    return v;
}

const char* op_update_state_name(op_update_state s) {
    static const char* const names[] = {"hidden", "idle", "checking", "failed", "uptodate", "available"};
    return (unsigned)s < sizeof names / sizeof names[0] ? names[s] : "hidden";
}
