// The host's side of playing together: a small HTTP server that says what is on air and hands out those
// tracks, and nothing else. Paths never leave this computer. Tracks go by names made from their contents'
// address, size and date, so a client that kept one does not ask for it again.
//
//   GET /CODE/state?v=N&id=CLIENT&have=NAME,NAME  answered once the version is not N, or after a while
//   GET /CODE/have?id=CLIENT&have=NAME,NAME       a download just ended there
//   GET /CODE/bye?id=CLIENT                       it leaves
//   GET /CODE/t/NAME                              the track, from an offset if asked
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif
#include "plat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../vendor/miniupnpc/miniupnpc.h"
#include "../vendor/miniupnpc/upnpcommands.h"
#include "../vendor/miniupnpc/upnperrors.h"

#ifdef _WIN32
typedef SOCKET Sock;
#define NO_SOCK INVALID_SOCKET
#define MSG_NOSIGNAL 0
#define poll WSAPoll
static void sock_close(Sock s) { closesocket(s); }
static bool port_taken(void) { int e = WSAGetLastError(); return e == WSAEADDRINUSE || e == WSAEACCES; }
#else
typedef int Sock;
#define NO_SOCK (-1)
#define SD_SEND SHUT_WR
static void sock_close(Sock s) { close(s); }
#include <errno.h>
static bool port_taken(void) { return errno == EADDRINUSE; }
#endif

#define NAME 17u                                              // 16 hex digits
#define ITEMS 8u                                              // tracks still handed out to clients that lag behind
#define CLIENTS 64u
#define MAX_CONNS 64u
#define HOLD_MS 15000u
#define GONE_MS 8000u                                         // a client that asks nothing for this long has left
#define CHUNK (64u * 1024u)
// Everyone waits for the current track, so it goes at full speed. The next one has time: it is sent at a few times
// the speed it plays, which leaves the upload to voice chat.
#define PACE 4u

typedef struct { uint64_t gen, ms; char *src; char name[NAME]; } Tr;    // src: path, or URL "\n" header lines
typedef struct { char *src; uint64_t ms; char name[NAME]; } Item;

static struct {
    bp_mutex mu;
    bp_cond cond;
    uint64_t run, runs;                                       // the current session, 0 when closed
    uint64_t state, router;                                   // see bp_share_status
    char code[32], lan[64], wan[64], why[128];
    uint32_t port;
    uint64_t ver;
    char *json;
    Tr cur, next;
    uint64_t at_ms;                                           // when that was said
    Item items[ITEMS];
    uint32_t item_at;
    struct { char id[NAME], have[2u * NAME + 2u]; uint64_t seen; uint32_t held; } clients[CLIENTS];
    uint32_t conns, busy;                                     // busy: transfers of the current track
    bool mapped;                                              // the router thread has something to take back
    char word[NAME];                                          // what `knock` says, empty when nobody knocks
    bool heard;
} G = { .mu = BP_MUTEX_INIT, .cond = BP_COND_INIT };

static uint64_t now_ms(void) {
#ifdef _WIN32
    return GetTickCount64();
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
#endif
}
static bool is_url(const char *s) { return strncmp(s, "http://", 7u) == 0 || strncmp(s, "https://", 8u) == 0; }

// ---------------------------------------------------------------- what is on air

static void tr_free(Tr *t) {
    if (t->src) memset(t->src, 0, strlen(t->src));            // may carry an access token
    free(t->src);
    *t = (Tr){ 0 };
}
static void item_free(Item *i) {
    if (i->src) memset(i->src, 0, strlen(i->src));
    free(i->src);
    *i = (Item){ 0 };
}

static uint64_t mix(uint64_t h, const void *p, size_t n) {
    const uint8_t *b = p;
    for (size_t i = 0u; i < n; i++) h = (h ^ b[i]) * 1099511628211u;
    return h;
}
// Slow on a sleeping or network disk, so not for the app's thread.
static void name_track(const char *src, char out[NAME]) {
    uint64_t h = 14695981039346656037u, size = 0u, date = 0u;
    h = mix(h, src, strcspn(src, "\n"));                      // without the headers, which hold a token
    if (!is_url(src)) (void)bp_file_stamp(src, &size, &date);
    h = mix(h, &size, sizeof size);
    h = mix(h, &date, sizeof date);
    h = (h ^ h >> 30) * 0xBF58476D1CE4E5B9u;
    h = (h ^ h >> 27) * 0x94D049BB133111EBu;
    snprintf(out, NAME, "%016llx", (unsigned long long)(h ^ h >> 31));
}

