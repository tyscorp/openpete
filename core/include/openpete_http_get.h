/* openpete_http_get.h - one blocking HTTPS GET for a small text resource:
 * WinHTTP on Windows, the host's libcurl loaded at run time on Linux (so a
 * machine without it fails the request instead of failing to start), no
 * backend elsewhere. Called from a worker thread, one request at a time. */
#ifndef OPENPETE_HTTP_GET_H
#define OPENPETE_HTTP_GET_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The largest body a request keeps; a longer body fails the request. */
#define OP_HTTP_BODY_CAP 256

typedef struct op_http_request {
    const char* url;           /* https://host/path, or http://127.0.0.1... with allow_loopback_http */
    const char* user_agent;    /* the User-Agent header */
    int connect_timeout_ms;    /* connection and TLS handshake bound */
    int total_timeout_ms;      /* whole-request bound (libcurl); per-phase bound (WinHTTP) */
    int max_redirects;         /* HTTPS-to-HTTPS redirects followed; none in loopback mode */
    bool allow_loopback_http;  /* admit http:// when the host is exactly 127.0.0.1 */
    bool (*aborted)(void* ud); /* true stops the transfer at its next progress callback or phase; NULL for none */
    void* abort_ud;            /* aborted's argument */
    const char* sonames;       /* libcurl sonames to try, ':'-separated; NULL for the built-in list */
} op_http_request;

typedef struct op_http_response {
    long status;                     /* HTTP status, 0 when none arrived */
    char body[OP_HTTP_BODY_CAP + 1]; /* the body, NUL-terminated */
    size_t body_len;
    char error[128];                 /* why the request failed, for the log */
    char backend[160];               /* the backend that ran: library path and version, or "winhttp" */
} op_http_response;

/** @brief Report whether this build has an HTTP backend.
 *
 * @return true on Windows and Linux. */
bool op_http_available(void);

/** @brief Run one GET and keep its status and body.
 *
 * Only HTTPS is admitted, on the first request and every redirect, unless
 * @p req allows plain HTTP to 127.0.0.1 (then no redirect is followed). A
 * body longer than OP_HTTP_BODY_CAP, an aborted transfer, a timeout, a TLS
 * failure, a missing libcurl or a refused option fails the request. A
 * completed request with any status succeeds; the caller checks the status.
 * @param req The request.
 * @param resp Receives the status, body, error and backend.
 * @return 0 when a response arrived, -1 on failure. */
int op_http_get(const op_http_request* req, op_http_response* resp);

#ifdef __cplusplus
}
#endif

#endif /* OPENPETE_HTTP_GET_H */
