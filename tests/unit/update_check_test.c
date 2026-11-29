/* update_check_test.c - the launcher update check's pure functions
 * (openpete_update_check.h): tag parse and compare, the build gate, the due
 * test, the update-check.toml record, and every transition of the chip's
 * state machine. Exits non-zero on the first failed case and refuses success
 * when no case ran. */
#include "openpete_update_check.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int g_cases, g_fail;

/** @brief Record one case, printing it when it fails.
 *
 * @param ok The case's verdict.
 * @param what The case's description. */
static void check(bool ok, const char* what) {
    ++g_cases;
    if (!ok) {
        ++g_fail;
        fprintf(stderr, "FAIL: %s\n", what);
    }
}

/** @brief Tag parsing: accepted forms, refused forms, and the trim flag. */
static void test_parse(void) {
    int t[3];
    check(op_update_parse_tag("v0.4.3", false, t) && t[0] == 0 && t[1] == 4 && t[2] == 3, "v0.4.3 parses");
    check(op_update_parse_tag("v10.20.300", false, t) && t[2] == 300, "multi-digit parses");
    check(op_update_parse_tag("v0.5.0\n", true, t), "trailing newline trimmed for a body");
    check(op_update_parse_tag("v0.5.0 \r\n", true, t), "trailing CRLF and space trimmed");
    check(!op_update_parse_tag("v0.5.0\n", false, t), "trailing newline refused untrimmed");
    const char* bad[] = {"", "0.5.0", "v1.2", "v1.2.3.4", "v1.2.3-dirty", "v0.4.1-2286-g8aed4e", "abc123-test",
                         "fa44b463d-test", "<!doctype html>", "v1.2.3x", "v-1.2.3", "v1..3", "V1.2.3",
                         "v1234567890.0.0", " v1.2.3"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        char what[96];
        snprintf(what, sizeof what, "'%s' refused", bad[i]);
        check(!op_update_parse_tag(bad[i], true, t), what);
    }
    check(!op_update_parse_tag(NULL, true, t), "NULL refused");
}

/** @brief Tag comparison by component. */
static void test_cmp(void) {
    const int a[3] = {0, 4, 3}, b[3] = {0, 5, 0}, c[3] = {0, 4, 10}, d[3] = {1, 0, 0};
    check(op_update_cmp(a, b) < 0, "0.4.3 < 0.5.0");
    check(op_update_cmp(c, a) > 0, "0.4.10 > 0.4.3 numerically");
    check(op_update_cmp(d, b) > 0, "1.0.0 > 0.5.0");
    check(op_update_cmp(a, a) == 0, "equal");
}

/** @brief The build gate: distributed and a release tag. */
static void test_gate(void) {
    check(op_update_build_gate(true, "v0.4.3"), "distributed release passes");
    check(!op_update_build_gate(false, "v0.4.3"), "undistributed release hidden");
    check(!op_update_build_gate(true, "abc123-test"), "tester package hidden");
    check(!op_update_build_gate(true, "v0.4.1-2286-g8aed4e"), "describe form hidden");
    check(!op_update_build_gate(true, "v0.5.0-dirty"), "dirty hidden");
    check(!op_update_build_gate(true, "unknown"), "unknown hidden");
}

/** @brief Interval names and the due test, a future stamp included. */
static void test_due(void) {
    op_update_interval iv;
    check(op_update_interval_parse("launch", &iv) && iv == OP_UPDATE_EVERY_LAUNCH, "launch parses");
    check(op_update_interval_parse("daily", &iv) && iv == OP_UPDATE_DAILY, "daily parses");
    check(op_update_interval_parse("weekly", &iv) && iv == OP_UPDATE_WEEKLY, "weekly parses");
    check(!op_update_interval_parse("hourly", &iv) && !op_update_interval_parse(NULL, &iv), "unknown refused");
    const int64_t now = 1800000000;
    check(op_update_due(OP_UPDATE_EVERY_LAUNCH, now - 1, now), "launch always due");
    check(op_update_due(OP_UPDATE_DAILY, 0, now), "never checked is due");
    check(!op_update_due(OP_UPDATE_DAILY, now - 86399, now), "daily not due before a day");
    check(op_update_due(OP_UPDATE_DAILY, now - 86400, now), "daily due at a day");
    check(!op_update_due(OP_UPDATE_WEEKLY, now - 86400 * 6, now), "weekly not due at six days");
    check(op_update_due(OP_UPDATE_WEEKLY, now - 604800, now), "weekly due at a week");
    check(op_update_due(OP_UPDATE_WEEKLY, now + 10, now), "future stamp is due");
}