// Moves a track in, keeping the name it already has. A playing track that left its list comes without a source.
static void tr_set(Tr *out, uint64_t gen, const uint8_t *src, size_t n, uint64_t ms, const Tr *a, const Tr *b) {
    Tr t = { .gen = gen, .ms = ms };
    if (gen) {
        const Tr *old = a->gen == gen ? a : b->gen == gen ? b : NULL;
        if (n) t.src = bp_strndup(src, n);
        else if (old && old->src) t.src = bp_strndup(old->src, strlen(old->src));
        if (old && old->src && t.src && strcmp(old->src, t.src) == 0) memcpy(t.name, old->name, NAME);
    }
    *out = t;
}

void bp_share_air(
    uint64_t gen, const uint8_t *src, size_t src_len, uint64_t dur_ms,
    uint64_t next_gen, const uint8_t *next, size_t next_len, uint64_t next_ms, const uint8_t *json, size_t json_len
) {
    char *text = bp_strndup(json, json_len);
    if (!text) return;
    bp_lock(&G.mu);
    Tr cur, nx;
    tr_set(&cur, gen, src, src_len, dur_ms, &G.cur, &G.next);
    tr_set(&nx, next_gen, next, next_len, next_ms, &G.next, &G.cur);
    tr_free(&G.cur);
    tr_free(&G.next);
    G.cur = cur;
    G.next = nx;
    free(G.json);
    G.json = text;
    G.at_ms = now_ms();
    G.ver++;
    bp_wake_all(&G.cond);
    bp_unlock(&G.mu);
}

// Gives both tracks their names and lists them for download.
static void name_all(void) {
    for (int k = 0; k < 2; k++) {
        bp_lock(&G.mu);
        Tr *t = k ? &G.next : &G.cur;
        uint64_t gen = t->gen;
        char *src = t->src && !t->name[0] ? bp_strndup(t->src, strlen(t->src)) : NULL;
        bp_unlock(&G.mu);
        char name[NAME] = "";
        if (src) name_track(src, name);
        bp_lock(&G.mu);
        // The lists may have moved on meanwhile.
        for (int j = 0; src && j < 2; j++) {
            Tr *o = j ? &G.next : &G.cur;
            if (o->gen == gen && o->src && strcmp(o->src, src) == 0) memcpy(o->name, name, NAME);
        }
        t = k ? &G.next : &G.cur;
        if (t->name[0]) {
            Item *it = NULL;
            for (uint32_t i = 0u; i < ITEMS; i++) if (strcmp(G.items[i].name, t->name) == 0) it = &G.items[i];
            if (!it) {
                do it = &G.items[G.item_at++ % ITEMS];        // not the other one on air
                while (it->name[0] && strcmp(it->name, (k ? &G.cur : &G.next)->name) == 0);
                item_free(it);
                memcpy(it->name, t->name, NAME);
                it->src = bp_strndup(t->src, strlen(t->src));
            }
            it->ms = t->ms;
        }
        bp_unlock(&G.mu);
        if (src) { memset(src, 0, strlen(src)); free(src); }
    }
}

// ---------------------------------------------------------------- connections

typedef struct { Sock s; uint64_t run; } Conn;

static bool alive(uint64_t run) {
    bp_lock(&G.mu);
    bool on = G.run == run;
    bp_unlock(&G.mu);
    return on;
}
static bool send_all(Sock s, const void *data, size_t n) {
    const char *p = data;
    while (n) {
        int k = (int)send(s, p, n > 1u << 20 ? 1 << 20 : (int)n, MSG_NOSIGNAL);
        if (k <= 0) return false;
        p += k;
        n -= (size_t)k;
    }
    return true;
}
static bool answer(Sock s, int status, const char *what, const char *body) {
    char head[256];
    int n = snprintf(head, sizeof head, "HTTP/1.1 %d %s\r\nContent-Type: application/json\r\nContent-Length: %zu\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n", status, what, strlen(body));
    return send_all(s, head, (size_t)n) && send_all(s, body, strlen(body));
}

