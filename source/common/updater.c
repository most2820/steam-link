#include "updater.h"
#include "build_identity.h"
#include "file_replace.h"
#include "http_route.h"
#include "platform/system.h"
#include "update_ca.h"
#define JSMN_STATIC
#include "jsmn.h"
#include <curl/curl.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <mbedtls/sha256.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define GITHUB_API_URL "https://api.github.com/repos/most2820/steam-link/releases/latest"
#define RELEASE_SITE_URL "https://most2820.github.io/steam-link/releases"
#define RELEASE_SITE_HOST "most2820.github.io"
#define NRO_ASSET_NAME "steam-link.nro"
#define SUMS_ASSET_NAME "SHA256SUMS.txt"
#define UPDATE_USER_AGENT "SteamLink/" NSL_SEMANTIC_VERSION
#define RELEASE_LIMIT 65536
#define SUMS_LIMIT 16384
#define API_TIMEOUT_MS 30000L
#define DOWNLOAD_TIMEOUT_MS 300000L
#define FETCH_ATTEMPTS 3
#define DOWNLOAD_ATTEMPTS 3
#define TEMP_PATH_CAP 1024

struct sl_updater {
    pthread_t worker;
    pthread_mutex_t lock;
    pthread_cond_t wake;
    atomic_bool stop, finished;

    char current_version[16];
    char targets[SL_UPDATE_MAX_TARGETS][512];
    int target_count;

    sl_update_fetch_fn fetch;
    sl_update_download_fn download;
    void *context;
    bool curl_ready;

    sl_update_state state;
    sl_update_error error;
    sl_update_release release;
    bool status_dirty;

    bool install_requested;
    bool route_discard;
    char route_location[4096];
    char ca_path[512];
    int last_curl;
    long last_http;
    atomic_uint dns_handle;
};

static void update_ca_prepare(sl_updater *u) {
#if defined(__SWITCH__)
    const char *dir = sl_system_data_dir();
    if (!dir || !dir[0])
        return;
    int n = snprintf(u->ca_path, sizeof(u->ca_path), "%s/update-ca.pem", dir);
    if (n <= 0 || (size_t)n >= sizeof(u->ca_path)) {
        u->ca_path[0] = '\0';
        return;
    }
    FILE *f = fopen(u->ca_path, "wb");
    if (!f) {
        u->ca_path[0] = '\0';
        return;
    }
    size_t len = sizeof(sl_update_ca_pem) - 1;
    bool ok = fwrite(sl_update_ca_pem, 1, len, f) == len;
    if (fclose(f) != 0)
        ok = false;
    if (!ok)
        u->ca_path[0] = '\0';
#else
    (void)u;
#endif
}
static bool release_assets_url(const char *url) {
    static const char host[] = RELEASE_SITE_HOST;
    const char *p = url ? strstr(url, "://") : NULL;
    if (!p)
        return false;
    p += 3;
    size_t n = 0;
    while (p[n] && p[n] != '/' && p[n] != ':' && p[n] != '?')
        ++n;
    if (n != sizeof(host) - 1)
        return false;
    for (size_t i = 0; i < n; ++i) {
        unsigned char c = (unsigned char)p[i];
        if (c >= 'A' && c <= 'Z')
            c = (unsigned char)(c - 'A' + 'a');
        if (c != (unsigned char)host[i])
            return false;
    }
    return true;
}
static void update_ca_configure(sl_updater *u, CURL *c, const char *url) {
#if defined(__SWITCH__)
    const char *path = u->ca_path[0] && release_assets_url(url) ? u->ca_path : NULL;
    curl_easy_setopt(c, CURLOPT_CAINFO, path);
#else
    (void)u;
    (void)c;
    (void)url;
#endif
}
static void note_transfer_error(sl_updater *u, CURLcode result, long code) {
    pthread_mutex_lock(&u->lock);
    u->last_curl = (int)result;
    u->last_http = code;
    pthread_mutex_unlock(&u->lock);
}
static bool parse_version_parts(const char *s, uint64_t out[3]) {
    if (!s)
        return false;
    for (int part = 0; part < 3; ++part) {
        if (*s < '0' || *s > '9')
            return false;
        uint64_t value = 0;
        while (*s >= '0' && *s <= '9') {
            unsigned digit = (unsigned)(*s - '0');
            if (value > (UINT64_MAX - digit) / 10)
                return false;
            value = value * 10 + digit;
            ++s;
        }
        out[part] = value;
        if (part < 2) {
            if (*s != '.')
                return false;
            ++s;
        } else if (*s != '\0') {
            return false;
        }
    }
    return true;
}

bool sl_update_newer(const char *candidate, const char *current) {
    uint64_t a[3], b[3];
    if (!parse_version_parts(candidate, a) || !parse_version_parts(current, b))
        return false;
    for (int i = 0; i < 3; ++i) {
        if (a[i] != b[i])
            return a[i] > b[i];
    }
    return false;
}

