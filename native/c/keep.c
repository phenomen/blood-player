// A client's tracks: fetched whole from the host, one at a time, and kept on disk by the name the host gave them.
#include "plat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define KEPT 20u                                              // tracks on disk
#define TRIES 5

typedef struct { char *name; bool dir; } bp_entry;
size_t bp_list_dir(const char *path, bp_entry **out);

typedef struct {
    uint64_t id;
    char *url, name[17], *path, *part;
    FILE *f;
    uint64_t at;                                              // bytes on disk
    int64_t total;                                            // -1 until known
    int status;
    bool full;                                                // the disk is
} Fetch;

static bp_mutex g_mu = BP_MUTEX_INIT;
static _Atomic uint64_t g_wanted;                             // id of the only fetch that may go on
static struct { uint64_t id; bool ok; char *text; } g_done;   // text: the path, or why there is none

// ---------------------------------------------------------------- the folder

// The name becomes a file name and the host chose it, so it has to be exactly what hosts make.
static bool is_name(const char *name) { return strlen(name) == 16u && strspn(name, "0123456789abcdef") == 16u; }

static char *path_of(const char *name) {
    char dir[4096];
    uint64_t n = bp_cache_dir((uint8_t *)dir, sizeof dir);
    char *p = n ? malloc(n + strlen(name) + 2u) : NULL;
    if (!p) return NULL;
    memcpy(p, dir, n);
#ifdef _WIN32
    p[n] = '\\';
#else
    p[n] = '/';
#endif
    memcpy(p + n + 1u, name, strlen(name) + 1u);
    return p;
}
// Keeps as many of the ones used last. One that is open right now stays on Windows, and goes with a later round.
static void trim(size_t keep) {
    char dir[4096];
    uint64_t n = bp_cache_dir((uint8_t *)dir, sizeof dir - 1u);
    if (!n) return;
    dir[n] = '\0';
    bp_entry *es = NULL;
    size_t count = bp_list_dir(dir, &es);
    uint64_t *dates = calloc(count ? count : 1u, sizeof *dates);
    for (size_t i = 0u; dates && i < count; i++) {
        char *p = es[i].dir ? NULL : path_of(es[i].name);
        uint64_t size = 0u;
        if (p) (void)bp_file_stamp(p, &size, &dates[i]);
        free(p);
    }
    for (size_t i = 0u; dates && i < count; i++) {
        size_t newer = 0u;
        for (size_t k = 0u; k < count; k++) newer += !es[k].dir && (dates[k] > dates[i] || (dates[k] == dates[i] && k < i));
        char *p = !es[i].dir && newer >= keep ? path_of(es[i].name) : NULL;
        if (p) (void)bp_file_remove(p);
        free(p);
    }
    for (size_t i = 0u; i < count; i++) free(es[i].name);
    free(es);
    free(dates);
}

// ---------------------------------------------------------------- fetching

static bool cancelled(void *ctx) { return atomic_load(&g_wanted) != ((Fetch *)ctx)->id; }

static bool on_head(void *ctx, int status, int64_t total, bool ranges, const char *location) {
    (void)ranges; (void)location;
    Fetch *t = ctx;
    t->status = status;
    if (status != 200 && status != 206) return false;
    if (status == 200 && t->at) {                             // from the start again
        t->at = 0u;
        if (fseek(t->f, 0L, SEEK_SET) != 0) return false;
    }
    t->total = total;
    return true;
}
static bool on_data(void *ctx, const uint8_t *p, size_t n) {
    Fetch *t = ctx;
    if (cancelled(t)) return false;
    if (fwrite(p, 1u, n, t->f) != n) { t->full = true; return false; }
    t->at += n;
    return true;
}

static void finish(Fetch *t, bool ok, const char *why) {
    if (t->f) ok = fclose(t->f) == 0 && ok;
    if (ok && t->part && !bp_file_move(t->part, t->path)) { ok = false; why = "could not save it"; }
    if (!ok && t->part) (void)bp_file_remove(t->part);
    bp_lock(&g_mu);
    if (atomic_load(&g_wanted) == t->id) {
        free(g_done.text);
        g_done.id = t->id;
        g_done.ok = ok;
        g_done.text = ok ? bp_strndup(t->path, strlen(t->path)) : bp_strndup(why, strlen(why));
    }
    bp_unlock(&g_mu);
    bp_wake();
    free(t->url);
    free(t->path);
    free(t->part);
    free(t);
}

static void fetch_run(void *arg) {
    Fetch *t = arg;
    if (!is_name(t->name) || (t->path = path_of(t->name)) == NULL) { finish(t, false, "no place to keep it"); return; }
    if (bp_path_kind(t->path) == 1) { (void)bp_file_touch(t->path); finish(t, true, ""); return; }
    // Beside it until complete, under a name no other copy of the player uses.
    trim(KEPT - 1u);
    size_t cap = strlen(t->path) + 24u;
    t->part = malloc(cap);
    if (t->part) {
        snprintf(t->part, cap, "%s.%08x", t->path, (unsigned)bp_random());
        t->f = bp_file_create(t->part);
    }
    if (!t->f) { finish(t, false, "could not save it"); return; }
    char err[160] = "";
    for (int tries = 0; !cancelled(t); tries++) {
        uint64_t before = t->at;
        t->status = 0;
        bp_http_req q = { .method = "GET", .url = t->url, .headers = "", .range_from = (int64_t)t->at, .ctx = t, .on_head = on_head, .on_data = on_data, .cancelled = cancelled };
        bool ok = bp_http_run(&q, err, sizeof err);
        if (t->total >= 0 ? t->at == (uint64_t)t->total : ok) { finish(t, true, ""); return; }
        if (t->full) { finish(t, false, "the disk is full"); return; }
        if (t->status == 404) { finish(t, false, "the host no longer has it"); return; }
        if (t->status >= 400) snprintf(err, sizeof err, "the host could not send it");
        if (t->at > before) tries = 0;
        if (tries >= TRIES) break;
        // Without a known length the rest cannot be asked for by offset.
        if (t->total < 0 && t->at) { t->at = 0u; if (fseek(t->f, 0L, SEEK_SET) != 0) break; }
        for (int i = 0; i < 5 * (tries + 1) && !cancelled(t); i++) bp_nap(100u);
    }
    finish(t, false, err[0] ? err : "connection lost");
}

// Replaces whatever is being fetched. An empty name only stops that.
void bp_fetch(uint64_t id, const uint8_t *name, size_t name_len, const uint8_t *url, size_t url_len) {
    atomic_store(&g_wanted, id);
    if (!name_len) return;
    Fetch *t = calloc(1u, sizeof *t);
    if (!t) return;
    t->id = id;
    t->total = -1;
    snprintf(t->name, sizeof t->name, "%.*s", (int)(name_len < sizeof t->name ? name_len : 0u), (const char *)name);
    t->url = bp_strndup(url, url_len);
    if (!t->url || !bp_thread(fetch_run, t)) { t->id = id; finish(t, false, "out of memory"); }
}
// out: id, whether it worked. Returns the text's length, and forgets the answer once the text fits.
uint64_t bp_fetched(uint64_t *meta, size_t metas, uint8_t *out, size_t cap) {
    bp_lock(&g_mu);
    size_t n = 0u;
    if (g_done.text && metas >= 2u) {
        n = strlen(g_done.text);
        meta[0] = g_done.id;
        meta[1] = g_done.ok;
        if (n <= cap) {
            memcpy(out, g_done.text, n);
            free(g_done.text);
            g_done.text = NULL;
        }
    }
    bp_unlock(&g_mu);
    return n;
}