/** @brief The record's text form: round trip, malformed input, and the available-without-tag rule. */
static void test_record(void) {
    op_update_record r = {1800000000, OP_UPDATE_RESULT_AVAILABLE, "v0.5.0"}, back;
    char text[256];
    check(op_update_record_format(&r, text, sizeof text) > 0, "format fits");
    op_update_record_parse(text, &back);
    check(back.last_check == r.last_check && back.result == r.result && strcmp(back.latest, "v0.5.0") == 0,
          "round trip");
    check(op_update_record_format(&r, text, 8) == -1, "format refuses a short buffer");
    op_update_record_parse("garbage\nresult = \"bogus\"\nlast_check = x\n", &back);
    check(back.result == OP_UPDATE_RESULT_NONE && back.last_check == 0, "malformed reads as never checked");
    op_update_record_parse("result = \"available\"\nlatest = \"<html>\"\n", &back);
    check(back.result == OP_UPDATE_RESULT_NONE && back.latest[0] == '\0', "available without a tag is none");
    op_update_record_parse("result = \"failed\"\r\nlast_check = 5\r\n", &back);
    check(back.result == OP_UPDATE_RESULT_FAILED && back.last_check == 5, "CRLF lines read");
    op_update_record_parse(NULL, &back);
    check(back.result == OP_UPDATE_RESULT_NONE, "NULL text reads as never checked");

    char path[] = "/tmp/update_check_test.XXXXXX";
    const int fd = mkstemp(path);
    check(fd >= 0, "temp file");
    if (fd < 0) return;
    close(fd);
    check(op_update_record_store(path, &r) == 0, "store");
    op_update_record_load(path, &back);
    check(back.result == OP_UPDATE_RESULT_AVAILABLE && strcmp(back.latest, "v0.5.0") == 0, "load after store");
    unlink(path);
    op_update_record_load(path, &back);
    check(back.result == OP_UPDATE_RESULT_NONE, "missing file reads as never checked");
}

/** @brief The start state from each stored result, a reached update included. */
static void test_initial(void) {
    op_update_record r = {1, OP_UPDATE_RESULT_AVAILABLE, "v0.5.0"};
    op_update_view v = op_update_initial(&r, "v0.4.3");
    check(v.state == OP_UPDATE_AVAILABLE && strcmp(v.tag, "v0.5.0") == 0, "stored update shows");
    v = op_update_initial(&r, "v0.5.0");
    check(v.state == OP_UPDATE_IDLE, "stored update reached by the running build is idle");
    v = op_update_initial(&r, "v0.6.0");
    check(v.state == OP_UPDATE_IDLE, "stored update passed by the running build is idle");
    r.result = OP_UPDATE_RESULT_UP_TO_DATE;
    v = op_update_initial(&r, "v0.4.3");
    check(v.state == OP_UPDATE_UP_TO_DATE && strcmp(v.tag, "v0.4.3") == 0, "up to date names the running tag");
    r.result = OP_UPDATE_RESULT_FAILED;
    check(op_update_initial(&r, "v0.4.3").state == OP_UPDATE_FAILED, "failed");
    r.result = OP_UPDATE_RESULT_NONE;
    check(op_update_initial(&r, "v0.4.3").state == OP_UPDATE_IDLE, "none is idle");
}