static int skip_token(const jsmntok_t *tokens, int count, int index) {
    if (index < 0 || index >= count)
        return count;
    if (tokens[index].type != JSMN_OBJECT && tokens[index].type != JSMN_ARRAY)
        return index + 1;
    int children = tokens[index].type == JSMN_OBJECT ? tokens[index].size * 2
                                                       : tokens[index].size;
    int next = index + 1;
    for (int child = 0; child < children && next < count; ++child)
        next = skip_token(tokens, count, next);
    return next;
}

static bool token_is(const unsigned char *json, const jsmntok_t *token, const char *text) {
    size_t len = strlen(text);
    return token->type == JSMN_STRING && token->start >= 0 && token->end >= token->start &&
           (size_t)(token->end - token->start) == len &&
           memcmp(json + token->start, text, len) == 0;
}

static bool copy_https_token(const unsigned char *json, const jsmntok_t *token, char *dst,
                             size_t cap) {
    if (token->type != JSMN_STRING || token->start < 0 || token->end <= token->start)
        return false;
    size_t len = (size_t)(token->end - token->start);
    if (len < 9 || len >= cap)
        return false;
    const unsigned char *raw = json + token->start;
    static const char scheme[] = "https://";
    for (size_t i = 0; i < 8; ++i) {
        unsigned char c = raw[i];
        if (c >= 'A' && c <= 'Z')
            c = (unsigned char)(c - 'A' + 'a');
        if (c != (unsigned char)scheme[i])
            return false;
    }
    for (size_t i = 0; i < len; ++i) {
        if (raw[i] <= 0x20 || raw[i] == 0x7f || raw[i] == '\\')
            return false;
    }
    memcpy(dst, raw, len);
    dst[len] = '\0';
    return true;
}

static bool parse_u64_token(const unsigned char *json, const jsmntok_t *token, uint64_t *out) {
    if (token->type != JSMN_PRIMITIVE || token->start < 0 || token->end <= token->start)
        return false;
    uint64_t value = 0;
    for (int i = token->start; i < token->end; ++i) {
        unsigned char c = json[i];
        if (c < '0' || c > '9')
            return false;
        unsigned digit = (unsigned)(c - '0');
        if (value > (UINT64_MAX - digit) / 10)
            return false;
        value = value * 10 + digit;
    }
    *out = value;
    return true;
}

bool sl_update_parse_release(const unsigned char *json, size_t size, sl_update_release *out) {
    if (!out)
        return false;
    memset(out, 0, sizeof(*out));
    if (!json || !size || size > INT_MAX)
        return false;

    jsmntok_t tokens[1024];
    jsmn_parser parser;
    jsmn_init(&parser);
    int count = jsmn_parse(&parser, (const char *)json, size, tokens, 1024);
    if (count <= 0 || tokens[0].type != JSMN_OBJECT ||
        skip_token(tokens, count, 0) != count)
        return false;

    int tag = -1, assets = -1;
    int next = 1;
    for (int pair = 0; pair < tokens[0].size; ++pair) {
        if (next + 1 >= count || tokens[next].type != JSMN_STRING)
            return false;
        int value = next + 1;
        if (token_is(json, &tokens[next], "tag_name"))
            tag = value;
        else if (token_is(json, &tokens[next], "assets"))
            assets = value;
        next = skip_token(tokens, count, value);
        if (next > count)
            return false;
    }
    if (tag < 0 || assets < 0 || tokens[tag].type != JSMN_STRING ||
        tokens[assets].type != JSMN_ARRAY)
        return false;

    const unsigned char *raw = json + tokens[tag].start;
    size_t raw_len = (size_t)(tokens[tag].end - tokens[tag].start);
    if (raw_len && raw[0] == 'v') {
        ++raw;
        --raw_len;
    }
    if (!raw_len || raw_len >= sizeof(out->version))
        return false;
    memcpy(out->version, raw, raw_len);
    out->version[raw_len] = '\0';
    uint64_t parts[3];
    if (!parse_version_parts(out->version, parts))
        return false;

    int asset_next = assets + 1;
    int asset_count = tokens[assets].size;
    for (int a = 0; a < asset_count; ++a) {
        if (asset_next >= count)
            return false;
        int obj = asset_next;
        asset_next = skip_token(tokens, count, obj);
        if (tokens[obj].type != JSMN_OBJECT)
            continue;

        bool nro_name = false, sums_name = false, url_ok = false, bad = false;
        char url[512] = {0};
        uint64_t asset_size = 0;
        int field = obj + 1;
        for (int f = 0; f < tokens[obj].size; ++f) {
            if (field + 1 >= count || tokens[field].type != JSMN_STRING) {
                bad = true;
                break;
            }
            int value = field + 1;
            if (token_is(json, &tokens[field], "name")) {
                nro_name = token_is(json, &tokens[value], NRO_ASSET_NAME);
                sums_name = token_is(json, &tokens[value], SUMS_ASSET_NAME);
                if (!nro_name && !sums_name && tokens[value].type != JSMN_STRING)
                    bad = true;
            } else if (token_is(json, &tokens[field], "browser_download_url")) {
                url_ok = copy_https_token(json, &tokens[value], url, sizeof(url));
                if (!url_ok)
                    bad = true;
            } else if (token_is(json, &tokens[field], "size")) {
                if (!parse_u64_token(json, &tokens[value], &asset_size))
                    bad = true;
            }
            field = skip_token(tokens, count, value);
        }
        if (bad || !url_ok)
            continue;
        if (nro_name && !out->nro_url[0]) {
            strcpy(out->nro_name, NRO_ASSET_NAME);
            strcpy(out->nro_url, url);
            out->nro_size = asset_size;
        } else if (sums_name && !out->sums_url[0]) {
            strcpy(out->sums_url, url);
        }
    }
    if (!out->nro_url[0])
        return false;
    char url[512];
    int n = snprintf(url, sizeof(url), "%s/v%s/%s", RELEASE_SITE_URL, out->version, NRO_ASSET_NAME);
    if (n <= 0 || (size_t)n >= sizeof(url))
        return false;
    strcpy(out->nro_url, url);
    n = snprintf(url, sizeof(url), "%s/v%s/%s", RELEASE_SITE_URL, out->version, SUMS_ASSET_NAME);
    if (n <= 0 || (size_t)n >= sizeof(url))
        return false;
    strcpy(out->sums_url, url);
    return true;
}

