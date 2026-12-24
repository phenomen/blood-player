// HTTP for the app: API requests answered through a queue, and seekable streams for the decoder.
#include "plat.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ---------------------------------------------------------------- API requests

typedef struct Reply {
    struct Reply *next;
    uint64_t id, status;
    bp_buf body;
} Reply;

typedef struct {
    char *method, *url, *headers;
    uint8_t *body;
    size_t body_len;
    Reply *reply;
} Job;

#define API_MAX_BODY (64u * 1024u * 1024u)

static bp_mutex g_mu = BP_MUTEX_INIT;
static Reply *g_head, *g_tail;

static bool api_head(void *ctx, int status, int64_t total, bool ranges, const char *location) {
    (void)total; (void)ranges;
    Reply *r = ctx;
    r->status = (uint64_t)status;
    // A redirect's answer is where it points; the app decides whether to go there.
    if (status >= 300 && status < 400) {
        if (location) bp_buf_add(&r->body, location, strlen(location));
        return false;
    }
    return true;
}
static bool api_data(void *ctx, const uint8_t *p, size_t n) {
    Reply *r = ctx;
    if (r->body.len + n > API_MAX_BODY) return false;
    bp_buf_add(&r->body, p, n);
    return !r->body.failed;
}

static void job_run(void *arg) {
    Job *j = arg;
    Reply *r = j->reply;
    char err[200] = "";
    bp_http_req q = {
        .method = j->method, .url = j->url, .headers = j->headers,
        .body = j->body, .body_len = j->body_len,
        .ctx = r, .on_head = api_head, .on_data = api_data,
    };
    bool ok = bp_http_run(&q, err, sizeof err);
    bool redirect = r->status >= 300u && r->status < 400u;
    if (!ok && !redirect) {
        r->status = 0u;
        bp_buf_free(&r->body);
        bp_buf_add(&r->body, err, strlen(err));
    }
    if (j->body) memset(j->body, 0, j->body_len);   // it may hold a password
    free(j->method); free(j->url); free(j->headers); free(j->body); free(j);
    bp_lock(&g_mu);
    if (g_tail) g_tail->next = r; else g_head = r;
    g_tail = r;
    bp_unlock(&g_mu);
    bp_wake();
}

uint64_t bp_http_send(
    uint64_t id, const uint8_t *method, size_t method_len, const uint8_t *url, size_t url_len,
    const uint8_t *headers, size_t headers_len, const uint8_t *body, size_t body_len
) {
    Job *j = calloc(1u, sizeof *j);
    Reply *r = calloc(1u, sizeof *r);
    if (!j || !r) { free(j); free(r); return 0u; }
    r->id = id;
    j->reply = r;
    j->method = bp_strndup(method, method_len);
    j->url = bp_strndup(url, url_len);
    j->headers = bp_strndup(headers, headers_len);
    j->body = (uint8_t *)bp_strndup(body, body_len);
    j->body_len = body_len;
    if (j->method && j->url && j->headers && j->body && bp_thread(job_run, j)) return 1u;
    free(j->method); free(j->url); free(j->headers); free(j->body); free(j); free(r);
    return 0u;
}

// meta: id, status (0 when the request failed), body length. Returns 0 when nothing waits.
uint64_t bp_http_peek(uint64_t *meta, size_t n) {
    bp_lock(&g_mu);
    Reply *r = g_head;
    if (r && n >= 3u) { meta[0] = r->id; meta[1] = r->status; meta[2] = r->body.len; }
    bp_unlock(&g_mu);
    return r && n >= 3u;
}
uint64_t bp_http_take(uint8_t *out, size_t cap) {
    bp_lock(&g_mu);
    Reply *r = g_head;
    if (r) { g_head = r->next; if (!g_head) g_tail = NULL; }
    bp_unlock(&g_mu);
    if (!r) return 0u;
    size_t n = r->body.len < cap ? r->body.len : cap;
    if (n) memcpy(out, r->body.data, n);
    bp_buf_free(&r->body);
    free(r);
    return n;
}

// ---------------------------------------------------------------- streams

#define BLOCK (64u * 1024u)
#define AHEAD (1024u * 1024u)                    // wait this far before asking for a new range
#define STREAM_MAX (2048ull * 1024u * 1024u)

struct bp_stream {
    bp_mutex mu;
    bp_cond cond;
    char *url, *headers;
    uint8_t *data;
    size_t cap;
    int64_t total;          // -1 until known
    uint8_t *have;          // one byte per block, only with a known total
    size_t run_from, run_to; // bytes the current transfer has written
    size_t pos;             // reader
    size_t want;            // restart target, SIZE_MAX when none
    bool ranges, finished, failed, headed;
    char err[160];
    atomic_bool stop, *interrupt;
    atomic_int refs;
    int last_status;
};