static bool plain(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

// Copies a value out of a query, as far as it is made of letters, digits and commas.
static void value(const char *query, const char *key, char *out, size_t cap) {
    const char *p = strstr(query, key);
    size_t n = 0u;
    if (p) for (p += strlen(key); n + 1u < cap && (plain(*p) || *p == ','); p++) out[n++] = *p;
    out[n] = '\0';
}
static bool here(uint32_t i, uint64_t now) { return G.clients[i].id[0] && (G.clients[i].held || now - G.clients[i].seen < GONE_MS); }

// Notes that a client is there and which tracks it has. Without a list, that it has gone.
// held: 1 when its question starts to be held, -1 when that ends.
static void see_client(const char *id, const char *have, int held) {
    if (!id[0]) return;
    uint64_t now = now_ms();
    uint32_t slot = 0u;
    bp_lock(&G.mu);
    for (uint32_t i = 0u; i < CLIENTS; i++) {
        if (strcmp(G.clients[i].id, id) == 0) { slot = i; break; }
        if (G.clients[i].seen < G.clients[slot].seen) slot = i;
    }
    bool known = strcmp(G.clients[slot].id, id) == 0;
    if (held < 0) {
        if (known) { G.clients[slot].held--; G.clients[slot].seen = now; }
    } else if (have) {
        if (!known) memset(&G.clients[slot], 0, sizeof G.clients[slot]);
        G.clients[slot].held += (uint32_t)held;
        snprintf(G.clients[slot].id, sizeof G.clients[slot].id, "%s", id);
        snprintf(G.clients[slot].have, sizeof G.clients[slot].have, "%s", have);
        G.clients[slot].seen = now;
    } else if (known) memset(&G.clients[slot], 0, sizeof G.clients[slot]);
    bp_unlock(&G.mu);
    bp_wake();
}
// Whether the other end closed while its question was held.
static bool hung_up(Sock s) {
    struct pollfd p = { .fd = s, .events = POLLIN };
    char b;
    return poll(&p, 1u, 0) > 0 && recv(s, &b, 1, MSG_PEEK) <= 0;
}

static void serve_state(Conn *c, const char *query) {
    char id[NAME], have[2u * NAME + 2u], v[24];
    value(query, "v=", v, sizeof v);
    value(query, "&id=", id, sizeof id);
    value(query, "&have=", have, sizeof have);
    uint64_t seen = strtoull(v, NULL, 10);
    see_client(id, have, 1);
    uint64_t until = now_ms() + HOLD_MS;
    bool gone = false;
    bp_lock(&G.mu);
    while (G.run == c->run && (!G.json || (G.ver == seen && now_ms() < until)) && !gone) {
        bp_wait(&G.cond, &G.mu, 1000u);
        gone = hung_up(c->s);
    }
    bool on = G.run == c->run;
    bp_unlock(&G.mu);
    see_client(id, have, -1);
    if (gone) { see_client(id, NULL, 0); return; }
    if (!on) { (void)answer(c->s, 410, "Gone", ""); return; }
    name_all();
    bp_lock(&G.mu);
    size_t cap = (G.json ? strlen(G.json) : 0u) + 200u;
    char *out = malloc(cap);
    if (out) snprintf(out, cap, "{\"v\":%llu,\"age\":%llu,\"cur\":\"%s\",\"next\":\"%s\",\"s\":%s}", (unsigned long long)G.ver,
                      (unsigned long long)(now_ms() - G.at_ms), G.cur.name, G.next.name, G.json ? G.json : "{}");
    bp_unlock(&G.mu);
    (void)answer(c->s, out ? 200 : 500, out ? "OK" : "Error", out ? out : "");
    free(out);
}

typedef struct {
    Conn *c;
    char name[NAME];
    uint64_t ms, size, from, at, began;                       // at: offset of the next byte
    bool counted, chunked, headed;
} Send;

// Blocks until the next bytes may go. False ends the transfer.
static bool my_turn(Send *t) {
    for (;;) {
        bp_lock(&G.mu);
        bool on = G.run == t->c->run, cur = on && strcmp(G.cur.name, t->name) == 0;
        if (cur != t->counted) { G.busy += cur ? 1u : -1u; t->counted = cur; }
        uint32_t busy = G.busy;
        bp_unlock(&G.mu);
        if (!on) return false;
        // The next track waits for everyone's current one, moving just enough to keep the connection.
        if (cur) return true;
        if (busy) { bp_nap(500u); return true; }
        if (!t->size || !t->ms) return true;
        double rate = (double)t->size / (double)t->ms;        // bytes per ms
        if ((double)(t->at - t->from) <= rate * (double)PACE * (double)(now_ms() - t->began)) return true;
        bp_nap(25u);
    }
}
static void my_turn_over(Send *t) {
    bp_lock(&G.mu);
    if (t->counted) G.busy--;
    bp_unlock(&G.mu);
}

static bool send_head(Send *t, uint64_t from, int64_t total, bool ranges) {
    char head[512];
    int n;
    t->headed = true;
    if (total < 0) {
        // Its length shows only at the end. Chunks let the client tell the end from a lost connection.
        t->chunked = true;
        n = snprintf(head, sizeof head, "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n");
    } else if (from) {
        n = snprintf(head, sizeof head, "HTTP/1.1 206 Partial Content\r\nContent-Type: application/octet-stream\r\nContent-Length: %llu\r\nContent-Range: bytes %llu-%llu/%llu\r\nAccept-Ranges: bytes\r\nConnection: close\r\n\r\n",
                     (unsigned long long)((uint64_t)total - from), (unsigned long long)from, (unsigned long long)total - 1u, (unsigned long long)total);
    } else {
        n = snprintf(head, sizeof head, "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: %llu\r\n%sConnection: close\r\n\r\n", (unsigned long long)total, ranges ? "Accept-Ranges: bytes\r\n" : "");
    }
    return send_all(t->c->s, head, (size_t)n);
}

// A track that itself comes from a server is passed through, so clients never see its address or token.
static bool relay_head(void *ctx, int status, int64_t total, bool ranges, const char *location) {
    (void)location;
    Send *t = ctx;
    if (status != 200 && status != 206) return false;
    if (status == 200) t->from = t->at = 0u;                            // it ignored the range
    if (total > 0) t->size = (uint64_t)total;
    return send_head(t, t->at, total, ranges);
}
static bool relay_data(void *ctx, const uint8_t *p, size_t n) {
    Send *t = ctx;
    if (!my_turn(t)) return false;
    char size[24];
    if (t->chunked && !send_all(t->c->s, size, (size_t)snprintf(size, sizeof size, "%zx\r\n", n))) return false;
    t->at += n;
    return send_all(t->c->s, p, n) && (!t->chunked || send_all(t->c->s, "\r\n", 2u));
}

static void serve_track(Conn *c, const char *name, uint64_t from) {
    Send t = { .c = c, .began = now_ms(), .from = from, .at = from };
    char *src = NULL;
    bp_lock(&G.mu);
    for (uint32_t i = 0u; i < ITEMS; i++) {
        if (!G.items[i].name[0] || strcmp(G.items[i].name, name) != 0) continue;
        if (G.items[i].src) src = bp_strndup(G.items[i].src, strlen(G.items[i].src));
        t.ms = G.items[i].ms;
    }
    bp_unlock(&G.mu);
    if (!src) { (void)answer(c->s, 404, "Not Found", ""); return; }
    snprintf(t.name, NAME, "%s", name);
    if (is_url(src)) {
        char err[160];
        char *nl = strchr(src, '\n');
        if (nl) *nl = '\0';
        bp_http_req q = { .method = "GET", .url = src, .headers = nl ? nl + 1 : "", .range_from = (int64_t)from, .ctx = &t, .on_head = relay_head, .on_data = relay_data };
        bool ok = bp_http_run(&q, err, sizeof err);
        if (ok && t.chunked) (void)send_all(c->s, "0\r\n\r\n", 5u);
        if (!t.headed) (void)answer(c->s, 502, "Bad Gateway", "");
        if (nl) *nl = '\n';
    } else {
        uint8_t *buf = malloc(CHUNK);
        uint64_t size = 0u;
        if (buf) (void)bp_read_at(src, 0u, buf, 0u, &size);
        if (!size) (void)answer(c->s, 404, "Not Found", "");
        else if (from >= size) (void)answer(c->s, 416, "Range Not Satisfiable", "");
        else if (send_head(&t, from, (int64_t)size, true)) {
            t.size = size;
            while (t.at < size && my_turn(&t)) {
                // Small bites while the current track has priority.
                size_t want = t.counted ? CHUNK : CHUNK / 4u, left = (size_t)(size - t.at);
                uint64_t is = 0u;
                size_t got = bp_read_at(src, t.at, buf, want < left ? want : left, &is);
                if (!got || is != size || !send_all(c->s, buf, got)) break;
                t.at += got;
            }
        }
        free(buf);
    }
    my_turn_over(&t);
    memset(src, 0, strlen(src));
    free(src);
}

static void timeout_set(Sock s, int what, uint32_t ms) {
#ifdef _WIN32
    DWORD v = ms;
#else
    struct timeval v = { .tv_sec = ms / 1000u, .tv_usec = (ms % 1000u) * 1000u };
#endif
    (void)setsockopt(s, SOL_SOCKET, what, (const void *)&v, sizeof v);
}

// Only GET, only the two addresses above, and only with the code.
static void serve(Conn *c) {
    char q[4096], code[sizeof G.code];
    size_t n = 0u;
    uint64_t until = now_ms() + 10000u;
    timeout_set(c->s, SO_SNDTIMEO, 20000u);
    timeout_set(c->s, SO_RCVTIMEO, 2000u);
    for (;;) {
        struct pollfd p = { .fd = c->s, .events = POLLIN };
        uint64_t now = now_ms();
        if (now >= until || n == sizeof q - 1u || poll(&p, 1u, (int)(until - now)) <= 0) return;
        int k = (int)recv(c->s, q + n, (int)(sizeof q - 1u - n), 0);
        if (k <= 0) return;
        n += (size_t)k;
        q[n] = '\0';
        if (strstr(q, "\r\n\r\n")) break;
    }
    bp_lock(&G.mu);
    memcpy(code, G.code, sizeof code);
    bp_unlock(&G.mu);
    char *end = strstr(q, "\r\n"), *path = q + 5, *stop = NULL;
    uint64_t from = 0u;
    for (char *h = end; h && h[2] != '\r'; h = strstr(h + 2, "\r\n")) {
        const char want[] = "range: bytes=";
        size_t k = 0u;
        while (want[k] && (h[2u + k] | (want[k] >= 'a' && want[k] <= 'z' ? 32 : 0)) == want[k]) k++;
        if (!want[k]) from = strtoull(h + 2 + k, NULL, 10);
    }
    *end = '\0';
    bp_lock(&G.mu);
    if (G.word[0] && strncmp(q, "GET /", 5u) == 0 && strncmp(path, G.word, NAME - 1u) == 0) { G.heard = true; bp_wake_all(&G.cond); }
    bp_unlock(&G.mu);
    size_t cl = strlen(code);
    if (strncmp(q, "GET /", 5u) == 0 && cl && strncmp(path, code, cl) == 0 && path[cl] == '/' && (stop = strchr(path, ' ')) != NULL) {
        *stop = '\0';
        path += cl + 1u;
        if (strncmp(path, "state?", 6u) == 0) { serve_state(c, path + 6); return; }
        char id[NAME], have[2u * NAME + 2u];
        value(path, "?id=", id, sizeof id);
        value(path, "&have=", have, sizeof have);
        if (strncmp(path, "have?", 5u) == 0) { see_client(id, have, 0); (void)answer(c->s, 200, "OK", ""); return; }
        if (strncmp(path, "bye?", 4u) == 0) { see_client(id, NULL, 0); (void)answer(c->s, 200, "OK", ""); return; }
        if (strncmp(path, "t/", 2u) == 0 && strlen(path + 2) == NAME - 1u) { serve_track(c, path + 2, from); return; }
    }
    bp_nap(300u);                                              // makes guessing codes slow
    (void)answer(c->s, 404, "Not Found", "");
}
static void conn_run(void *arg) {
    Conn *c = arg;
    serve(c);
    // Closing with unread bytes would cut off the answer's end.
    (void)shutdown(c->s, SD_SEND);
    char rest[256];
    for (int i = 0; i < 8 && recv(c->s, rest, sizeof rest, 0) > 0; i++) {}
    sock_close(c->s);
    free(c);
    bp_lock(&G.mu);
    G.conns--;
    bp_unlock(&G.mu);
}

// ---------------------------------------------------------------- the router

static void set_router(uint64_t run, uint64_t state, const char *wan) {
    bp_lock(&G.mu);
    if (G.run == run) { G.router = state; snprintf(G.wan, sizeof G.wan, "%s", wan); }
    bp_unlock(&G.mu);
    bp_wake();
}
// The range providers use between themselves and customers who share an address.
static bool is_shared_ip(const char *ip) {
    unsigned a = 0u, b = 0u;
    return sscanf(ip, "%u.%u.", &a, &b) == 2 && a == 100u && b >= 64u && b < 128u;
}

// This computer's address as the internet sees it, from a public STUN server (RFC 5389). A request says nothing but
// that somebody asks. Several tries, since single packets may get lost.
static bool ask_address(uint64_t run, char *out, size_t cap) {
    static const char *const servers[][2] = { { "stun.cloudflare.com", "3478" }, { "stun.l.google.com", "19302" } };
    const uint8_t cookie[4] = { 0x21u, 0x12u, 0xA4u, 0x42u };
    for (uint32_t i = 0u; i < 4u && alive(run); i++) {
        struct addrinfo want = { .ai_family = AF_INET, .ai_socktype = SOCK_DGRAM }, *to = NULL;
        if (getaddrinfo(servers[i % 2u][0], servers[i % 2u][1], &want, &to) != 0 || !to) continue;
        Sock s = socket(AF_INET, SOCK_DGRAM, 0);
        // Connected, so only that server's packets come in.
        bool up = s != NO_SOCK && connect(s, to->ai_addr, (socklen_t)to->ai_addrlen) == 0;
        freeaddrinfo(to);
        uint8_t q[20] = { 0u, 1u }, r[512];
        uint64_t id[2] = { bp_random(), bp_random() };
        memcpy(q + 4, cookie, 4u);
        memcpy(q + 8, id, 12u);
        bool found = false;
        if (up && send(s, (const char *)q, (int)sizeof q, 0) == (int)sizeof q) {
            struct pollfd p = { .fd = s, .events = POLLIN };
            int got = poll(&p, 1u, 1000) > 0 ? (int)recv(s, (char *)r, (int)sizeof r, 0) : 0;
            size_t n = got > 0 ? (size_t)got : 0u;
            if (n >= 20u && r[0] == 1u && r[1] == 1u && memcmp(r + 4, q + 4, 16u) == 0) {
                for (size_t at = 20u; at + 4u <= n && !found;) {
                    uint32_t kind = (uint32_t)r[at] << 8 | r[at + 1u], len = (uint32_t)r[at + 2u] << 8 | r[at + 3u];
                    const uint8_t *v = r + at + 4u;
                    if (at + 4u + len > n) break;
                    if ((kind == 0x20u || kind == 1u) && len >= 8u && v[1] == 1u) {
                        uint8_t ip[4];
                        for (uint32_t k = 0u; k < 4u; k++) ip[k] = kind == 0x20u ? v[4u + k] ^ cookie[k] : v[4u + k];
                        found = ip[0] != 0u && inet_ntop(AF_INET, ip, out, (socklen_t)cap) != NULL;
                    }
                    at += 4u + ((len + 3u) & ~3u);
                }
            }
        }
        if (s != NO_SOCK) sock_close(s);
        if (found) return true;
    }
    return false;
}

// Whether a connection to that address ends up here: knocks with a word only this computer knows, and sees whether
// `serve` hears it. A no proves nothing, many routers do not lead their own side back in. The code is not sent,
// since something else may live at the address.
static bool knock(uint64_t run, const char *ip) {
    char word[NAME], q[64];
    snprintf(word, sizeof word, "%016llx", (unsigned long long)bp_random());
    bp_lock(&G.mu);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t)G.port) };
    memcpy(G.word, word, sizeof word);
    G.heard = false;
    bp_unlock(&G.mu);
    Sock s = inet_pton(AF_INET, ip, &a.sin_addr) == 1 ? socket(AF_INET, SOCK_STREAM, 0) : NO_SOCK;
    if (s != NO_SOCK) {
#ifdef _WIN32
        u_long on = 1u;
        (void)ioctlsocket(s, FIONBIO, &on);
#else
        (void)fcntl(s, F_SETFL, O_NONBLOCK);
#endif
        (void)connect(s, (struct sockaddr *)&a, sizeof a);
        struct pollfd p = { .fd = s, .events = POLLOUT };
        int n = snprintf(q, sizeof q, "GET /%s HTTP/1.1\r\n\r\n", word);
        if (poll(&p, 1u, 2000) > 0 && send(s, q, n, MSG_NOSIGNAL) == n) {
            uint64_t until = now_ms() + 2000u;
            bp_lock(&G.mu);
            while (G.run == run && !G.heard && now_ms() < until) bp_wait(&G.cond, &G.mu, 200u);
            bp_unlock(&G.mu);
        }
        sock_close(s);
    }
    bp_lock(&G.mu);
    bool heard = G.run == run && G.heard;
    if (G.run == run) G.word[0] = '\0';
    bp_unlock(&G.mu);
    return heard;
}