static int hex_value(unsigned char c) {
    if (c >= '0' && c <= '9')
        return (int)(c - '0');
    if (c >= 'a' && c <= 'f')
        return (int)(c - 'a' + 10);
    if (c >= 'A' && c <= 'F')
        return (int)(c - 'A' + 10);
    return -1;
}

bool sl_update_find_digest(const unsigned char *sums, size_t size, const char *name,
                           uint8_t digest[32]) {
    if (!sums || !name || !digest || !name[0])
        return false;
    size_t pos = 0;
    while (pos < size) {
        size_t end = pos;
        while (end < size && sums[end] != '\n' && sums[end] != '\r')
            ++end;
        const unsigned char *line = sums + pos;
        size_t len = end - pos;
        size_t p = 0;
        while (p < len && (line[p] == ' ' || line[p] == '\t'))
            ++p;
        if (len - p > 64 && (line[p + 64] == ' ' || line[p + 64] == '\t')) {
            uint8_t value[32];
            bool valid = true;
            for (int i = 0; i < 32; ++i) {
                int high = hex_value(line[p + (size_t)i * 2]);
                int low = hex_value(line[p + (size_t)i * 2 + 1]);
                if (high < 0 || low < 0) {
                    valid = false;
                    break;
                }
                value[i] = (uint8_t)((high << 4) | low);
            }
            if (valid) {
                size_t q = p + 64;
                while (q < len && (line[q] == ' ' || line[q] == '\t'))
                    ++q;
                if (q < len && line[q] == '*')
                    ++q;
                size_t name_len = strlen(name);
                if (q < len && len - q == name_len && memcmp(line + q, name, name_len) == 0) {
                    memcpy(digest, value, sizeof(value));
                    return true;
                }
            }
        }
        pos = end;
        if (pos < size && sums[pos] == '\r')
            ++pos;
        if (pos < size && sums[pos] == '\n')
            ++pos;
    }
    return false;
}

typedef struct mem_sink {
    sl_updater *owner;
    unsigned char *data;
    size_t size;
    size_t limit;
} mem_sink;

typedef struct fd_sink {
    sl_updater *owner;
    int fd;
    uint64_t written;
    uint64_t limit;
} fd_sink;

static size_t mem_receive(char *ptr, size_t size, size_t nmemb, void *context) {
    mem_sink *sink = context;
    if (!sink || !sink->owner || atomic_load(&sink->owner->stop))
        return 0;
    if (size && nmemb > SIZE_MAX / size)
        return 0;
    size_t bytes = size * nmemb;
    if (sink->owner->route_discard)
        return bytes;
    if (!bytes || sink->size > sink->limit || bytes > sink->limit - sink->size)
        return 0;
    unsigned char *grown = realloc(sink->data, sink->size + bytes);
    if (!grown)
        return 0;
    memcpy(grown + sink->size, ptr, bytes);
    sink->data = grown;
    sink->size += bytes;
    return bytes;
}

