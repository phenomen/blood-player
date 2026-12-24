// Disk work off the UI thread: folder walks and the small reads the tag parser asks for.
#include "plat.h"
#include <stdlib.h>
#include <string.h>

// ---- per platform ----
typedef struct { char *name; bool dir; } bp_entry;
// Lists a folder without hidden entries. Returns the count; the caller frees names and the array.
size_t bp_list_dir(const char *path, bp_entry **out);
int bp_path_kind(const char *path);                          // 0 missing, 1 file, 2 folder
// Reads up to n bytes at off. *size gets the file's length, 0 when it cannot be opened.
size_t bp_read_at(const char *path, uint64_t off, void *out, size_t n, uint64_t *size);

typedef struct Done {
    struct Done *next;
    uint64_t kind, id, size, off;                            // kind 1: paths for pane id. kind 2: bytes for track id
    bp_buf data;
} Done;
typedef struct Ask { struct Ask *next; uint64_t id, off, len; char *path; } Ask;

static bp_mutex g_mu = BP_MUTEX_INIT;
static bp_cond g_cond = BP_COND_INIT;
static Done *g_head, *g_tail;
static Ask *g_ask, *g_ask_tail;
static bool g_reader;

static void done(Done *d) {
    bp_lock(&g_mu);
    if (g_tail) g_tail->next = d; else g_head = d;
    g_tail = d;
    bp_unlock(&g_mu);
    bp_wake();
}

// ---------------------------------------------------------------- walk

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

// "Track 2" before "Track 10", ignoring ASCII case.
static int natural(const char *a, const char *b) {
    const char *a0 = a, *b0 = b;
    while (*a && *b) {
        if (*a >= '0' && *a <= '9' && *b >= '0' && *b <= '9') {
            while (*a == '0') a++;
            while (*b == '0') b++;
            size_t na = strspn(a, "0123456789"), nb = strspn(b, "0123456789");
            if (na != nb) return na < nb ? -1 : 1;
            int c = strncmp(a, b, na);
            if (c) return c;
            a += na;
            b += nb;
            continue;
        }
        int d = lower((unsigned char)*a) - lower((unsigned char)*b);
        if (d) return d;
        a++;
        b++;
    }
    if (*a || *b) return *a ? 1 : -1;
    return strcmp(a0, b0);
}
static int by_name(const void *a, const void *b) {
    const bp_entry *x = a, *y = b;
    if (x->dir != y->dir) return x->dir ? 1 : -1;            // an album's own tracks before its subfolders
    return natural(x->name, y->name);
}

static bool is_audio(const char *name) {
    static const char *const ext[] = {
        "mp3", "flac", "ogg", "oga", "opus", "wav", "wave", "m4a", "m4b", "mp4", "aac", "aif", "aiff", "aifc",
        "wma", "ape", "wv", "mka", "webm", "alac", "mpc", "tta", "dsf", "dff", "ac3", "mp2", "spx", "caf", "au",
    };
    const char *dot = strrchr(name, '.');
    if (!dot || strlen(dot + 1) > 4u) return false;
    char low[8] = "";
    for (size_t i = 0u; dot[1u + i]; i++) low[i] = (char)lower((unsigned char)dot[1u + i]);
    for (size_t i = 0u; i < sizeof ext / sizeof *ext; i++) if (strcmp(low, ext[i]) == 0) return true;
    return false;
}

#ifdef _WIN32
#define SEP '\\'
#else
#define SEP '/'
#endif
#define MAX_DEPTH 24
#define MAX_BYTES (32u * 1024u * 1024u)

static void walk(const char *dir, bp_buf *out, int depth) {
    if (depth > MAX_DEPTH || out->len > MAX_BYTES) return;
    bp_entry *es = NULL;
    size_t n = bp_list_dir(dir, &es);
    if (n) qsort(es, n, sizeof *es, by_name);
    size_t dl = strlen(dir);
    bool slash = dl && (dir[dl - 1u] == '/' || dir[dl - 1u] == '\\');
    for (size_t i = 0u; i < n; i++) {
        size_t nl = strlen(es[i].name);
        char *full = es[i].dir || is_audio(es[i].name) ? malloc(dl + nl + 2u) : NULL;
        if (full) {
            memcpy(full, dir, dl);
            size_t at = dl;
            if (!slash) full[at++] = SEP;
            memcpy(full + at, es[i].name, nl + 1u);
            if (es[i].dir) walk(full, out, depth + 1);
            else bp_buf_add(out, full, at + nl + 1u);
            free(full);
        }
        free(es[i].name);
    }
    free(es);
}

