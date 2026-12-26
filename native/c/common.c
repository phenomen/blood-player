#include "plat.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

void bp_buf_add(bp_buf *b, const void *p, size_t n) {
    if (b->failed || n == 0u) return;
    if (n > b->cap - b->len) {
        size_t cap = b->cap ? b->cap : 4096u;
        while (cap - b->len < n) {
            if (cap > SIZE_MAX / 2u) { b->failed = true; return; }
            cap *= 2u;
        }
        uint8_t *grown = realloc(b->data, cap);
        if (!grown) { b->failed = true; return; }
        b->data = grown;
        b->cap = cap;
    }
    memcpy(b->data + b->len, p, n);
    b->len += n;
}
void bp_buf_free(bp_buf *b) { free(b->data); *b = (bp_buf){ 0 }; }

char *bp_strndup(const void *p, size_t n) {
    char *s = malloc(n + 1u);
    if (!s) return NULL;
    if (n) memcpy(s, p, n);
    s[n] = '\0';
    return s;
}

// The ui host. Zero until a real window is open, so headless renders keep their scripted loop.
extern uint64_t blood_ui_post_event(uint64_t host, uint64_t kind, uint64_t mods, int64_t a, int64_t b);
static _Atomic uint64_t g_host;
static atomic_bool g_wake_sent;

void bp_wake(void) {
    uint64_t host = atomic_load(&g_host);
    if (host && !atomic_exchange(&g_wake_sent, true)) (void)blood_ui_post_event(host, 90u, 0u, 0, 0);
}
// Called by the app at the top of each turn, before it drains any queue.
void bp_app_turn(uint64_t host) {
    atomic_store(&g_host, host);
    atomic_store(&g_wake_sent, false);
}

// ---------------------------------------------------------------- dialogs

static _Atomic uint32_t g_dialog;    // 0 closed, 1 open, 2 could not open
typedef struct { bool folder; uint32_t pane; } Pick;

static void pick_run(void *arg) {
    Pick p = *(Pick *)arg;
    free(arg);
    bp_dialog_run(p.folder, p.pane);
}
void bp_dialog_finish(bool failed) {
    atomic_store(&g_dialog, failed ? 2u : 0u);
    bp_wake();
}
// Paths arrive through blood_ui_drop_take. Does nothing while a dialog is open.
void bp_dialog_open(uint64_t folder, uint64_t pane) {
    uint32_t seen = atomic_load(&g_dialog);
    if (seen == 1u || !atomic_compare_exchange_strong(&g_dialog, &seen, 1u)) return;
    Pick *p = malloc(sizeof *p);
    if (p) *p = (Pick){ .folder = folder != 0u, .pane = (uint32_t)pane };
    if (!p || !bp_thread(pick_run, p)) { free(p); bp_dialog_finish(true); }
}
// True once after a dialog failed to open.
uint64_t bp_dialog_failed(void) {
    uint32_t two = 2u;
    return atomic_compare_exchange_strong(&g_dialog, &two, 0u);
}

// ---------------------------------------------------------------- getting ffmpeg

static _Atomic uint32_t g_setup;                             // 0 idle, 1 it worked, 2 it did not, 3 running

static void setup_run(void *arg) {
    (void)arg;
    atomic_store(&g_setup, bp_setup_install() ? 1u : 2u);
    bp_wake();
}
void bp_setup_run(void) {
    uint32_t idle = 0u;
    if (!atomic_compare_exchange_strong(&g_setup, &idle, 3u)) return;
    if (!bp_thread(setup_run, NULL)) atomic_store(&g_setup, 2u);
}
uint64_t bp_setup_done(void) {
    uint32_t s = atomic_load(&g_setup);
    if (s != 1u && s != 2u) return 0u;
    atomic_store(&g_setup, 0u);
    return s;
}
uint64_t bp_setup_can(void) { return bp_setup_can_run(); }
uint64_t bp_ffmpeg_here(void) { return bp_ffmpeg_present(); }

// ---------------------------------------------------------------- font

static const uint8_t regular[] = {
#embed "../../assets/OpenMono-Regular.ttf"
};
static const uint8_t bold[] = {
#embed "../../assets/OpenMono-Bold.ttf"
};
const uint8_t *const bp_font[2] = { regular, bold };
const size_t bp_font_len[2] = { sizeof regular, sizeof bold };