static size_t fd_receive(char *ptr, size_t size, size_t nmemb, void *context) {
    fd_sink *sink = context;
    if (!sink || !sink->owner || atomic_load(&sink->owner->stop))
        return 0;
    if (size && nmemb > SIZE_MAX / size)
        return 0;
    size_t bytes = size * nmemb;
    if (sink->owner->route_discard)
        return bytes;
    if (!bytes || (sink->limit && (sink->written > sink->limit ||
                                   bytes > sink->limit - sink->written)))
        return 0;
    size_t left = bytes;
    const char *p = ptr;
    while (left) {
        ssize_t n = write(sink->fd, p, left);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return 0;
        }
        if (n == 0)
            return 0;
        p += n;
        left -= (size_t)n;
    }
    if (UINT64_MAX - sink->written < bytes)
        return 0;
    sink->written += bytes;
    return bytes;
}

static bool ascii_prefix(const char *text, size_t len, const char *prefix) {
    size_t n = strlen(prefix);
    if (len < n)
        return false;
    for (size_t i = 0; i < n; ++i) {
        unsigned char a = (unsigned char)text[i];
        unsigned char b = (unsigned char)prefix[i];
        if (a >= 'A' && a <= 'Z')
            a = (unsigned char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z')
            b = (unsigned char)(b - 'A' + 'a');
        if (a != b)
            return false;
    }
    return true;
}
static size_t route_header(char *ptr, size_t size, size_t nmemb, void *context) {
    sl_updater *u = context;
    if (!u || (size && nmemb > SIZE_MAX / size))
        return 0;
    size_t bytes = size * nmemb;
    size_t len = bytes;
    while (len && (ptr[len - 1] == '\r' || ptr[len - 1] == '\n'))
        --len;
    if (ascii_prefix(ptr, len, "HTTP/")) {
        size_t p = 5;
        while (p < len && ptr[p] != ' ')
            ++p;
        while (p < len && ptr[p] == ' ')
            ++p;
        if (p + 3 <= len && ptr[p] >= '1' && ptr[p] <= '5' &&
            ptr[p + 1] >= '0' && ptr[p + 1] <= '9' &&
            ptr[p + 2] >= '0' && ptr[p + 2] <= '9') {
            long code = (ptr[p] - '0') * 100L + (ptr[p + 1] - '0') * 10L + (ptr[p + 2] - '0');
            u->route_discard = code >= 300 && code < 400;
            u->route_location[0] = '\0';
        }
    } else if (ascii_prefix(ptr, len, "Location:")) {
        size_t p = 9;
        while (p < len && (ptr[p] == ' ' || ptr[p] == '\t'))
            ++p;
        size_t n = len - p;
        if (n && n < sizeof(u->route_location)) {
            memcpy(u->route_location, ptr + p, n);
            u->route_location[n] = '\0';
        } else
            u->route_location[0] = '\0';
    }
    return bytes;
}
static int progress_cb(void *context, curl_off_t dltotal, curl_off_t dlnow, curl_off_t ultotal,
                       curl_off_t ulnow) {
    (void)dltotal;
    (void)dlnow;
    (void)ultotal;
    (void)ulnow;
    return context && atomic_load(&((sl_updater *)context)->stop) ? 1 : 0;
}

static CURL *curl_handle(const char *url, sl_updater *u, long timeout_ms) {
    CURL *c = curl_easy_init();
    if (!c)
        return NULL;
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, 10000L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT_MS, timeout_ms);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 0L);
#if LIBCURL_VERSION_NUM >= 0x075500
    curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, "https");
    curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS_STR, "https");
#else
    curl_easy_setopt(c, CURLOPT_PROTOCOLS, (long)CURLPROTO_HTTPS);
    curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS, (long)CURLPROTO_HTTPS);
#endif
    curl_easy_setopt(c, CURLOPT_USERAGENT, UPDATE_USER_AGENT);
    curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, route_header);
    curl_easy_setopt(c, CURLOPT_HEADERDATA, u);
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, progress_cb);
    curl_easy_setopt(c, CURLOPT_XFERINFODATA, u);
    update_ca_configure(u, c, url);
    return c;
}

static bool https_url(const char *url) {
    static const char scheme[] = "https://";
    if (!url)
        return false;
    for (size_t i = 0; i < 8; ++i) {
        unsigned char c = (unsigned char)url[i];
        if (!c)
            return false;
        if (c >= 'A' && c <= 'Z')
            c = (unsigned char)(c - 'A' + 'a');
        if (c != (unsigned char)scheme[i])
            return false;
    }
    return url[8] != '\0';
}

