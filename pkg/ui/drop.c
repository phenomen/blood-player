#include "drop.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#define DROP_MAX_BYTES (8u * 1024u * 1024u)

// A spin lock is enough: holds are a memcpy long and drops come from a person.
static atomic_flag g_lock = ATOMIC_FLAG_INIT;
static char  *g_buf;
static size_t g_len, g_cap;
static double g_x, g_y, g_hover_x = -1.0, g_hover_y = -1.0;

static void lock(void) { while (atomic_flag_test_and_set_explicit(&g_lock, memory_order_acquire)) {} }
static void unlock(void) { atomic_flag_clear_explicit(&g_lock, memory_order_release); }

static bool append(const char *p, size_t n) {
    if (g_len + n > DROP_MAX_BYTES) return false;
    if (g_len + n > g_cap) {
        size_t cap = g_cap ? g_cap * 2u : 4096u;
        while (cap < g_len + n) cap *= 2u;
        char *grown = realloc(g_buf, cap);
        if (!grown) return false;
        g_buf = grown;
        g_cap = cap;
    }
    memcpy(g_buf + g_len, p, n);
    g_len += n;
    return true;
}

void ui_drop_begin(double x, double y) {
    lock();
    g_x = x;
    g_y = y;
}
void ui_drop_push_path(const char *path, size_t len) {
    if (!path || len == 0u || memchr(path, '\0', len)) return;
    if (g_len + len + 1u > DROP_MAX_BYTES) return;
    if (append(path, len)) (void)append("\0", 1u);
}
void ui_drop_commit(void) { unlock(); }

static int hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

void ui_drop_push_uris(const char *uris, size_t len, double x, double y) {
    if (!uris) return;
    ui_drop_begin(x, y);
    size_t i = 0u;
    while (i < len) {
        size_t end = i;
        while (end < len && uris[end] != '\n' && uris[end] != '\r' && uris[end] != '\0') end++;
        const char *u = uris + i;
        size_t n = end - i;
        i = end + 1u;
        if (n < 8u || strncmp(u, "file://", 7u) != 0) continue;
        u += 7;
        n -= 7u;
        // file://host/path: the host is this machine's name or localhost, so skip to the path.
        while (n > 0u && *u != '/') { u++; n--; }
        char *out = n ? malloc(n) : NULL;
        if (!out) continue;
        size_t o = 0u;
        for (size_t k = 0u; k < n; k++) {
            int hi, lo;
            if (u[k] == '%' && k + 2u < n && (hi = hex(u[k + 1u])) >= 0 && (lo = hex(u[k + 2u])) >= 0) {
                out[o++] = (char)(hi * 16 + lo);
                k += 2u;
            } else {
                out[o++] = u[k];
            }
        }
        ui_drop_push_path(out, o);
        free(out);
    }
    ui_drop_commit();
}

bool ui_drop_hover(bool over, double x, double y) {
    double nx = over ? (x < 0.0 ? 0.0 : x) : -1.0;
    double ny = over ? (y < 0.0 ? 0.0 : y) : -1.0;
    lock();
    bool changed = nx != g_hover_x || ny != g_hover_y;
    g_hover_x = nx;
    g_hover_y = ny;
    unlock();
    return changed;
}

uint64_t blood_ui_drop_len(void) { lock(); uint64_t n = g_len; unlock(); return n; }
uint64_t blood_ui_drop_take(uint8_t *out, uint64_t cap) {
    lock();
    uint64_t n = g_len <= cap && out ? g_len : 0u;
    if (n) memcpy(out, g_buf, (size_t)n);
    g_len = 0u;
    unlock();
    return n;
}
double blood_ui_drop_x(void) { lock(); double v = g_x; unlock(); return v; }
double blood_ui_drop_y(void) { lock(); double v = g_y; unlock(); return v; }
double blood_ui_drop_hover_x(void) { lock(); double v = g_hover_x; unlock(); return v; }
double blood_ui_drop_hover_y(void) { lock(); double v = g_hover_y; unlock(); return v; }
