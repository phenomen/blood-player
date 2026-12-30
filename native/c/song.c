// One local YuE2 job. Only DOWNLOAD can open an HTTP connection, and it never sees a prompt.
#include "plat.h"
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <bcrypt.h>
#define SEP "\\"
#else
#include <openssl/evp.h>
#define SEP "/"
#endif

// Both backbones produce the same 64-channel latents. Share the original YuE2 decoder.
#define BASE "https://huggingface.co/Serveurperso/YuE2-GGUF/resolve/e630f2b8f6aedf8254c3186438633c1b5eeaf80a/"
#define FTW "https://huggingface.co/goldhub/YuE2-RS-FTW-4.6B_v2/resolve/e83aaaa23bacc1a7b35aa727f97577aebc45cb89/"
typedef struct { const char *root, *name, *sha; uint64_t bytes; } Model;
enum { FASTER, BETTER, DECODER };
static const Model models[] = {
    { BASE, "YuE2-3B-Q6_K.gguf", "42068d5e57713df11b9f6a5a3751072d9bbefe231d1d088f9c100e026ffa4ef9", 2943331072u },
    { FTW, "YuE2-RS-FTW-4.6B-Q8_0.gguf", "f9fc6881c28e979fd9a5d10da3945ea1407363e8accb14bde57f7d39cf284399", 4880144736ull },
    { BASE, "YuE2-Vae-F32.gguf", "93e49dfb1970e89ad64cacb17cf13b5d05f6bb30ef7ed3adae3050bcb728638a", 530497344u }
};

enum { CHECK, DOWNLOAD, RENDER, CANCEL };
enum { PROGRESS, MISSING, READY, SAVED, ERROR_MODELS, ERROR_ENGINE, ERROR_RENDER };
static bp_mutex mu = BP_MUTEX_INIT;
static atomic_bool cancel, busy;
static struct { bool pending; unsigned kind; char text[4096]; } event;

static void report(unsigned kind, const char *text) {
    bp_lock(&mu);
    event.pending = true;
    event.kind = kind;
    snprintf(event.text, sizeof event.text, "%s", text);
    if (kind != PROGRESS) atomic_store(&busy, false);
    bp_unlock(&mu);
    bp_wake();
}

uint64_t bp_song_poll(uint64_t *meta, size_t count, uint8_t *out, size_t cap) {
    bp_lock(&mu);
    size_t n = 0;
    if (event.pending && count && cap >= strlen(event.text)) {
        meta[0] = event.kind;
        n = strlen(event.text);
        memcpy(out, event.text, n);
        event.pending = false;
    }
    bp_unlock(&mu);
    return n;
}

static bool cancelled(void *unused) { (void)unused; return atomic_load(&cancel); }

// Verify the bytes on disk before publishing a download. Recheck imported or changed files too.
static bool verified(const char *path, const Model *m) {
    const size_t chunk = 1u << 20;
    uint8_t *buf = malloc(chunk), digest[32];
#ifdef _WIN32
    BCRYPT_ALG_HANDLE alg = NULL;
    BCRYPT_HASH_HANDLE hash = NULL;
    bool ok = buf && BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, NULL, 0) == 0
        && BCryptCreateHash(alg, &hash, NULL, 0, NULL, 0, 0) == 0;
#else
    EVP_MD_CTX *hash = EVP_MD_CTX_new();
    bool ok = buf && hash && EVP_DigestInit_ex(hash, EVP_sha256(), NULL) == 1;
#endif
    for (uint64_t at = 0; ok && at < m->bytes; at += chunk) {
        uint64_t size;
        size_t n = m->bytes - at < chunk ? (size_t)(m->bytes - at) : chunk;
        ok = !cancelled(NULL) && bp_read_at(path, at, buf, n, &size) == n && size == m->bytes;
#ifdef _WIN32
        ok = ok && BCryptHashData(hash, buf, (ULONG)n, 0) == 0;
#else
        ok = ok && EVP_DigestUpdate(hash, buf, n) == 1;
#endif
    }
    free(buf);