// Asks the router over UPnP to pass the port on, keeps asking while the session lasts, and takes it back. When that
// does not settle it, finds out the public address and tries the port, again and again: it may be forwarded by hand.
static void router_run(void *arg) {
    uint64_t run = *(uint64_t *)arg;
    free(arg);
    char lan[64], own[64] = "", wan[64] = "", out[64] = "", port[8];
    bp_lock(&G.mu);
    memcpy(lan, G.lan, sizeof lan);
    snprintf(port, sizeof port, "%u", G.port);
    bp_unlock(&G.mu);
    int err = 0;
    struct UPNPUrls urls = { 0 };
    struct IGDdatas data = { 0 };
    struct UPNPDev *devs = upnpDiscover(2000, lan[0] ? lan : NULL, NULL, UPNP_LOCAL_PORT_ANY, 0, 2, &err);
    int igd = devs ? UPNP_GetValidIGD(devs, &urls, &data, own, sizeof own, wan, sizeof wan) : 0;
    freeUPNPDevlist(devs);
    bool usable = igd == UPNP_CONNECTED_IGD || igd == UPNP_PRIVATEIP_IGD, open = false, known = false;
    bool shared = usable && is_shared_ip(wan);
    if (igd == UPNP_CONNECTED_IGD) snprintf(out, sizeof out, "%s", wan);
    const char *lease = "3600";
    uint64_t renew = 0u, ask = 0u;
    while (alive(run)) {
        if (usable && now_ms() >= renew) {
            err = UPNP_AddPortMapping(urls.controlURL, data.first.servicetype, port, port, own, "Blood Player", "TCP", NULL, lease);
            if (err == 725 && lease[0] != '0') { lease = "0"; continue; }    // it only knows permanent ones
            renew = now_ms() + 1800u * 1000u;
            usable = err == UPNPCOMMAND_SUCCESS;
            if (usable && !open) {
                open = true;
                bp_lock(&G.mu);
                G.mapped = true;
                bp_unlock(&G.mu);
            }
        }
        uint32_t rest = 1800u * 1000u;
        if (shared) set_router(run, 3u, "");
        else if (igd == UPNP_CONNECTED_IGD && usable && wan[0]) set_router(run, 1u, wan);
        else {
            // Behind a second router the first one's word is worth nothing either.
            if (!(igd == UPNP_CONNECTED_IGD && wan[0]) && now_ms() >= ask && ask_address(run, out, sizeof out)) ask = now_ms() + 1800u * 1000u;
            if (!known) set_router(run, 0u, out);
            known = true;
            bool in = out[0] && knock(run, out);
            set_router(run, in ? 1u : 2u, out);
            if (!in) rest = 30u * 1000u;
        }
        uint64_t again = now_ms() + rest;
        bp_lock(&G.mu);
        while (G.run == run && now_ms() < again) bp_wait(&G.cond, &G.mu, 60000u < rest ? 60000u : rest);
        bp_unlock(&G.mu);
    }
    if (open) (void)UPNP_DeletePortMapping(urls.controlURL, data.first.servicetype, port, "TCP", NULL);
    if (igd) FreeUPNPUrls(&urls);
    if (open) {
        bp_lock(&G.mu);
        G.mapped = false;
        bp_wake_all(&G.cond);
        bp_unlock(&G.mu);
    }
}