typedef struct { uint64_t pane; bp_buf paths; } Scan;

static void scan_run(void *arg) {
    Scan *s = arg;
    Done *d = calloc(1u, sizeof *d);
    size_t count = 0u, k = 0u;
    for (size_t i = 0u; i < s->paths.len; i++) if (!s->paths.data[i]) count++;
    bp_entry *tops = calloc(count ? count : 1u, sizeof *tops);
    if (d && tops) {
        d->kind = 1u;
        d->id = s->pane;
        for (size_t at = 0u; at < s->paths.len;) {
            const char *p = (const char *)s->paths.data + at;
            at += strlen(p) + 1u;
            int kind = bp_path_kind(p);
#ifdef _WIN32
            char *name = kind ? bp_full_path(p) : NULL;
#else
            char *name = kind ? strdup(p) : NULL;
#endif
            if (name) tops[k++] = (bp_entry){ .name = name, .dir = kind == 2 };
        }
        if (k > 1u) qsort(tops, k, sizeof *tops, by_name);
        for (size_t i = 0u; i < k; i++) {
            if (tops[i].dir) walk(tops[i].name, &d->data, 0);
            // A single file the user picked is played whatever its name says.
            else if (k == 1u || is_audio(tops[i].name)) bp_buf_add(&d->data, tops[i].name, strlen(tops[i].name) + 1u);
            free(tops[i].name);
        }
        done(d);
    } else {
        free(d);
    }
    free(tops);
    bp_buf_free(&s->paths);
    free(s);
}

// paths: NUL-terminated names, files and folders mixed. The answer is a kind 1 result.
void bp_scan(uint64_t pane, const uint8_t *paths, size_t n) {
    Scan *s = calloc(1u, sizeof *s);
    if (!s) return;
    s->pane = pane;
    bp_buf_add(&s->paths, paths, n);
    if (n && paths[n - 1u]) bp_buf_add(&s->paths, "", 1u);
    if (s->paths.failed || !bp_thread(scan_run, s)) { bp_buf_free(&s->paths); free(s); }
}

// ---------------------------------------------------------------- reads

static void reader_run(void *arg) {
    (void)arg;
    for (;;) {
        bp_lock(&g_mu);
        while (!g_ask) bp_wait(&g_cond, &g_mu, 60000u);
        Ask *a = g_ask;
        g_ask = a->next;
        if (!g_ask) g_ask_tail = NULL;
        bp_unlock(&g_mu);
        Done *d = calloc(1u, sizeof *d);
        if (d) {
            d->kind = 2u;
            d->id = a->id;
            d->off = a->off;
            size_t n = a->len > 1024u * 1024u ? 1024u * 1024u : (size_t)a->len;
            d->data.data = malloc(n ? n : 1u);
            if (d->data.data) d->data.len = bp_read_at(a->path, a->off, d->data.data, n, &d->size);
            done(d);
        }
        free(a->path);
        free(a);
    }
}

void bp_read(uint64_t id, const uint8_t *path, size_t path_len, uint64_t off, uint64_t len) {
    Ask *a = calloc(1u, sizeof *a);
    if (!a) return;
    *a = (Ask){ .id = id, .off = off, .len = len, .path = bp_strndup(path, path_len) };
    bp_lock(&g_mu);
    if (!g_reader) g_reader = bp_thread(reader_run, NULL);
    if (g_ask_tail) g_ask_tail->next = a; else g_ask = a;
    g_ask_tail = a;
    bp_wake_all(&g_cond);
    bp_unlock(&g_mu);
}

// meta: kind, id, file size, offset, byte count. Returns 0 when nothing waits.
uint64_t bp_files_peek(uint64_t *meta, size_t n) {
    bp_lock(&g_mu);
    Done *d = g_head;
    if (d && n >= 5u) { meta[0] = d->kind; meta[1] = d->id; meta[2] = d->size; meta[3] = d->off; meta[4] = d->data.len; }
    bp_unlock(&g_mu);
    return d && n >= 5u;
}
uint64_t bp_files_take(uint8_t *out, size_t cap) {
    bp_lock(&g_mu);
    Done *d = g_head;
    if (d) { g_head = d->next; if (!g_head) g_tail = NULL; }
    bp_unlock(&g_mu);
    if (!d) return 0u;
    size_t n = d->data.len < cap ? d->data.len : cap;
    if (n) memcpy(out, d->data.data, n);
    bp_buf_free(&d->data);
    free(d);
    return n;
}