static CURLcode perform_route(sl_updater *u, CURL *c, const char *url, long timeout_ms) {
    char target[4096];
    if (!https_url(url) || strlen(url) >= sizeof(target))
        return CURLE_URL_MALFORMAT;
    strcpy(target, url);
    for (int hop = 0; hop < 8; ++hop) {
        if (atomic_load(&u->stop))
            return CURLE_ABORTED_BY_CALLBACK;
        if (!https_url(target) || curl_easy_setopt(c, CURLOPT_URL, target) != CURLE_OK)
            return CURLE_URL_MALFORMAT;
        update_ca_configure(u, c, target);
        u->route_discard = true;
        u->route_location[0] = '\0';
        uint32_t handle = sl_system_dns_begin();
        atomic_store(&u->dns_handle, handle);
        if (atomic_load(&u->stop))
            sl_system_dns_cancel(handle);
        CURLcode result = atomic_load(&u->stop)
                              ? CURLE_ABORTED_BY_CALLBACK
                              : sl_http_route_perform(c, target, timeout_ms);
        sl_system_dns_end(atomic_exchange(&u->dns_handle, 0));
        if (result != CURLE_OK)
            return result;
        long code = 0;
        if (curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code) != CURLE_OK)
            return CURLE_GOT_NOTHING;
        if (code != 301 && code != 302 && code != 303 && code != 307 && code != 308)
            return CURLE_OK;
        const char *location = u->route_location[0] ? u->route_location : NULL;
        if (!location) {
            char *from_curl = NULL;
            if (curl_easy_getinfo(c, CURLINFO_REDIRECT_URL, &from_curl) == CURLE_OK)
                location = from_curl;
        }
        if (!https_url(location) || strlen(location) >= sizeof(target))
            return CURLE_URL_MALFORMAT;
        strcpy(target, location);
    }
    return CURLE_TOO_MANY_REDIRECTS;
}

static CURLcode perform_route_native(sl_updater *u, CURL *c, const char *url, long timeout_ms) {
    if (atomic_load(&u->stop))
        return CURLE_ABORTED_BY_CALLBACK;
    if (!https_url(url) || curl_easy_setopt(c, CURLOPT_URL, url) != CURLE_OK ||
        curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L) != CURLE_OK ||
        curl_easy_setopt(c, CURLOPT_MAXREDIRS, 8L) != CURLE_OK ||
        curl_easy_setopt(c, CURLOPT_TIMEOUT_MS, timeout_ms) != CURLE_OK ||
        curl_easy_setopt(c, CURLOPT_RESOLVE, NULL) != CURLE_OK)
        return CURLE_URL_MALFORMAT;
    update_ca_configure(u, c, url);
    u->route_discard = true;
    u->route_location[0] = '\0';
    return curl_easy_perform(c);
}

static bool fetch_https(sl_updater *u, const char *url, size_t limit, unsigned char **data,
                        size_t *size) {
    *data = NULL;
    *size = 0;
    if (!url || !limit)
        return false;
    for (int attempt = 0; attempt < FETCH_ATTEMPTS && !atomic_load(&u->stop); ++attempt) {
        CURL *c = curl_handle(url, u, API_TIMEOUT_MS);
        if (!c)
            continue;
        mem_sink sink = {.owner = u, .limit = limit};
        curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, mem_receive);
        curl_easy_setopt(c, CURLOPT_WRITEDATA, &sink);
        CURLcode result = perform_route(u, c, url, API_TIMEOUT_MS);
        long code = 0;
        curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
        if ((result != CURLE_OK || code != 200) && !atomic_load(&u->stop)) {
            free(sink.data);
            sink.data = NULL;
            sink.size = 0;
            result = perform_route_native(u, c, url, API_TIMEOUT_MS);
            code = 0;
            curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
        }
        if (result != CURLE_OK || code != 200)
            note_transfer_error(u, result, code);
        curl_easy_cleanup(c);
        if (result == CURLE_OK && code == 200 && sink.data && sink.size &&
            !atomic_load(&u->stop)) {
            *data = sink.data;
            *size = sink.size;
            return true;
        }
        free(sink.data);
    }
    return false;
}

static bool download_https_to_fd(sl_updater *u, const char *url, uint64_t limit, int fd) {
    if (!url || fd < 0 || atomic_load(&u->stop))
        return false;
    for (int attempt = 0; attempt < DOWNLOAD_ATTEMPTS && !atomic_load(&u->stop); ++attempt) {
        if (attempt && (ftruncate(fd, 0) != 0 || lseek(fd, 0, SEEK_SET) < 0))
            return false;
        CURL *c = curl_handle(url, u, DOWNLOAD_TIMEOUT_MS);
        if (!c)
            continue;
        curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 512L);
        curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 30L);
        curl_easy_setopt(c, CURLOPT_TCP_KEEPALIVE, 1L);
        fd_sink sink = {.owner = u, .fd = fd, .limit = limit};
        curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, fd_receive);
        curl_easy_setopt(c, CURLOPT_WRITEDATA, &sink);
        CURLcode result = perform_route(u, c, url, DOWNLOAD_TIMEOUT_MS);
        long code = 0;
        curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
        if ((result != CURLE_OK || code != 200) && !atomic_load(&u->stop)) {
            if (ftruncate(fd, 0) != 0 || lseek(fd, 0, SEEK_SET) < 0) {
                curl_easy_cleanup(c);
                return false;
            }
            sink.written = 0;
            result = perform_route_native(u, c, url, DOWNLOAD_TIMEOUT_MS);
            code = 0;
            curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
        }
        if (result != CURLE_OK || code != 200)
            note_transfer_error(u, result, code);
        curl_easy_cleanup(c);
        if (result == CURLE_OK && code == 200 && sink.written > 0 && !atomic_load(&u->stop))
            return true;
    }
    return false;
}