// ---------------------------------------------------------------- the port

// This computer's address towards the outside. Connecting a UDP socket only picks a route, nothing is sent.
static void find_lan(char *out, size_t cap) {
    out[0] = '\0';
    Sock s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s == NO_SOCK) return;
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(9u) };
    a.sin_addr.s_addr = htonl(0xC0000201u);                   // 192.0.2.1, an address reserved for examples
    socklen_t n = sizeof a;
    if (connect(s, (struct sockaddr *)&a, sizeof a) == 0 && getsockname(s, (struct sockaddr *)&a, &n) == 0) {
        (void)inet_ntop(AF_INET, &a.sin_addr, out, (socklen_t)cap);
    }
    sock_close(s);
}

static void listen_run(void *arg) {
    uint64_t run = *(uint64_t *)arg;
#ifdef _WIN32
    static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
    BOOL first = FALSE;
    if (InitOnceBeginInitialize(&once, 0u, &first, NULL) && first) {
        WSADATA w;
        (void)WSAStartup(MAKEWORD(2, 2), &w);
        (void)InitOnceComplete(&once, 0u, NULL);
    }
#endif
    char lan[64];
    find_lan(lan, sizeof lan);
    bp_lock(&G.mu);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t)G.port) };
    bp_unlock(&G.mu);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    Sock s = NO_SOCK;
    bool taken = false;
    // The last session may still be letting go of the port.
    for (int i = 0; i < 8 && s == NO_SOCK && alive(run); i++) {
        if (i) bp_nap(200u);
        s = socket(AF_INET, SOCK_STREAM, 0);
        if (s == NO_SOCK) continue;
        int one = 1;
#ifdef _WIN32
        (void)setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *)&one, sizeof one);
