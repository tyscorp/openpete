/* http_get.c - one blocking HTTPS GET for a small text resource
 * (openpete_http_get.h). Windows: WinHTTP with the system proxy settings and
 * certificate store. Linux: the host's libcurl, loaded with dlopen at each
 * request (libcurl.so.4, then libcurl-gnutls.so.4, which Debian and Ubuntu
 * desktops often carry alone; the same curl_easy ABI), its option values
 * vendored below since the release container has no curl headers. Every
 * option used exists from libcurl 7.22 (Steam's scout runtime, which a
 * launch from Steam may put first on the library path); the abort hook and
 * the protocol restriction pick their spelling by curl_version_info. Other
 * platforms have no backend. One request at a time: libcurl's implicit
 * global init in curl_easy_init is not thread-safe. */
#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE /* dladdr */
#endif

#include "openpete_http_get.h"

#include <stdio.h>
#include <string.h>

/** @brief Report whether a URL's scheme and host are admitted: HTTPS, or plain HTTP to exactly 127.0.0.1 when the request allows it.
 *
 * @param req The request.
 * @param loopback Receives true for an admitted plain-HTTP loopback URL.
 * @return true when the URL may be fetched. */
static bool url_admitted(const op_http_request* req, bool* loopback) {
    static const char kLoop[] = "http://127.0.0.1";
    *loopback = false;
    if (!req->url) return false;
    if (strncmp(req->url, "https://", 8) == 0) return true;
    if (!req->allow_loopback_http || strncmp(req->url, kLoop, sizeof kLoop - 1) != 0) return false;
    const char next = req->url[sizeof kLoop - 1];
    *loopback = next == ':' || next == '/' || next == '\0';
    return *loopback;
}

/** @brief Clear a response and record a refusal before any transfer.
 *
 * @param resp The response.
 * @param why The reason.
 * @return -1. */
static int refuse(op_http_response* resp, const char* why) {
    snprintf(resp->error, sizeof resp->error, "%s", why);
    return -1;
}

/** @brief Append received bytes to the response body, failing past the cap.
 *
 * @param resp The response.
 * @param p The bytes.
 * @param n Their count.
 * @return true when they fit. */
static bool body_append(op_http_response* resp, const char* p, size_t n) {
    if (n > OP_HTTP_BODY_CAP - resp->body_len) return false;
    memcpy(resp->body + resp->body_len, p, n);
    resp->body_len += n;
    resp->body[resp->body_len] = '\0';
    return true;
}

#if defined(_WIN32)

#include <windows.h>
#include <winhttp.h>

#ifndef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
#define WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY 4
#endif

bool op_http_available(void) { return true; }

/** @brief Record a WinHTTP failure with its step and GetLastError code.
 *
 * @param resp The response.
 * @param step The call that failed.
 * @return -1. */
static int win_fail(op_http_response* resp, const char* step) {
    snprintf(resp->error, sizeof resp->error, "winhttp: %s failed (%lu)", step, (unsigned long)GetLastError());
    return -1;
}

/** @brief Report whether the caller asked the transfer to stop.
 *
 * @param req The request.
 * @param resp Receives the reason when it did.
 * @return true when aborted. */
static bool win_aborted(const op_http_request* req, op_http_response* resp) {
    if (!req->aborted || !req->aborted(req->abort_ud)) return false;
    snprintf(resp->error, sizeof resp->error, "aborted");
    return true;
}

/** @brief Open the session with the system's automatic proxy, or the default proxy before Windows 8.1.
 *
 * @param req The request.
 * @return The session, or NULL. */