static void stream_unref(bp_stream *s) {
    if (atomic_fetch_sub(&s->refs, 1) != 1) return;
    free(s->url); free(s->headers); free(s->data); free(s->have);
    free(s);
}

static size_t block_count(const bp_stream *s) { return ((size_t)s->total + BLOCK - 1u) / BLOCK; }

static bool stream_cancelled(void *ctx) {
    bp_stream *s = ctx;
    return atomic_load(&s->stop);
}

static bool stream_head(void *ctx, int status, int64_t total, bool ranges, const char *location) {
    (void)location;
    bp_stream *s = ctx;
    bool ok = true;
    bp_lock(&s->mu);
    s->last_status = status;
    if (status != 200 && status != 206) {
        s->failed = true;
        if (status == 401 || status == 403) snprintf(s->err, sizeof s->err, "server refused access (HTTP %d)", status);
        else snprintf(s->err, sizeof s->err, "server answered HTTP %d", status);
        ok = false;
    } else if (!s->headed) {
        s->headed = true;
        s->ranges = ranges && total > 0;
        if (total > 0 && (uint64_t)total <= STREAM_MAX) {
            s->total = total;
            s->cap = (size_t)total;
            s->data = malloc(s->cap);
            s->have = calloc(block_count(s), 1u);
            if (!s->data || !s->have) { s->failed = true; snprintf(s->err, sizeof s->err, "out of memory"); ok = false; }
        }
    } else if (status == 200 && s->run_from != 0u) {
        // The server ignored the range, so this transfer starts over from byte 0.
        s->ranges = false;
        s->run_from = s->run_to = 0u;
    }
    bp_wake_all(&s->cond);
    bp_unlock(&s->mu);
    return ok;
}

static bool stream_data(void *ctx, const uint8_t *p, size_t n) {
    bp_stream *s = ctx;
    bool go = !atomic_load(&s->stop);
    bp_lock(&s->mu);
    if (go && s->want != SIZE_MAX) go = false;
    if (go) {
        if (s->total >= 0) {
            if (n > s->cap - s->run_to) n = s->cap - s->run_to;
        } else if (s->run_to + n > s->cap) {
            size_t cap = s->cap ? s->cap * 2u : 1024u * 1024u;
            while (cap < s->run_to + n) cap *= 2u;
            uint8_t *grown = cap <= STREAM_MAX ? realloc(s->data, cap) : NULL;
            if (!grown) { s->failed = true; snprintf(s->err, sizeof s->err, "stream too large"); go = false; }
            else { s->data = grown; s->cap = cap; }
        }
    }
    if (go) {
        size_t before = s->run_to;
        memcpy(s->data + s->run_to, p, n);
        s->run_to += n;
        if (s->have) {
            size_t first = (before > s->run_from ? before : s->run_from) / BLOCK;
            for (size_t b = first; b * BLOCK < s->run_to; b++) {
                size_t end = (b + 1u) * BLOCK;
                if (end > s->cap) end = s->cap;
                if (b * BLOCK >= s->run_from && end <= s->run_to) s->have[b] = 1u;
            }
            // Reached bytes that are already here: stop and look for the next gap.
            size_t next = s->run_to / BLOCK;
            if (s->run_to < s->cap && s->run_to % BLOCK == 0u && s->have[next]) go = false;
        }
        bp_wake_all(&s->cond);
    }
    bp_unlock(&s->mu);
    return go;
}