#else
        (void)setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
#endif
        if (bind(s, (struct sockaddr *)&a, sizeof a) == 0 && listen(s, 16) == 0) break;
        taken = port_taken();
        sock_close(s);
        s = NO_SOCK;
    }
    bp_lock(&G.mu);
    if (G.run == run) {
        G.state = s == NO_SOCK ? 2u : 1u;
        snprintf(G.why, sizeof G.why, "%s", taken ? "Another program uses it." : "The system refused.");
        snprintf(G.lan, sizeof G.lan, "%s", lan);
    }
    bp_unlock(&G.mu);
    bp_wake();
    if (s == NO_SOCK) { free(arg); return; }
    if (!bp_thread(router_run, arg)) { free(arg); set_router(run, 2u, ""); }
    while (alive(run)) {
        struct pollfd p = { .fd = s, .events = POLLIN };
        if (poll(&p, 1u, 250) <= 0) continue;
        Sock in = accept(s, NULL, NULL);
        if (in == NO_SOCK) { bp_nap(20u); continue; }
        bp_lock(&G.mu);
        bool room = G.conns < MAX_CONNS;
        if (room) G.conns++;
        bp_unlock(&G.mu);
        Conn *c = room ? malloc(sizeof *c) : NULL;
        if (c) *c = (Conn){ .s = in, .run = run };
        if (c && bp_thread(conn_run, c)) continue;
        free(c);
        sock_close(in);
        if (room) { bp_lock(&G.mu); G.conns--; bp_unlock(&G.mu); }
    }
    sock_close(s);
}