/** @brief Check start and result folding from every state that offers a check, and the Available rule. */
static void test_fold(void) {
    const char* run = "v0.4.3";
    op_update_record r;
    memset(&r, 0, sizeof r);
    op_update_view idle = {OP_UPDATE_IDLE, ""};
    op_update_view avail = {OP_UPDATE_AVAILABLE, "v0.5.0"};

    check(op_update_on_start(idle, false).state == OP_UPDATE_CHECKING, "click shows checking");
    check(op_update_on_start(idle, true).state == OP_UPDATE_CHECKING, "auto from idle shows checking");
    check(op_update_on_start(avail, true).state == OP_UPDATE_AVAILABLE, "auto keeps a known update");

    op_update_view v = op_update_fold(idle, "v0.5.0\n", run, 100, &r);
    check(v.state == OP_UPDATE_AVAILABLE && strcmp(v.tag, "v0.5.0") == 0, "newer tag shows available");
    check(r.result == OP_UPDATE_RESULT_AVAILABLE && strcmp(r.latest, "v0.5.0") == 0 && r.last_check == 100,
          "record holds the update");
    v = op_update_fold(idle, "v0.4.3\n", run, 200, &r);
    check(v.state == OP_UPDATE_UP_TO_DATE && strcmp(v.tag, run) == 0, "equal tag is up to date");
    check(r.result == OP_UPDATE_RESULT_UP_TO_DATE && r.latest[0] == '\0' && r.last_check == 200, "record up to date");
    v = op_update_fold(idle, "v0.4.0", run, 300, &r);
    check(v.state == OP_UPDATE_UP_TO_DATE, "older tag is up to date");
    v = op_update_fold(idle, NULL, run, 400, &r);
    check(v.state == OP_UPDATE_FAILED && r.result == OP_UPDATE_RESULT_FAILED && r.last_check == 400, "failure");
    v = op_update_fold(idle, "<!doctype html>", run, 500, &r);
    check(v.state == OP_UPDATE_FAILED, "HTML body fails");
    v = op_update_fold(idle, "", run, 500, &r);
    check(v.state == OP_UPDATE_FAILED, "empty body fails");
    v = op_update_fold(idle, "v1.2", run, 500, &r);
    check(v.state == OP_UPDATE_FAILED, "short tag fails");
    v = op_update_fold(idle, "v0.5.0 trailing", run, 500, &r);
    check(v.state == OP_UPDATE_FAILED, "trailing garbage fails");

    v = op_update_fold(avail, NULL, run, 600, &r);
    check(v.state == OP_UPDATE_AVAILABLE && strcmp(v.tag, "v0.5.0") == 0, "failure keeps a known update");
    check(r.result == OP_UPDATE_RESULT_AVAILABLE && strcmp(r.latest, "v0.5.0") == 0 && r.last_check == 600,
          "record keeps the known update");
    v = op_update_fold(avail, "v0.4.3", run, 700, &r);
    check(v.state == OP_UPDATE_AVAILABLE && strcmp(v.tag, "v0.5.0") == 0, "older answer keeps a known update");
    v = op_update_fold(avail, "v0.6.0\n", run, 800, &r);
    check(v.state == OP_UPDATE_AVAILABLE && strcmp(v.tag, "v0.6.0") == 0, "newer answer replaces the update");
    check(strcmp(r.latest, "v0.6.0") == 0, "record takes the newer update");
    check(strcmp(op_update_state_name(OP_UPDATE_UP_TO_DATE), "uptodate") == 0, "state name");
}

/** @brief Run every case.
 *
 * @return 0 when every case passed and at least one ran. */
int main(void) {
    test_parse();
    test_cmp();
    test_gate();
    test_due();
    test_record();
    test_initial();
    test_fold();
    printf("update_check_test: %d cases, %d failed\n", g_cases, g_fail);
    return (g_fail == 0 && g_cases > 0) ? 0 : 1;
}
