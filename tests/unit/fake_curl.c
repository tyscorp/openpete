/* fake_curl.c - a stand-in libcurl for http_get_test: the curl_easy entry
 * points op_http_get resolves by dlsym, reporting the version named by
 * FAKE_CURL_VERSION (hex version_num, as 0x071600 for 7.22.0) and refusing,
 * as that real version does, each option it predates
 * (CURLOPT_XFERINFOFUNCTION before 7.32.0, the string protocol options
 * before 7.85.0). A perform calls the installed progress callback once and
 * answers status 200 with the body "<hook> <protocols>": the progress
 * option the client set (xferinfo or progress) and the protocol option
 * (str or mask), so the test reads which spelling the client chose. */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* libcurl's ABI values the stand-in reads. */
enum {
    kWriteData = 10001,
    kWriteFunction = 20011,
    kProgressData = 10057,
    kProgressFunction = 20056,
    kXferInfoFunction = 20219,
    kProtocols = 181,
    kRedirProtocols = 182,
    kProtocolsStr = 10318,
    kRedirProtocolsStr = 10319,
    kUnknownOption = 48,
};

typedef size_t (*write_fn)(char*, size_t, size_t, void*);
typedef int (*xferinfo_fn)(void*, int64_t, int64_t, int64_t, int64_t);
typedef int (*progress_fn)(void*, double, double, double, double);

/* One easy handle's installed callbacks and option choices. */
typedef struct {
    write_fn write;
    void* write_data;
    xferinfo_fn xferinfo;
    progress_fn progress;
    void* progress_data;
    const char* protocols;
} fake_easy;

/* The leading fields of curl_version_info_data. */
typedef struct {
    int age;
    const char* version;
    unsigned int version_num;
} fake_version;

/** @brief The version FAKE_CURL_VERSION names, 7.81.0 when unset.
 *
 * @return The version number. */
static unsigned int version_num(void) {
    const char* v = getenv("FAKE_CURL_VERSION");
    return v && *v ? (unsigned int)strtoul(v, NULL, 16) : 0x075100u;
}

/** @brief Report the stand-in's version.
 *
 * @param age Unused.
 * @return The version record. */
const fake_version* curl_version_info(int age) {
    static fake_version v;
    static char text[16];
    (void)age;
    const unsigned int n = version_num();
    snprintf(text, sizeof text, "%u.%u.%u", (n >> 16) & 0xff, (n >> 8) & 0xff, n & 0xff);
    v.version = text;
    v.version_num = n;
    return &v;
}

/** @brief Allocate a handle.
 *
 * @return The handle. */
void* curl_easy_init(void) { return calloc(1, sizeof(fake_easy)); }

/** @brief Store the options the stand-in reads, refusing those the reported version predates; every other option is accepted.
 *
 * @param h The handle.
 * @param opt The option id.
 * @return 0, or kUnknownOption. */
int curl_easy_setopt(void* h, int opt, ...) {
    fake_easy* e = (fake_easy*)h;
    const unsigned int n = version_num();
    if ((opt == kXferInfoFunction && n < 0x072000u) || ((opt == kProtocolsStr || opt == kRedirProtocolsStr) && n < 0x075500u))
        return kUnknownOption;
    va_list ap;
    va_start(ap, opt);
    switch (opt) {
        case kWriteFunction: e->write = va_arg(ap, write_fn); break;
        case kWriteData: e->write_data = va_arg(ap, void*); break;
        case kXferInfoFunction: e->xferinfo = va_arg(ap, xferinfo_fn); break;
        case kProgressFunction: e->progress = va_arg(ap, progress_fn); break;
        case kProgressData: e->progress_data = va_arg(ap, void*); break;
        case kProtocols: case kRedirProtocols: e->protocols = "mask"; break;
        case kProtocolsStr: case kRedirProtocolsStr: e->protocols = "str"; break;
        default: break;
    }
    va_end(ap);
    return 0;
}

/** @brief Call the progress callback once, then write the body naming the client's choices.
 *
 * @param h The handle.
 * @return 0, or 42 (aborted by callback) when the callback asked to stop. */
int curl_easy_perform(void* h) {
    fake_easy* e = (fake_easy*)h;
    const int stop = e->xferinfo ? e->xferinfo(e->progress_data, 0, 0, 0, 0)
                     : e->progress ? e->progress(e->progress_data, 0, 0, 0, 0) : 0;
    if (stop) return 42;
    char body[64];
    const int len = snprintf(body, sizeof body, "%s %s", e->xferinfo ? "xferinfo" : e->progress ? "progress" : "none",
                             e->protocols ? e->protocols : "none");
    return e->write && e->write(body, 1, (size_t)len, e->write_data) == (size_t)len ? 0 : 23;
}

/** @brief Answer every info request with status 200.
 *
 * @param h Unused.
 * @param info Unused.
 * @return 0. */
int curl_easy_getinfo(void* h, int info, ...) {
    (void)h, (void)info;
    va_list ap;
    va_start(ap, info);
    *va_arg(ap, long*) = 200;
    va_end(ap);
    return 0;
}

/** @brief Free a handle.
 *
 * @param h The handle. */
void curl_easy_cleanup(void* h) { free(h); }

/** @brief Name an error code.
 *
 * @param rc The code.
 * @return A static string. */
const char* curl_easy_strerror(int rc) { return rc == kUnknownOption ? "unknown option" : "fake error"; }