// ---------------------------------------------------------------- app side

void bp_share_start(uint64_t port, const uint8_t *code, size_t code_len) {
    uint64_t *run = malloc(sizeof *run);
    if (!run) return;
    bp_lock(&G.mu);
    *run = G.run = ++G.runs;
    G.state = G.router = 0u;
    G.port = (uint32_t)port;
    snprintf(G.code, sizeof G.code, "%.*s", (int)(code_len < sizeof G.code ? code_len : 0u), (const char *)code);
    G.lan[0] = G.wan[0] = G.why[0] = G.word[0] = '\0';
    free(G.json);
    G.json = NULL;
    memset(G.clients, 0, sizeof G.clients);
    // Not a number a client of an earlier session may be waiting past.
    G.ver = bp_random() >> 16;
    bp_wake_all(&G.cond);
    if (!bp_thread(listen_run, run)) { free(run); G.state = 2u; snprintf(G.why, sizeof G.why, "The system refused."); }
    bp_unlock(&G.mu);
}
void bp_share_stop(void) {
    bp_lock(&G.mu);
    G.run = 0u;
    tr_free(&G.cur);
    tr_free(&G.next);
    for (uint32_t i = 0u; i < ITEMS; i++) item_free(&G.items[i]);
    bp_wake_all(&G.cond);
    bp_unlock(&G.mu);
}
// On the way out: lets the goodbyes leave and the router forget the port.
void bp_share_wait(void) {
    uint64_t until = now_ms() + 2000u;
    bp_lock(&G.mu);
    while ((G.mapped || G.conns) && G.runs && now_ms() < until) bp_wait(&G.cond, &G.mu, 50u);
    bp_unlock(&G.mu);
}

