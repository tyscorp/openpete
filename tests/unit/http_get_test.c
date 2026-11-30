/* http_get_test.c - the Linux HTTP client (op_http_get over the host's
 * libcurl) against a loopback server this test forks: a tag body, an HTML
 * body, a 404, a stalled response past the timeout, a body over the cap, a
 * preset abort, a missing libcurl, and the URL admission rules (plain HTTP
 * only to exactly 127.0.0.1 and only when allowed). Skips (exit 77) when the
 * host has no libcurl; refuses success when no request reached the server.
 * Against the stand-in libcurl (fake_curl.c) at 7.22, 7.81 and 7.85 it
 * checks the abort hook and the protocol restriction each version accepts:
 * the progress function and the bitmask on Steam's scout runtime (7.22),
 * the xferinfo function from 7.32, the string options from 7.85. */
#include "openpete_http_get.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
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

/** @brief Answer one request on an accepted connection according to its path.
 *
 * @param fd The connection. */
static void serve_one(int fd) {
    char req[1024];
    const ssize_t n = recv(fd, req, sizeof req - 1, 0);
    req[n > 0 ? n : 0] = '\0';
    char big[1200];
    memset(big, 'x', sizeof big - 1);
    big[sizeof big - 1] = '\0';
    const char* status = "200 OK";
    const char* body = "v0.0.2\n";
    if (strstr(req, "GET /html ")) body = "<!doctype html><html></html>";
    else if (strstr(req, "GET /missing ")) status = "404 Not Found", body = "not found";
    else if (strstr(req, "GET /big ")) body = big;
    else if (strstr(req, "GET /slow ")) sleep(3);
    char head[256];
    const int hn = snprintf(head, sizeof head, "HTTP/1.1 %s\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n",
                            status, strlen(body));
    (void)!write(fd, head, (size_t)hn);
    (void)!write(fd, body, strlen(body));
}

/** @brief Fork a loopback server answering requests until killed.
 *
 * @param port Receives the bound port.
 * @return The server's pid, or -1. */
static pid_t start_server(int* port) {
    const int s = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t len = sizeof a;
    if (s < 0 || bind(s, (struct sockaddr*)&a, sizeof a) != 0 || listen(s, 8) != 0 ||
        getsockname(s, (struct sockaddr*)&a, &len) != 0)
        return -1;
    *port = ntohs(a.sin_port);
    const pid_t pid = fork();
    if (pid != 0) {
        close(s);
        return pid;
    }
    signal(SIGPIPE, SIG_IGN);
    for (;;) {
        const int fd = accept(s, NULL, NULL);
        if (fd < 0) continue;
        serve_one(fd);
        close(fd);
    }
}

/** @brief An abort callback that always asks the transfer to stop.
 *
 * @param ud Unused.
 * @return true. */
static bool always_abort(void* ud) {
    (void)ud;
    return true;
}

/** @brief Run one request against the loopback server.
 *
 * @param port The server's port.
 * @param path The path.
 * @param timeout_ms The total timeout.
 * @param aborted The abort callback, or NULL.
 * @param resp Receives the response.
 * @return op_http_get's result. */
static int get(int port, const char* path, int timeout_ms, bool (*aborted)(void*), op_http_response* resp) {
    char url[128];
    snprintf(url, sizeof url, "http://127.0.0.1:%d%s", port, path);
    const op_http_request req = {url, "openpete/test", 1000, timeout_ms, 3, true, aborted, NULL, NULL};
    return op_http_get(&req, resp);
}

/** @brief URL admission: plain HTTP only to 127.0.0.1 and only when allowed. */
static void test_admission(void) {
    op_http_response r;
    const char* refused[] = {"http://example.com/", "http://127.0.0.10/", "http://127.0.0.1.example.com/",
                             "ftp://127.0.0.1/", "file:///etc/passwd"};
    for (size_t i = 0; i < sizeof refused / sizeof refused[0]; ++i) {
        const op_http_request req = {refused[i], "t", 500, 500, 0, true, NULL, NULL, NULL};
        char what[96];
        snprintf(what, sizeof what, "%s refused", refused[i]);
        check(op_http_get(&req, &r) == -1 && strstr(r.error, "refused"), what);
    }
    const op_http_request no_loop = {"http://127.0.0.1:1/", "t", 500, 500, 0, false, NULL, NULL, NULL};
    check(op_http_get(&no_loop, &r) == -1 && strstr(r.error, "refused"), "loopback refused unless allowed");
    const op_http_request missing = {"https://127.0.0.1:1/", "t", 500, 500, 0, false, NULL, NULL, "libdoesnotexist.so.9"};
    check(op_http_get(&missing, &r) == -1 && strstr(r.error, "libcurl not found"), "missing libcurl fails");
}