#ifdef _WIN32
    ok = ok && BCryptFinishHash(hash, digest, sizeof digest, 0) == 0;
    if (hash) BCryptDestroyHash(hash);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
#else
    ok = ok && EVP_DigestFinal_ex(hash, digest, NULL) == 1;
    EVP_MD_CTX_free(hash);
#endif
    if (!ok) return false;
    char hex[65];
    for (int i = 0; i < 32; i++) snprintf(hex + i * 2, 3, "%02x", digest[i]);
    return !strcmp(hex, m->sha);
}

typedef struct {
    FILE *file;
    char url[2048];
    bool redirect;
    uint64_t at, size;
    int number, count, percent;
} Transfer;

static bool head(void *ctx, int code, int64_t size, bool ranges, const char *location) {
    (void)ranges;
    Transfer *t = ctx;
    if (code >= 300 && code < 400 && location && !strncmp(location, "https://", 8) && strlen(location) < sizeof t->url) {
        strcpy(t->url, location);
        t->redirect = true;
    }
    return code == 200 && (size < 0 || (uint64_t)size == t->size);
}
static bool data(void *ctx, const uint8_t *p, size_t n) {
    Transfer *t = ctx;
    if (cancelled(NULL) || n > t->size - t->at || fwrite(p, 1, n, t->file) != n) return false;
    t->at += n;
    int percent = (int)(t->at * 100 / t->size);
    if (percent != t->percent) {
        char line[64];
        snprintf(line, sizeof line, "Downloading %d of %d   %d%%", t->number, t->count, percent);
        report(PROGRESS, line);
        t->percent = percent;
    }
    return true;
}

static bool download(const Model *m, const char *path, int number, int count) {
    char part[4140], err[128];
    snprintf(part, sizeof part, "%s.%016llx.part", path, (unsigned long long)bp_random());
    Transfer t = { .file = bp_file_create(part), .size = m->bytes, .number = number, .count = count, .percent = -1 };
    if (!t.file) return false;
    snprintf(t.url, sizeof t.url, "%s%s", m->root, m->name);
    bool ok = false;
    for (int hop = 0; hop < 5 && !cancelled(NULL); hop++) {
        t.redirect = false;
        bp_http_req q = { .method = "GET", .url = t.url, .ctx = &t, .on_head = head, .on_data = data, .cancelled = cancelled };
        ok = bp_http_run(&q, err, sizeof err);
        if (!t.redirect) break;
    }
    ok = fclose(t.file) == 0 && ok && t.at == t.size;
    if (ok) {
        report(PROGRESS, "Checking download...");
        ok = verified(part, m) && bp_file_move(part, path);
    }
    if (!ok) bp_file_remove(part);
    return ok;
}

// yue-synth writes a 44-byte PCM header and a replay JSON beside the WAV. Remove the replay
// (it contains lyrics) and expose the WAV only after the whole declared length is on disk.
static bool complete(const char *path) {
    uint8_t h[44];
    uint64_t size;
    if (bp_read_at(path, 0, h, sizeof h, &size) != sizeof h || size <= sizeof h) return false;
    uint32_t bytes;
    memcpy(&bytes, h + 40, 4);
    return !memcmp(h, "RIFF", 4) && !memcmp(h + 8, "WAVE", 4) && !memcmp(h + 36, "data", 4) && bytes == size - sizeof h;
}