static void stream_run(void *arg) {
    bp_stream *s = arg;
    int tries = 0;
    while (!atomic_load(&s->stop)) {
        bp_lock(&s->mu);
        size_t from = 0u;
        if (s->failed) { bp_unlock(&s->mu); break; }
        if (s->have) {
            size_t n = block_count(s), start = (s->want != SIZE_MAX ? s->want : s->pos) / BLOCK, b = 0u;
            for (b = 0u; b < n && s->have[(start + b) % n]; b++) {}
            if (b == n) {
                s->finished = true;
                bp_wake_all(&s->cond);
                bp_unlock(&s->mu);
                break;
            }
            from = ((start + b) % n) * BLOCK;
        }
        s->want = SIZE_MAX;
        if (!s->ranges) from = 0u;
        s->run_from = s->run_to = from;
        bp_unlock(&s->mu);

        char err[160] = "";
        bp_http_req q = {
            .method = "GET", .url = s->url, .headers = s->headers, .range_from = (int64_t)from,
            .ctx = s, .on_head = stream_head, .on_data = stream_data, .cancelled = stream_cancelled,
        };
        size_t got_before = from;
        bool ok = bp_http_run(&q, err, sizeof err);

        bp_lock(&s->mu);
        bool moved = s->run_to > got_before;
        if (moved) tries = 0;
        if (s->total < 0 && ok) {
            s->total = (int64_t)s->run_to;
            s->finished = true;
        } else if (!ok && !s->failed && s->want == SIZE_MAX && !atomic_load(&s->stop)) {
            // Dropped connection. Without ranges a retry would replay the whole body.
            bool stopped_by_us = s->have && s->run_to < s->cap && s->run_to % BLOCK == 0u && s->have[s->run_to / BLOCK];
            if (!stopped_by_us && (++tries > (s->headed ? 4 : 1) || (!s->ranges && s->headed))) {
                s->failed = true;
                snprintf(s->err, sizeof s->err, "%s", err[0] ? err : "connection lost");
            } else if (!stopped_by_us) {
                bp_wait(&s->cond, &s->mu, 300u * (uint32_t)tries);
            }
        }
        bool over = s->finished || s->failed;
        bp_wake_all(&s->cond);
        bp_unlock(&s->mu);
        if (over) break;
    }
    stream_unref(s);
}

bp_stream *bp_stream_open(const char *url, const char *headers, atomic_bool *interrupt) {
    bp_stream *s = calloc(1u, sizeof *s);
    if (!s) return NULL;
    s->mu = (bp_mutex)BP_MUTEX_INIT;
    s->cond = (bp_cond)BP_COND_INIT;
    s->url = bp_strndup(url, strlen(url));
    s->headers = bp_strndup(headers, strlen(headers));
    s->interrupt = interrupt;
    s->total = -1;
    s->want = SIZE_MAX;
    atomic_store(&s->refs, 2);
    if (!s->url || !s->headers || !bp_thread(stream_run, s)) {
        atomic_store(&s->refs, 1);
        stream_unref(s);
        return NULL;
    }
    return s;
}
void bp_stream_close(bp_stream *s) {
    if (!s) return;
    atomic_store(&s->stop, true);
    stream_unref(s);
}
bool bp_stream_failed(bp_stream *s, char *err, size_t cap) {
    bp_lock(&s->mu);
    bool f = s->failed;
    if (f) snprintf(err, cap, "%s", s->err);
    bp_unlock(&s->mu);
    return f;
}

// Bytes readable at pos right now. Call locked.
static size_t readable(const bp_stream *s) {
    size_t p = s->pos;
    if (s->total >= 0 && p >= (size_t)s->total) return 0u;
    if (!s->have) return p < s->run_to ? s->run_to - p : 0u;
    size_t end = p, n = block_count(s);
    for (size_t b = p / BLOCK; b < n && s->have[b]; b++) {
        end = (b + 1u) * BLOCK;
        if (end > s->cap) end = s->cap;
        if (end - p >= AHEAD) break;
    }
    if (end >= s->run_from && s->run_to > end) end = s->run_to;
    return end - p;
}

size_t bp_stream_read(bp_stream *s, void *out, size_t n) {
    size_t got = 0u;
    bp_lock(&s->mu);
    while (got < n) {
        size_t avail = readable(s);
        if (avail) {
            size_t take = avail < n - got ? avail : n - got;
            memcpy((uint8_t *)out + got, s->data + s->pos, take);
            s->pos += take;
            got += take;
            continue;
        }
        if (s->finished || s->failed || atomic_load(s->interrupt)) break;
        if (s->total >= 0 && s->pos >= (size_t)s->total) break;
        if (s->have && s->ranges && s->want == SIZE_MAX && (s->pos < s->run_from || s->pos > s->run_to + AHEAD)) {
            s->want = s->pos;
        }
        bp_wait(&s->cond, &s->mu, 25u);
    }
    bp_unlock(&s->mu);
    return got;
}

bool bp_stream_seek(bp_stream *s, int64_t off, int whence) {
    bp_lock(&s->mu);
    while (whence == 2 && s->total < 0 && !s->headed && !s->failed && !atomic_load(s->interrupt)) bp_wait(&s->cond, &s->mu, 25u);
    int64_t base = whence == 0 ? 0 : whence == 1 ? (int64_t)s->pos : s->total;
    bool ok = !(whence == 2 && s->total < 0) && base + off >= 0;
    if (ok) s->pos = (size_t)(base + off);
    bp_unlock(&s->mu);
    return ok;
}