/** @brief Every response class against the loopback server.
 *
 * @param port The server's port. */
static void test_server(int port) {
    op_http_response r;
    check(get(port, "/tag", 2000, NULL, &r) == 0 && r.status == 200 && strcmp(r.body, "v0.0.2\n") == 0, "tag body");
    printf("http_get_test: backend %s\n", r.backend);
    check(get(port, "/html", 2000, NULL, &r) == 0 && r.status == 200 && r.body[0] == '<', "HTML body arrives");
    check(get(port, "/missing", 2000, NULL, &r) == 0 && r.status == 404, "404 status arrives");
    check(get(port, "/big", 2000, NULL, &r) == -1 && strstr(r.error, "cap"), "body over the cap fails");
    char url[128];
    snprintf(url, sizeof url, "http://127.0.0.1:%d/tag", port);
    const op_http_request gnutls = {url, "t", 1000, 2000, 3, true, NULL, NULL, "libcurl-gnutls.so.4"};
    if (op_http_get(&gnutls, &r) == 0 || !strstr(r.error, "libcurl not found")) {
        check(r.status == 200 && strcmp(r.body, "v0.0.2\n") == 0, "tag body through libcurl-gnutls");
        printf("http_get_test: backend %s\n", r.backend);
    }
    check(get(port, "/tag", 2000, always_abort, &r) == -1, "preset abort fails");
    /* Last: the single-threaded server sleeps through this request. */
    check(get(port, "/slow", 1000, NULL, &r) == -1 && r.status == 0, "stalled response times out");
}

/** @brief The option spellings op_http_get picks by libcurl version, read back from the stand-in libcurl. */
static void test_versions(void) {
#ifdef FAKE_CURL_PATH
    static const struct { const char* ver; const char* want; } k[] = {
        {"071600", "progress mask"}, {"075100", "xferinfo mask"}, {"075500", "xferinfo str"}};
    for (size_t i = 0; i < sizeof k / sizeof k[0]; ++i) {
        setenv("FAKE_CURL_VERSION", k[i].ver, 1);
        op_http_response r;
        const op_http_request req = {"https://127.0.0.1:1/x", "t", 500, 500, 0, false, NULL, NULL, FAKE_CURL_PATH};
        const int rc = op_http_get(&req, &r);
        char what[512];
        snprintf(what, sizeof what, "libcurl %s: body '%s' (%s), want '%s'", k[i].ver, r.body, r.error, k[i].want);
        check(rc == 0 && r.status == 200 && strcmp(r.body, k[i].want) == 0, what);
        const op_http_request stop = {"https://127.0.0.1:1/x", "t", 500, 500, 0, false, always_abort, NULL, FAKE_CURL_PATH};
        snprintf(what, sizeof what, "libcurl %s: the abort hook stops the transfer", k[i].ver);
        check(op_http_get(&stop, &r) == -1, what);
    }
    unsetenv("FAKE_CURL_VERSION");
#endif
}

/** @brief Run every case.
 *
 * @return 0 when every case passed, 77 without a host libcurl. */
int main(void) {
    op_http_response probe;
    const op_http_request any = {"https://127.0.0.1:1/", "t", 200, 200, 0, false, NULL, NULL, NULL};
    (void)op_http_get(&any, &probe);
    if (strstr(probe.error, "libcurl not found")) {
        printf("http_get_test: SKIP, %s\n", probe.error);
        return 77;
    }
    test_admission();
    test_versions();
    int port = 0;
    const pid_t srv = start_server(&port);
    check(srv > 0, "server started");
    if (srv > 0) {
        test_server(port);
        kill(srv, SIGKILL);
        waitpid(srv, NULL, 0);
    }
    printf("http_get_test: %d cases, %d failed\n", g_cases, g_fail);
    return (g_fail == 0 && g_cases > 0) ? 0 : 1;
}