typedef struct { unsigned action; bool better; char *json; } Job;
static unsigned run(Job *job, char *result) {
    char engine[4096], dir[4096], songs[4096], file[2][4096];
    if (!bp_song_paths(engine, dir, songs, 4000) || bp_path_kind(engine) != 1) {
        strcpy(result, "Install yue-synth beside the player.");
        return ERROR_ENGINE;
    }
    static uint64_t checked[3];
    const int pair[] = { job->better ? BETTER : FASTER, DECODER };
    bool need[2] = { false, false };
    uint64_t bytes = 0;
    int count = 0;
    for (int i = 0; i < 2; i++) {
        int k = pair[i];
        const Model *m = &models[k];
        snprintf(file[i], sizeof file[i], "%s" SEP "%s", dir, m->name);
        uint64_t size, date;
        bool have = bp_file_stamp(file[i], &size, &date) && size == m->bytes;
        if (have && (!checked[k] || checked[k] != date)) {
            report(PROGRESS, "Checking local models...");
            have = verified(file[i], m);
            checked[k] = have ? date : 0;
        }
        if (!have) {
            need[i] = true;
            bytes += m->bytes;
            count++;
        }
    }
    if (count && job->action != DOWNLOAD) {
        snprintf(result, 4096, "%.2f GB to download from Hugging Face", (double)bytes / 1e9);
        return MISSING;
    }
    int number = 0;
    for (int i = 0; i < 2; i++) {
        if (!need[i]) continue;
        int k = pair[i];
        if (!download(&models[k], file[i], ++number, count)) {
            strcpy(result, "Check connection and free space.");
            return ERROR_MODELS;
        }
        uint64_t size, date;
        if (bp_file_stamp(file[i], &size, &date)) checked[k] = date;
    }
    if (job->action != RENDER) {
        strcpy(result, "Ready offline.");
        return READY;
    }

    char request[4096], wav[4096], replay[4096], base[80];
    time_t now = time(NULL);
    struct tm tm;
#ifdef _WIN32
    localtime_s(&tm, &now);
#else
    localtime_r(&now, &tm);
#endif
    strftime(base, sizeof base, "Song %Y-%m-%d %H%M%S", &tm);
    snprintf(base + strlen(base), 24, " %08x", (unsigned)bp_random());
    snprintf(request, sizeof request, "%s" SEP "%s.request", dir, base);
    snprintf(wav, sizeof wav, "%s" SEP ".%s.wav", songs, base);
    snprintf(replay, sizeof replay, "%s" SEP ".%s.json", songs, base);
    snprintf(result, 4096, "%s" SEP "%s.wav", songs, base);
    FILE *f = bp_file_create(request);
    bool ok = f && fputs(job->json, f) >= 0;
    if (f && fclose(f)) ok = false;
    f = ok ? bp_file_create(wav) : NULL;
    if (f && !fclose(f) && !cancelled(NULL)) {
        report(PROGRESS, "Generating offline...");
        ok = bp_synth(engine, file[0], file[1], request, wav, &cancel) && !cancelled(NULL) && complete(wav)
            && !bp_path_kind(result) && bp_file_move(wav, result);
    } else ok = false;
    bp_file_remove(request);
    bp_file_remove(replay);
    if (ok) return SAVED;
    bp_file_remove(wav);
    strcpy(result, "Could not generate or save the WAV.");
    return ERROR_RENDER;
}

static void worker(void *arg) {
    Job *j = arg;
    char result[4096];
    unsigned kind = run(j, result);
    if (cancelled(NULL) && kind != SAVED) {
        kind = j->action == RENDER ? READY : MISSING;
        strcpy(result, "Cancelled.");
    }
    free(j->json);
    free(j);
    report(kind, result);
}

void bp_song_start(uint64_t action, uint64_t better, const uint8_t *json, size_t len) {
    if (action == CANCEL) { atomic_store(&cancel, true); return; }
    if (atomic_exchange(&busy, true)) return;
    atomic_store(&cancel, false);
    Job *j = calloc(1, sizeof *j);
    if (j) {
        j->action = (unsigned)action;
        j->better = better != 0;
        j->json = bp_strndup(json, len);
        if (j->json && bp_thread(worker, j)) return;
        free(j->json);
        free(j);
    }
    report(ERROR_ENGINE, "Cannot start worker. Try again.");
}

void bp_song_close(void) {
    atomic_store(&cancel, true);
    while (atomic_load(&busy)) bp_nap(20);
}