static HINTERNET win_session(const op_http_request* req) {
    wchar_t ua[128];
    if (!MultiByteToWideChar(CP_UTF8, 0, req->user_agent ? req->user_agent : "", -1, ua, 128)) ua[0] = 0;
    HINTERNET s = WinHttpOpen(ua, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) s = WinHttpOpen(ua, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    return s;
}

/** @brief Read the response's status and body.
 *
 * @param req The request.
 * @param h The request handle, the response received.
 * @param resp The response.
 * @return 0, or -1 on a read failure, an abort or a body over the cap. */
static int win_read(const op_http_request* req, HINTERNET h, op_http_response* resp) {
    DWORD status = 0, len = sizeof status;
    if (!WinHttpQueryHeaders(h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                             &status, &len, WINHTTP_NO_HEADER_INDEX))
        return win_fail(resp, "WinHttpQueryHeaders");
    resp->status = (long)status;
    char buf[512];
    for (;;) {
        DWORD got = 0;
        if (win_aborted(req, resp)) return -1;
        if (!WinHttpReadData(h, buf, sizeof buf, &got)) return win_fail(resp, "WinHttpReadData");
        if (got == 0) return 0;
        if (!body_append(resp, buf, got)) return refuse(resp, "body over the cap");
    }
}

/** @brief Run the request on an open connection.
 *
 * @param req The request.
 * @param c The connection.
 * @param path The URL's path and query.
 * @param secure true for HTTPS.
 * @param loopback true for plain HTTP to 127.0.0.1 (no redirects).
 * @param resp The response.
 * @return 0 when a response arrived, -1 on failure. */
static int win_request(const op_http_request* req, HINTERNET c, const wchar_t* path, bool secure, bool loopback,
                       op_http_response* resp) {
    HINTERNET h = WinHttpOpenRequest(c, L"GET", path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                     secure ? WINHTTP_FLAG_SECURE : 0);
    if (!h) return win_fail(resp, "WinHttpOpenRequest");
    DWORD redirects = (DWORD)req->max_redirects, off = WINHTTP_DISABLE_REDIRECTS;
    int rc = 0;
    if (loopback ? !WinHttpSetOption(h, WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof off)
                 : !WinHttpSetOption(h, WINHTTP_OPTION_MAX_HTTP_AUTOMATIC_REDIRECTS, &redirects, sizeof redirects))
        rc = win_fail(resp, "WinHttpSetOption");
    else if (win_aborted(req, resp))
        rc = -1;
    else if (!WinHttpSendRequest(h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0))
        rc = win_fail(resp, "WinHttpSendRequest");
    else if (!WinHttpReceiveResponse(h, NULL))
        rc = win_fail(resp, "WinHttpReceiveResponse");
    else
        rc = win_read(req, h, resp);
    WinHttpCloseHandle(h);
    return rc;
}

int op_http_get(const op_http_request* req, op_http_response* resp) {
    memset(resp, 0, sizeof *resp);
    snprintf(resp->backend, sizeof resp->backend, "winhttp");
    bool loopback;
    if (!url_admitted(req, &loopback)) return refuse(resp, "URL refused: not https and not an allowed loopback");
    wchar_t url[512], host[256], path[256];
    if (!MultiByteToWideChar(CP_UTF8, 0, req->url, -1, url, 512)) return refuse(resp, "URL too long");
    URL_COMPONENTS u;
    memset(&u, 0, sizeof u);
    u.dwStructSize = sizeof u;
    u.lpszHostName = host;
    u.dwHostNameLength = 256;
    u.lpszUrlPath = path;
    u.dwUrlPathLength = 256;
    if (!WinHttpCrackUrl(url, 0, 0, &u)) return win_fail(resp, "WinHttpCrackUrl");
    HINTERNET s = win_session(req);
    if (!s) return win_fail(resp, "WinHttpOpen");
    int rc = -1;
    if (!WinHttpSetTimeouts(s, req->connect_timeout_ms, req->connect_timeout_ms, req->total_timeout_ms,
                            req->total_timeout_ms)) {
        rc = win_fail(resp, "WinHttpSetTimeouts");
    } else {
        HINTERNET c = WinHttpConnect(s, host, u.nPort, 0);
        if (!c) {
            rc = win_fail(resp, "WinHttpConnect");
        } else {
            rc = win_request(req, c, path, u.nScheme == INTERNET_SCHEME_HTTPS, loopback, resp);
            WinHttpCloseHandle(c);
        }
    }
    WinHttpCloseHandle(s);
    return rc;
}

#elif defined(__linux__)

#include <dlfcn.h>
#include <stdint.h>
#include <stdlib.h>

/* libcurl's ABI values (curl/curl.h): option ids are a type base plus a
 * number, stable across releases. */
enum {
    kOptLong = 0,
    kOptObject = 10000,
    kOptFunction = 20000,
    kOptWriteData = kOptObject + 1,
    kOptUrl = kOptObject + 2,
    kOptWriteFunction = kOptFunction + 11,
    kOptUserAgent = kOptObject + 18,
    kOptNoProgress = kOptLong + 43,
    kOptFollowLocation = kOptLong + 52,
    kOptXferInfoData = kOptObject + 57,       /* the same slot as CURLOPT_PROGRESSDATA */
    kOptProgressFunction = kOptFunction + 56,
    kOptMaxRedirs = kOptLong + 68,
    kOptNoSignal = kOptLong + 99,
    kOptTimeoutMs = kOptLong + 155,
    kOptConnectTimeoutMs = kOptLong + 156,
    kOptProtocols = kOptLong + 181,
    kOptRedirProtocols = kOptLong + 182,
    kOptXferInfoFunction = kOptFunction + 219,
    kOptProtocolsStr = kOptObject + 318,      /* 7.85.0 */
    kOptRedirProtocolsStr = kOptObject + 319, /* 7.85.0 */
    kInfoResponseCode = 0x200000 + 2,
    kProtoHttp = 1 << 0,
    kProtoHttps = 1 << 1,
    kVersionFirst = 0,
    kVersionProtocolsStr = 0x075500, /* 7.85.0 */
    kVersionXferInfo = 0x072000,     /* 7.32.0 */
    kWriteError = 23,
};

/* The leading fields of curl_version_info_data, present at every age. */
typedef struct {
    int age;
    const char* version;
    unsigned int version_num;
} curl_version_head;

typedef struct {
    void* (*easy_init)(void);
    int (*easy_setopt)(void*, int, ...);
    int (*easy_perform)(void*);
    int (*easy_getinfo)(void*, int, ...);
    void (*easy_cleanup)(void*);
    const char* (*easy_strerror)(int);
    const curl_version_head* (*version_info)(int);
} curl_api;

/* Transfer state the callbacks reach. */
typedef struct {
    op_http_response* resp;
    const op_http_request* req;
    bool overflow;
} curl_ctx;

bool op_http_available(void) { return true; }

/** @brief Resolve every libcurl entry point from an open library.
 *
 * @param h The library.
 * @param api Receives the entry points.
 * @return true when all resolved. */
static bool curl_resolve(void* h, curl_api* api) {
    *(void**)&api->easy_init = dlsym(h, "curl_easy_init");
    *(void**)&api->easy_setopt = dlsym(h, "curl_easy_setopt");
    *(void**)&api->easy_perform = dlsym(h, "curl_easy_perform");
    *(void**)&api->easy_getinfo = dlsym(h, "curl_easy_getinfo");
    *(void**)&api->easy_cleanup = dlsym(h, "curl_easy_cleanup");
    *(void**)&api->easy_strerror = dlsym(h, "curl_easy_strerror");
    *(void**)&api->version_info = dlsym(h, "curl_version_info");
    return api->easy_init && api->easy_setopt && api->easy_perform && api->easy_getinfo && api->easy_cleanup &&
           api->easy_strerror && api->version_info;
}

/** @brief Open the first libcurl in a ':'-separated soname list that resolves, and name it in the response.
 *
 * The library stays loaded for the process: libcurl keeps global state.
 * @param sonames The list.
 * @param api Receives the entry points.
 * @param resp Receives the backend (resolved path and version).
 * @return true when a library loaded. */
static bool curl_load(const char* sonames, curl_api* api, op_http_response* resp) {
    char list[256];
    snprintf(list, sizeof list, "%s", sonames);
    for (char* save = NULL, *name = strtok_r(list, ":", &save); name; name = strtok_r(NULL, ":", &save)) {
        void* h = dlopen(name, RTLD_NOW | RTLD_LOCAL);
        if (!h) continue;
        if (!curl_resolve(h, api)) continue;
        Dl_info info;
        const char* path = dladdr(*(void**)&api->easy_init, &info) && info.dli_fname ? info.dli_fname : name;
        const curl_version_head* v = api->version_info(kVersionFirst);
        snprintf(resp->backend, sizeof resp->backend, "%s %s", path, v && v->version ? v->version : "?");
        return true;
    }
    snprintf(resp->error, sizeof resp->error, "libcurl not found (%s)", sonames);
    return false;
}

/** @brief libcurl write callback: append to the body, stopping the transfer past the cap.
 *
 * @param p The bytes.
 * @param size Element size.
 * @param n Element count.
 * @param ud The curl_ctx.
 * @return The bytes taken; fewer stops the transfer. */
static size_t curl_write(char* p, size_t size, size_t n, void* ud) {
    curl_ctx* c = (curl_ctx*)ud;
    if (body_append(c->resp, p, size * n)) return size * n;
    c->overflow = true;
    return 0;
}

/** @brief libcurl progress callback: stop the transfer when the caller sets the abort flag.
 *
 * @param ud The curl_ctx.
 * @return Non-zero to stop. */
static int curl_progress(void* ud, int64_t dt, int64_t dn, int64_t ut, int64_t un) {
    (void)dt, (void)dn, (void)ut, (void)un;
    const curl_ctx* c = (const curl_ctx*)ud;
    return c->req->aborted && c->req->aborted(c->req->abort_ud) ? 1 : 0;
}

/** @brief libcurl's progress callback before 7.32 (CURLOPT_PROGRESSFUNCTION, double arguments): stop the transfer when the caller sets the abort flag.
 *
 * @param ud The curl_ctx.
 * @return Non-zero to stop. */
static int curl_progress_old(void* ud, double dt, double dn, double ut, double un) {
    (void)dt, (void)dn, (void)ut, (void)un;
    return curl_progress(ud, 0, 0, 0, 0);
}

/** @brief Install the abort hook: CURLOPT_XFERINFOFUNCTION from 7.32.0, CURLOPT_PROGRESSFUNCTION before it (Steam's scout runtime ships 7.22), both reading the same data pointer.
 *
 * @param api The library.
 * @param e The easy handle.
 * @param ctx The callbacks' state.
 * @return libcurl's code for the first failing option, 0 when all held. */
static int curl_abort_hook(const curl_api* api, void* e, curl_ctx* ctx) {
    const curl_version_head* v = api->version_info(kVersionFirst);
    const int rc = v && v->version_num >= kVersionXferInfo ? api->easy_setopt(e, kOptXferInfoFunction, curl_progress)
                                                          : api->easy_setopt(e, kOptProgressFunction, curl_progress_old);
    return rc ? rc : api->easy_setopt(e, kOptXferInfoData, ctx);
}

/** @brief Restrict the request and its redirects to HTTPS (or HTTP and HTTPS in loopback mode), through the string options from 7.85.0 and the bitmask before.
 *
 * @param api The library.
 * @param e The easy handle.
 * @param loopback true to admit plain HTTP.
 * @return libcurl's code for the first failing option, 0 when all held. */
static int curl_protocols(const curl_api* api, void* e, bool loopback) {
    const curl_version_head* v = api->version_info(kVersionFirst);
    if (v && v->version_num >= kVersionProtocolsStr) {
        const char* p = loopback ? "http,https" : "https";
        const int rc = api->easy_setopt(e, kOptProtocolsStr, p);
        return rc ? rc : api->easy_setopt(e, kOptRedirProtocolsStr, p);
    }
    const long mask = loopback ? (kProtoHttp | kProtoHttps) : kProtoHttps;
    const int rc = api->easy_setopt(e, kOptProtocols, mask);
    return rc ? rc : api->easy_setopt(e, kOptRedirProtocols, mask);
}

/** @brief Set every option of the request on an easy handle.
 *
 * @param api The library.
 * @param e The easy handle.
 * @param req The request.
 * @param ctx The callbacks' state.
 * @param loopback true for plain HTTP to 127.0.0.1 (no redirects).
 * @return libcurl's code for the first failing option, 0 when all held. */
static int curl_options(const curl_api* api, void* e, const op_http_request* req, curl_ctx* ctx, bool loopback) {
    int rc = curl_protocols(api, e, loopback);
    if (!rc) rc = api->easy_setopt(e, kOptUrl, req->url);
    if (!rc) rc = api->easy_setopt(e, kOptUserAgent, req->user_agent ? req->user_agent : "");
    if (!rc) rc = api->easy_setopt(e, kOptNoSignal, 1L);
    if (!rc) rc = api->easy_setopt(e, kOptConnectTimeoutMs, (long)req->connect_timeout_ms);
    if (!rc) rc = api->easy_setopt(e, kOptTimeoutMs, (long)req->total_timeout_ms);
    if (!rc) rc = api->easy_setopt(e, kOptFollowLocation, loopback ? 0L : 1L);
    if (!rc) rc = api->easy_setopt(e, kOptMaxRedirs, (long)req->max_redirects);
    if (!rc) rc = api->easy_setopt(e, kOptWriteFunction, curl_write);
    if (!rc) rc = api->easy_setopt(e, kOptWriteData, ctx);
    if (!rc) rc = curl_abort_hook(api, e, ctx);
    if (!rc) rc = api->easy_setopt(e, kOptNoProgress, 0L);
    return rc;
}

int op_http_get(const op_http_request* req, op_http_response* resp) {
    memset(resp, 0, sizeof *resp);
    bool loopback;
    if (!url_admitted(req, &loopback)) return refuse(resp, "URL refused: not https and not an allowed loopback");
    curl_api api;
    if (!curl_load(req->sonames ? req->sonames : "libcurl.so.4:libcurl-gnutls.so.4", &api, resp)) return -1;
    void* e = api.easy_init();
    if (!e) return refuse(resp, "curl_easy_init failed");
    curl_ctx ctx = {resp, req, false};
    int rc = curl_options(&api, e, req, &ctx, loopback);
    if (rc) {
        snprintf(resp->error, sizeof resp->error, "curl option refused: %s", api.easy_strerror(rc));
    } else if ((rc = api.easy_perform(e)) != 0) {
        snprintf(resp->error, sizeof resp->error, "%s", ctx.overflow && rc == kWriteError ? "body over the cap"
                                                                                         : api.easy_strerror(rc));
    } else {
        long status = 0;
        api.easy_getinfo(e, kInfoResponseCode, &status);
        resp->status = status;
    }
    api.easy_cleanup(e);
    return rc ? -1 : 0;
}

#else

bool op_http_available(void) { return false; }

int op_http_get(const op_http_request* req, op_http_response* resp) {
    (void)req;
    memset(resp, 0, sizeof *resp);
    return refuse(resp, "no HTTP backend on this platform");
}

#endif