// out: port 0 opening, 1 open, 2 failed; router 0 asking, 1 open, 2 not known to be, 3 shared address; how many clients;
// then for the current track and the next one: its number, and a bit for each client that is done with it.
void bp_share_status(uint64_t *out, size_t n) {
    if (n < 7u) return;
    bp_lock(&G.mu);
    uint64_t now = now_ms(), count = 0u, cur = 0u, next = 0u;
    for (uint32_t i = 0u; i < CLIENTS; i++) {
        if (!here(i, now)) continue;
        if (G.cur.name[0] && strstr(G.clients[i].have, G.cur.name)) cur |= 1uLL << count;
        if (G.next.name[0] && strstr(G.clients[i].have, G.next.name)) next |= 1uLL << count;
        count++;
    }
    out[0] = G.state;
    out[1] = G.router;
    out[2] = count;
    out[3] = G.cur.gen;
    out[4] = cur;
    out[5] = G.next.gen;
    out[6] = next;
    bp_unlock(&G.mu);
}
uint64_t bp_share_text(uint64_t what, uint8_t *out, size_t cap) {
    bp_lock(&G.mu);
    const char *s = what == 0u ? G.lan : what == 1u ? G.wan : G.why;
    size_t n = strlen(s);
    if (n > cap) n = cap;
    memcpy(out, s, n);
    bp_unlock(&G.mu);
    return n;
}