static bool fetch_api(sl_updater *u, const char *url, size_t limit, unsigned char **data,
                      size_t *size) {
    *data = NULL;
    *size = 0;
    if (atomic_load(&u->stop))
        return false;
    bool ok = u->fetch ? u->fetch(url, limit, data, size, u->context)
                       : fetch_https(u, url, limit, data, size);
    if (!ok || !*data || !*size) {
        free(*data);
        *data = NULL;
        *size = 0;
        return false;
    }
    return true;
}

static bool sha256_file(const char *path, uint8_t digest[32]) {
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    bool ok = mbedtls_sha256_starts_ret(&ctx, 0) == 0;
    unsigned char buffer[8192];
    while (ok) {
        size_t got = fread(buffer, 1, sizeof(buffer), f);
        if (!got)
            break;
        if (mbedtls_sha256_update_ret(&ctx, buffer, got) != 0)
            ok = false;
    }
    if (ferror(f))
        ok = false;
    if (fclose(f) != 0)
        ok = false;
    if (ok && mbedtls_sha256_finish_ret(&ctx, digest) != 0)
        ok = false;
    mbedtls_sha256_free(&ctx);
    return ok;
}

static bool copy_file(const char *source, const char *destination) {
    int in = open(source, O_RDONLY);
    if (in < 0)
        return false;
    int out = open(destination, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (out < 0) {
        close(in);
        return false;
    }
    bool ok = true;
    unsigned char buffer[8192];
    while (ok) {
        ssize_t got = read(in, buffer, sizeof(buffer));
        if (got < 0) {
            if (errno == EINTR)
                continue;
            ok = false;
            break;
        }
        if (got == 0)
            break;
        ssize_t left = got;
        const unsigned char *p = buffer;
        while (left > 0) {
            ssize_t wrote = write(out, p, (size_t)left);
            if (wrote < 0) {
                if (errno == EINTR)
                    continue;
                ok = false;
                break;
            }
            if (wrote == 0) {
                ok = false;
                break;
            }
            p += wrote;
            left -= wrote;
        }
    }
    if (close(in) != 0)
        ok = false;
    if (ok && fsync(out) != 0 && errno != EINVAL && errno != ENOSYS)
        ok = false;
    if (close(out) != 0)
        ok = false;
    if (!ok)
        unlink(destination);
    return ok;
}

static sl_update_error download_target(sl_updater *u, const char *url, uint64_t limit,
                                       const char *path) {
    if (atomic_load(&u->stop))
        return SL_UPDATE_ERROR_DOWNLOAD;
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0)
        return SL_UPDATE_ERROR_WRITE;
    bool ok = u->download ? u->download(url, limit, fd, u->context)
                          : download_https_to_fd(u, url, limit, fd);
    sl_update_error error = ok ? SL_UPDATE_OK : SL_UPDATE_ERROR_DOWNLOAD;
    if (ok && !atomic_load(&u->stop) && fsync(fd) != 0 && errno != EINVAL && errno != ENOSYS) {
        ok = false;
        error = SL_UPDATE_ERROR_WRITE;
    }
    if (close(fd) != 0 && ok) {
        ok = false;
        error = SL_UPDATE_ERROR_WRITE;
    }
    if (ok && !atomic_load(&u->stop)) {
        struct stat st;
        if (stat(path, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0 ||
            (limit && ((uint64_t)st.st_size > limit))) {
            ok = false;
            error = SL_UPDATE_ERROR_DOWNLOAD;
        }
    }
    if (!ok)
        unlink(path);
    return ok ? SL_UPDATE_OK : error;
}

static sl_update_error verify_target(sl_updater *u, const char *path) {
    if (atomic_load(&u->stop) || !u->release.sums_url[0] || !u->release.nro_name[0])
        return SL_UPDATE_ERROR_VERIFY;
    unsigned char *sums = NULL;
    size_t sums_size = 0;
    if (!fetch_api(u, u->release.sums_url, SUMS_LIMIT, &sums, &sums_size))
        return SL_UPDATE_ERROR_VERIFY;
    uint8_t expected[32], actual[32];
    bool found = sl_update_find_digest(sums, sums_size, u->release.nro_name, expected);
    free(sums);
    if (!found || !sha256_file(path, actual))
        return SL_UPDATE_ERROR_VERIFY;
    return memcmp(expected, actual, 32) == 0 ? SL_UPDATE_OK : SL_UPDATE_ERROR_VERIFY;
}

static void set_status(sl_updater *u, sl_update_state state, sl_update_error error) {
    pthread_mutex_lock(&u->lock);
    u->state = state;
    u->error = error;
    u->status_dirty = true;
    pthread_cond_signal(&u->wake);
    pthread_mutex_unlock(&u->lock);
}

static void unlink_temps(char temps[SL_UPDATE_MAX_TARGETS][TEMP_PATH_CAP], int count) {
    for (int i = 0; i < count; ++i) {
        if (temps[i][0])
            unlink(temps[i]);
    }
}

static bool plan_temps(sl_updater *u, char temps[SL_UPDATE_MAX_TARGETS][TEMP_PATH_CAP],
                       bool unique[SL_UPDATE_MAX_TARGETS]) {
    memset(temps, 0, sizeof(char) * SL_UPDATE_MAX_TARGETS * TEMP_PATH_CAP);
    for (int i = 0; i < u->target_count; ++i) {
        int written = snprintf(temps[i], TEMP_PATH_CAP, "%s.tmp", u->targets[i]);
        if (written < 0 || written >= TEMP_PATH_CAP)
            return false;
        unique[i] = true;
        for (int j = 0; j < i; ++j) {
            if (!strcmp(u->targets[i], u->targets[j])) {
                strcpy(temps[i], temps[j]);
                unique[i] = false;
                break;
            }
        }
    }
    return true;
}

static void *worker_finish(sl_updater *u) {
    atomic_store_explicit(&u->finished, true, memory_order_release);
    return NULL;
}

static sl_update_error install_attempt(sl_updater *u) {
    char temps[SL_UPDATE_MAX_TARGETS][TEMP_PATH_CAP];
    bool unique[SL_UPDATE_MAX_TARGETS] = {false};
    if (!plan_temps(u, temps, unique)) {
        unlink_temps(temps, u->target_count);
        return SL_UPDATE_ERROR_WRITE;
    }

    sl_update_error error =
        download_target(u, u->release.nro_url, u->release.nro_size, temps[0]);
    if (error != SL_UPDATE_OK) {
        unlink_temps(temps, u->target_count);
        return error;
    }
    if (atomic_load(&u->stop)) {
        unlink_temps(temps, u->target_count);
        return SL_UPDATE_OK;
    }

    error = verify_target(u, temps[0]);
    if (error != SL_UPDATE_OK) {
        unlink_temps(temps, u->target_count);
        return error;
    }
    if (atomic_load(&u->stop)) {
        unlink_temps(temps, u->target_count);
        return SL_UPDATE_OK;
    }

    for (int i = 1; i < u->target_count; ++i) {
        if (!unique[i])
            continue;
        if (!copy_file(temps[0], temps[i])) {
            unlink_temps(temps, u->target_count);
            return SL_UPDATE_ERROR_WRITE;
        }
    }

    for (int i = 0; i < u->target_count; ++i) {
        if (!unique[i])
            continue;
        struct stat st;
        if (!stat(u->targets[i], &st) && !S_ISREG(st.st_mode)) {
            unlink_temps(temps, u->target_count);
            return SL_UPDATE_ERROR_WRITE;
        }
    }

    for (int i = 0; i < u->target_count; ++i) {
        if (!unique[i])
            continue;
        if (atomic_load(&u->stop)) {
            unlink_temps(temps, u->target_count);
            return SL_UPDATE_OK;
        }
        if (!sl_file_replace(temps[i], u->targets[i])) {
            unlink_temps(temps, u->target_count);
            return SL_UPDATE_ERROR_WRITE;
        }
    }
    unlink_temps(temps, u->target_count);
    return SL_UPDATE_OK;
}

static void *worker(void *context) {
    sl_updater *u = context;
    update_ca_prepare(u);
    unsigned char *data = NULL;
    size_t size = 0;
    bool fetched = fetch_api(u, GITHUB_API_URL, RELEASE_LIMIT, &data, &size);
    if (!fetched) {
        if (atomic_load(&u->stop))
            return worker_finish(u);
        set_status(u, SL_UPDATE_CURRENT, SL_UPDATE_OK);
        return worker_finish(u);
    }
    sl_update_release release;
    bool parsed = sl_update_parse_release(data, size, &release);
    free(data);
    if (atomic_load(&u->stop))
        return worker_finish(u);
    if (!parsed || !release.nro_url[0] || !release.sums_url[0] ||
        !sl_update_newer(release.version, u->current_version)) {
        set_status(u, SL_UPDATE_CURRENT, SL_UPDATE_OK);
        return worker_finish(u);
    }

    pthread_mutex_lock(&u->lock);
    u->release = release;
    u->state = SL_UPDATE_AVAILABLE;
    u->error = SL_UPDATE_OK;
    u->status_dirty = true;
    pthread_cond_signal(&u->wake);
    for (;;) {
        while (!u->install_requested && !atomic_load(&u->stop))
            pthread_cond_wait(&u->wake, &u->lock);
        if (atomic_load(&u->stop)) {
            pthread_mutex_unlock(&u->lock);
            return worker_finish(u);
        }
        u->install_requested = false;
        pthread_mutex_unlock(&u->lock);

        set_status(u, SL_UPDATE_INSTALLING, SL_UPDATE_OK);
        sl_update_error error = install_attempt(u);
        if (atomic_load(&u->stop))
            return worker_finish(u);
        if (error == SL_UPDATE_OK) {
            atomic_store_explicit(&u->finished, true, memory_order_release);
            set_status(u, SL_UPDATE_INSTALLED, SL_UPDATE_OK);
            return NULL;
        }
        set_status(u, SL_UPDATE_FAILED, error);

        pthread_mutex_lock(&u->lock);
    }
}

sl_updater *sl_updater_create(const char *current_version, const char *const *targets,
                              int target_count, sl_update_fetch_fn fetch,
                              sl_update_download_fn download, void *context) {
    if (!current_version || !targets || target_count <= 0 ||
        target_count > SL_UPDATE_MAX_TARGETS)
        return NULL;
    for (int i = 0; i < target_count; ++i) {
        if (!targets[i] || !targets[i][0] || strlen(targets[i]) >= sizeof(((sl_updater *)0)->targets[0]))
            return NULL;
    }
    sl_updater *u = calloc(1, sizeof(*u));
    if (!u)
        return NULL;
    atomic_init(&u->stop, false);
    atomic_init(&u->finished, false);
    atomic_init(&u->dns_handle, 0);
    snprintf(u->current_version, sizeof(u->current_version), "%s", current_version);
    u->target_count = target_count;
    for (int i = 0; i < target_count; ++i)
        strcpy(u->targets[i], targets[i]);
    u->fetch = fetch;
    u->download = download;
    u->context = context;
    u->state = SL_UPDATE_CHECKING;
    u->error = SL_UPDATE_OK;
    if (pthread_mutex_init(&u->lock, NULL)) {
        free(u);
        return NULL;
    }
    if (pthread_cond_init(&u->wake, NULL)) {
        pthread_mutex_destroy(&u->lock);
        free(u);
        return NULL;
    }
    if ((!fetch || !download) && !sl_http_global_acquire()) {
        pthread_cond_destroy(&u->wake);
        pthread_mutex_destroy(&u->lock);
        free(u);
        return NULL;
    }
    u->curl_ready = !fetch || !download;
    if (pthread_create(&u->worker, NULL, worker, u)) {
        if (u->curl_ready)
            sl_http_global_release();
        pthread_cond_destroy(&u->wake);
        pthread_mutex_destroy(&u->lock);
        free(u);
        return NULL;
    }
    return u;
}

bool sl_updater_poll(sl_updater *u, sl_update_status *out) {
    if (!u || !out)
        return false;
    pthread_mutex_lock(&u->lock);
    if (!u->status_dirty) {
        pthread_mutex_unlock(&u->lock);
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->state = u->state;
    out->error = u->error;
    out->curl_code = u->last_curl;
    out->http_code = u->last_http;
    if (u->release.version[0])
        snprintf(out->version, sizeof(out->version), "%s", u->release.version);
    u->status_dirty = false;
    pthread_mutex_unlock(&u->lock);
    return true;
}

bool sl_updater_install(sl_updater *u) {
    if (!u)
        return false;
    pthread_mutex_lock(&u->lock);
    if ((u->state != SL_UPDATE_AVAILABLE && u->state != SL_UPDATE_FAILED) ||
        atomic_load(&u->stop)) {
        pthread_mutex_unlock(&u->lock);
        return false;
    }
    u->install_requested = true;
    pthread_cond_signal(&u->wake);
    pthread_mutex_unlock(&u->lock);
    return true;
}

void sl_updater_request_stop(sl_updater *u) {
    if (!u)
        return;
    atomic_store(&u->stop, true);
    sl_system_dns_cancel(atomic_load(&u->dns_handle));
    pthread_mutex_lock(&u->lock);
    pthread_cond_signal(&u->wake);
    pthread_mutex_unlock(&u->lock);
}

bool sl_updater_finished(sl_updater *u) {
    if (!u)
        return true;
    return atomic_load_explicit(&u->finished, memory_order_acquire);
}

void sl_updater_destroy(sl_updater *u) {
    if (!u)
        return;
    sl_updater_request_stop(u);
    pthread_join(u->worker, NULL);
    if (u->curl_ready)
        sl_http_global_release();
    pthread_cond_destroy(&u->wake);
    pthread_mutex_destroy(&u->lock);
    free(u);
}
