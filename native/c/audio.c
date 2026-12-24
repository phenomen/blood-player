// Playback engine. One thread decodes into a lock-free ring; the device callback only reads the ring,
// so a slow disk or network never blocks audio. Tracks are spliced sample to sample for gapless play.
#include "plat.h"
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_ENGINE
#define MA_NO_NODE_GRAPH
#define MA_NO_RESOURCE_MANAGER
#include "../vendor/miniaudio.h"

#define CH 2u
#define CHUNK 2048u
#define TAP 16384u
#define SEGS 8u
#define PREFETCH_MS 20000u

typedef struct { char *src; uint64_t gen, dur_ms; } Desc;    // src: path, or URL "\n" header lines

typedef struct {
    bool open, ended, indexed;
    Desc d;
    bool has_dec;
    ma_decoder dec;
    bp_stream *stream;
    bp_child *child;
    float *head;                                              // the child's first frames, read to prove it decodes
    uint64_t head_n, head_at;
    uint64_t cursor;                                          // device-rate frames from the track's start
} Src;

typedef struct { uint64_t at, base; Desc d; } Seg;            // ring frame `at` plays track frame `base`

static struct {
    bp_mutex mu;
    bp_cond cond;
    bool started;
    // mailbox, under mu
    bool has_play, has_stop, has_seek, next_dirty;
    Desc play, next;
    uint64_t play_ms, seek_ms, seek_gen, seek_seq;
    // status, under mu
    Seg segs[SEGS];
    uint32_t nseg;
    uint64_t seek_done, ended_gen, err_gen;
    char err[200];
    bool err_ffmpeg;                                         // it failed only for want of ffmpeg
    bool source_done;                                        // nothing more will be decoded
    bool device_lost;
    // decode thread only
    Src cur, pre;
    ma_context ctx;
    ma_device dev;
    bool ctx_ok, dev_ok, null_audio;
    uint32_t rate;
    uint64_t idle_ms;
    // shared with the callback
    float *ring;
    uint64_t mask;
    _Atomic uint64_t wr, rd, skip;
    _Atomic float volume;
    atomic_bool paused, interrupt;
    _Atomic float tap[TAP];
    _Atomic uint64_t tap_at, tap_ns;
    _Atomic uint32_t period;
    float gain;                                               // callback only
} E = { .mu = BP_MUTEX_INIT, .cond = BP_COND_INIT, .volume = 1.0f };

static uint64_t now_ns(void) {
#ifdef _WIN32
    static LARGE_INTEGER f;
    LARGE_INTEGER c;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (uint64_t)((double)c.QuadPart * 1e9 / (double)f.QuadPart);
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000uLL + (uint64_t)ts.tv_nsec;
#endif
}

static void desc_free(Desc *d) {
    if (d->src) memset(d->src, 0, strlen(d->src));            // may carry an access token
    free(d->src);
    *d = (Desc){ 0 };
}
static Desc desc_copy(const Desc *d) {
    return (Desc){ .src = d->src ? bp_strndup(d->src, strlen(d->src)) : NULL, .gen = d->gen, .dur_ms = d->dur_ms };
}

// ---------------------------------------------------------------- device callback

static void on_audio(ma_device *dev, void *out_, const void *in, ma_uint32 n) {
    (void)in; (void)dev;
    float *out = out_;
    uint64_t rd = atomic_load_explicit(&E.rd, memory_order_relaxed);
    uint64_t skip = atomic_load_explicit(&E.skip, memory_order_acquire);
    uint64_t wr = atomic_load_explicit(&E.wr, memory_order_acquire);
    uint64_t tap = atomic_load_explicit(&E.tap_at, memory_order_relaxed);
    bool paused = atomic_load_explicit(&E.paused, memory_order_relaxed);
    float vol = atomic_load_explicit(&E.volume, memory_order_relaxed);
    float gain = E.gain;
    const float step = 1.0f / (0.008f * (float)E.rate);       // 8 ms ramps: no clicks on pause, seek or volume
    for (ma_uint32 i = 0; i < n; i++) {
        bool cut = skip > rd;
        if (cut && (gain <= 0.0f || rd >= wr)) { rd = skip; cut = false; gain = 0.0f; }
        float target = paused || cut ? 0.0f : vol;
        if (gain < target) gain = gain + step < target ? gain + step : target;
        else if (gain > target) gain = gain - step > target ? gain - step : target;
        if (rd >= wr || (paused && gain <= 0.0f)) {
            if (rd >= wr) gain = 0.0f;
            out[i * 2u] = out[i * 2u + 1u] = 0.0f;
            continue;
        }
        const float *f = E.ring + (rd & E.mask) * CH;
        out[i * 2u] = f[0] * gain;
        out[i * 2u + 1u] = f[1] * gain;
        atomic_store_explicit(&E.tap[tap % TAP], (f[0] + f[1]) * 0.5f, memory_order_relaxed);
        tap++;
        rd++;
    }
    E.gain = gain;
    atomic_store_explicit(&E.period, n, memory_order_relaxed);
    atomic_store_explicit(&E.tap_ns, now_ns(), memory_order_relaxed);
    atomic_store_explicit(&E.tap_at, tap, memory_order_release);
    atomic_store_explicit(&E.rd, rd, memory_order_release);
}

static bool device_open(void) {
    if (E.dev_ok) return true;
    if (!E.ctx_ok) {
        ma_context_config cc = ma_context_config_init();
        cc.pulse.pApplicationName = "Blood Player";
        cc.jack.pClientName = "Blood Player";
        const char *mode = getenv("BLOOD_PLAYER_AUDIO");
        E.null_audio = mode && strcmp(mode, "null") == 0;
        ma_backend null_backend = ma_backend_null;
        if (ma_context_init(E.null_audio ? &null_backend : NULL, E.null_audio ? 1u : 0u, &cc, &E.ctx) != MA_SUCCESS) return false;
        E.ctx_ok = true;
    }
    ma_device_config dc = ma_device_config_init(ma_device_type_playback);
    dc.playback.format = ma_format_f32;
    dc.playback.channels = CH;
    dc.sampleRate = E.rate;                                   // 0 the first time: the device's own rate
    dc.dataCallback = on_audio;
    dc.pulse.pStreamNamePlayback = "Music";
    dc.noPreSilencedOutputBuffer = MA_TRUE;
    dc.noClip = MA_FALSE;
    if (ma_device_init(&E.ctx, &dc, &E.dev) != MA_SUCCESS) return false;
    if (!E.ring) {
        E.rate = E.dev.sampleRate;
        uint64_t frames = 1u;
        while (frames < (uint64_t)E.rate * 4u) frames *= 2u;
        E.ring = malloc(frames * CH * sizeof(float));
        if (!E.ring) { ma_device_uninit(&E.dev); return false; }
        E.mask = frames - 1u;
    }
    E.dev_ok = true;
    return true;
}
static bool device_running(void) { return E.dev_ok && ma_device_get_state(&E.dev) == ma_device_state_started; }

// ---------------------------------------------------------------- sources

static ma_result on_stream_read(ma_decoder *d, void *out, size_t n, size_t *got) {
    *got = bp_stream_read(d->pUserData, out, n);
    return *got ? MA_SUCCESS : MA_AT_END;
}
static ma_result on_stream_seek(ma_decoder *d, ma_int64 off, ma_seek_origin origin) {
    int whence = origin == ma_seek_origin_start ? 0 : origin == ma_seek_origin_current ? 1 : 2;
    return bp_stream_seek(d->pUserData, off, whence) ? MA_SUCCESS : MA_BAD_SEEK;
}

static bool is_url(const char *s) { return strncmp(s, "http://", 7u) == 0 || strncmp(s, "https://", 8u) == 0; }

// Formats miniaudio cannot decode but its MP3 sync search might mistake for MP3.
static bool needs_ffmpeg(const unsigned char *h, size_t n) {
    if (n < 12u) return false;
    if (memcmp(h + 4, "ftyp", 4u) == 0) return true;                       // mp4, m4a, alac
    if (memcmp(h, "\x1A\x45\xDF\xA3", 4u) == 0) return true;               // matroska, webm
    if (memcmp(h, "\x30\x26\xB2\x75", 4u) == 0) return true;               // wma
    if (memcmp(h, "MAC ", 4u) == 0 || memcmp(h, "wvpk", 4u) == 0) return true;
    if (memcmp(h, "DSD ", 4u) == 0 || memcmp(h, "FRM8", 4u) == 0) return true;
    if (h[0] == 0xFFu && (h[1] & 0xF6u) == 0xF0u) return true;             // adts aac
    if (memcmp(h, "OggS", 4u) == 0 && n >= 36u && memcmp(h + 28, "\x01vorbis", 7u) != 0) return true;
    return false;
}

static ma_decoder_config dec_config(void) {
    ma_decoder_config c = ma_decoder_config_init(ma_format_f32, CH, E.rate);
    c.resampling.linear.lpfOrder = 8u;
    return c;
}

static FILE *open_utf8(const char *path) {
#ifdef _WIN32
    wchar_t *w = bp_wide_path(path);
    FILE *f = w ? _wfopen(w, L"rb") : NULL;
    free(w);
    return f;
#else
    return fopen(path, "rb");
#endif
}
static ma_result dec_file(const char *path, const ma_decoder_config *c, ma_decoder *d) {
#ifdef _WIN32
    wchar_t *w = bp_wide_path(path);
    ma_result r = w ? ma_decoder_init_file_w(w, c, d) : MA_INVALID_ARGS;
    free(w);
    return r;
#else
    return ma_decoder_init_file(path, c, d);
#endif
}

static void src_close(Src *s) {
    if (s->has_dec) ma_decoder_uninit(&s->dec);
    if (s->stream) bp_stream_close(s->stream);
    if (s->child) bp_child_close(s->child);
    free(s->head);
    desc_free(&s->d);
    memset(s, 0, sizeof *s);
}

// Starts the download without waiting for it.
static void src_prefetch(Src *s, const Desc *d) {
    s->d = desc_copy(d);
    if (!s->d.src || !is_url(s->d.src)) return;
    char *nl = strchr(s->d.src, '\n');
    if (nl) *nl = '\0';
    s->stream = bp_stream_open(s->d.src, nl ? nl + 1 : "", &E.interrupt);
    if (nl) *nl = '\n';
}

static const char NEEDS_FFMPEG[] = "needs ffmpeg";

static bool src_open(Src *s, char *err, size_t cap) {
    snprintf(err, cap, "cannot decode this file");
    if (!s->d.src) return false;
    ma_decoder_config c = dec_config();
    if (is_url(s->d.src)) {
        if (!s->stream) { snprintf(err, cap, "cannot connect"); return false; }
        if (ma_decoder_init(on_stream_read, on_stream_seek, s->stream, &c, &s->dec) != MA_SUCCESS) {
            (void)bp_stream_failed(s->stream, err, cap);
            return false;
        }
        s->has_dec = s->open = true;
        return true;
    }
    FILE *f = open_utf8(s->d.src);
    if (!f) { snprintf(err, cap, "file not found or not readable"); return false; }
    unsigned char h[64];
    size_t n = fread(h, 1u, sizeof h, f);
    fclose(f);
    if (!needs_ffmpeg(h, n) && dec_file(s->d.src, &c, &s->dec) == MA_SUCCESS) {
        s->has_dec = s->open = true;
        return true;
    }
    if (!bp_ffmpeg_present()) { snprintf(err, cap, "%s", NEEDS_FFMPEG); return false; }
    s->child = bp_ffmpeg_open(s->d.src, E.rate, 0.0);
    s->head = s->child ? malloc(CHUNK * CH * sizeof(float)) : NULL;
    if (s->head) s->head_n = bp_child_read(s->child, s->head, CHUNK * CH * sizeof(float)) / (CH * sizeof(float));
    s->open = s->head_n > 0u;
    return s->open;
}

static bool src_seek(Src *s, uint64_t frame) {
    if (s->child) {
        bp_child_close(s->child);
        s->head_n = 0u;
        s->child = bp_ffmpeg_open(s->d.src, E.rate, (double)frame / (double)E.rate);
        s->cursor = frame;
        s->ended = false;
        return s->child != NULL;
    }
    // MP3 has no index of its own. Build one on the first seek so later seeks in long files are instant.
    if (!s->indexed && !s->stream) {
        s->indexed = true;
        ma_decoder_config c = dec_config();
        c.seekPointCount = 512u;
        ma_decoder_uninit(&s->dec);
        s->has_dec = dec_file(s->d.src, &c, &s->dec) == MA_SUCCESS;
        if (!s->has_dec) return false;
    }
    // ma_decoder takes the target in output frames.
    ma_result r = ma_decoder_seek_to_pcm_frame(&s->dec, frame);
    if (r != MA_SUCCESS && s->stream) {                       // interrupted mid-read: start clean over cached bytes
        ma_decoder_uninit(&s->dec);
        ma_decoder_config c = dec_config();
        s->has_dec = bp_stream_seek(s->stream, 0, 0)
            && ma_decoder_init(on_stream_read, on_stream_seek, s->stream, &c, &s->dec) == MA_SUCCESS;
        if (!s->has_dec) return false;
        r = ma_decoder_seek_to_pcm_frame(&s->dec, frame);
    }
    s->cursor = frame;
    s->ended = false;
    return r == MA_SUCCESS;
}

static uint64_t src_read(Src *s, float *out, uint64_t n) {
    ma_uint64 got = 0u;
    if (s->head_n) {
        got = s->head_n < n ? s->head_n : n;
        memcpy(out, s->head + s->head_at * CH, got * CH * sizeof(float));
        s->head_at += got;
        s->head_n -= got;
    } else if (s->child) got = bp_child_read(s->child, out, (size_t)n * CH * sizeof(float)) / (CH * sizeof(float));
    else if (s->has_dec) (void)ma_decoder_read_pcm_frames(&s->dec, out, n, &got);
    s->cursor += got;
    return got;
}

// ---------------------------------------------------------------- decode thread

static void segs_clear(void) {
    for (uint32_t i = 0u; i < E.nseg; i++) desc_free(&E.segs[i].d);
    E.nseg = 0u;
}
// Index of the segment being heard. Call locked with nseg > 0.
static uint32_t seg_audible(void) {
    uint64_t rd = atomic_load(&E.rd), skip = atomic_load(&E.skip);
    if (skip > rd) rd = skip;
    uint32_t i = 0u;
    while (i + 1u < E.nseg && E.segs[i + 1u].at <= rd) i++;
    return i;
}
static void seg_push(const Src *s) {
    bp_lock(&E.mu);
    if (E.nseg == SEGS) {
        desc_free(&E.segs[0].d);
        memmove(E.segs, E.segs + 1, (SEGS - 1u) * sizeof(Seg));
        E.nseg--;
    }
    E.segs[E.nseg++] = (Seg){ .at = atomic_load(&E.wr), .base = s->cursor, .d = desc_copy(&s->d) };
    E.source_done = false;
    bp_unlock(&E.mu);
}
static void flush(void) {
    uint64_t wr = atomic_load(&E.wr);
    atomic_store(&E.skip, wr);
    if (!device_running()) { atomic_store(&E.rd, wr); E.gain = 0.0f; }
    bp_lock(&E.mu);
    segs_clear();
    bp_unlock(&E.mu);
}
static void report(uint64_t gen, const char *err) {
    bp_lock(&E.mu);
    E.err_gen = gen;
    snprintf(E.err, sizeof E.err, "%s", err);
    E.err_ffmpeg = strcmp(err, NEEDS_FFMPEG) == 0;
    bp_unlock(&E.mu);
    bp_wake();
}
static bool interrupted(void) { return atomic_load(&E.interrupt); }

static void set_done(bool done) {
    bp_lock(&E.mu);
    E.source_done = done;
    bp_unlock(&E.mu);
}

static bool do_play(const Desc *d, uint64_t ms) {
    char err[200];
    src_close(&E.cur);
    src_close(&E.pre);
    flush();
    if (!device_open()) {
        report(d->gen, "no audio output device");
        set_done(true);
        return false;
    }
    src_prefetch(&E.cur, d);
    if (!src_open(&E.cur, err, sizeof err)) {
        if (!interrupted()) report(d->gen, err);
        src_close(&E.cur);
        set_done(true);
        return false;
    }
    if (ms) (void)src_seek(&E.cur, ms * E.rate / 1000u);
    seg_push(&E.cur);
    bp_wake();
    return true;
}

static void do_seek(uint64_t gen, uint64_t ms) {
    uint64_t frame = ms * E.rate / 1000u;
    if (E.cur.open && E.cur.d.gen == gen) {
        if (!src_seek(&E.cur, frame) && interrupted()) return;
        flush();
        seg_push(&E.cur);
        return;
    }
    // The decoder already moved past this track: open it again and queue the later one behind it.
    Desc d = { 0 };
    bp_lock(&E.mu);
    for (uint32_t i = 0u; i < E.nseg; i++) {
        if (d.src && E.segs[i].d.gen != gen && !E.next.src) E.next = desc_copy(&E.segs[i].d);
        if (!d.src && E.segs[i].d.gen == gen) d = desc_copy(&E.segs[i].d);
    }
    bp_unlock(&E.mu);
    if (d.src) (void)do_play(&d, ms);
    desc_free(&d);
}

// The queued track changed after its first samples went into the ring: take them back if none was heard.
static void unsplice(void) {
    bp_lock(&E.mu);
    uint32_t i = E.nseg ? seg_audible() : 0u;
    bool undo = E.nseg > i + 1u && E.segs[i + 1u].at > atomic_load(&E.rd) + E.rate / 5u;
    if (undo) {
        atomic_store(&E.wr, E.segs[i + 1u].at);
        for (uint32_t k = i + 1u; k < E.nseg; k++) desc_free(&E.segs[k].d);
        E.nseg = i + 1u;
    }
    bp_unlock(&E.mu);
    if (undo) src_close(&E.cur);
}

static void at_end_of_source(void) {
    char err[200] = "";
    bool bad = E.cur.stream && bp_stream_failed(E.cur.stream, err, sizeof err);
    if (bad) report(E.cur.d.gen, err);
    src_close(&E.cur);
}

static bool open_next(void) {
    Desc d = { 0 };
    bp_lock(&E.mu);
    if (E.next.src) { d = E.next; E.next = (Desc){ 0 }; }
    bp_unlock(&E.mu);
    if (!d.src) return false;
    char err[200];
    if (E.pre.d.gen != d.gen) { src_close(&E.pre); src_prefetch(&E.pre, &d); }
    E.cur = E.pre;                                            // the decoder is not initialised yet, so it can move
    memset(&E.pre, 0, sizeof E.pre);
    bool ok = src_open(&E.cur, err, sizeof err);
    if (ok) seg_push(&E.cur);
    else {
        if (!interrupted()) report(d.gen, err);
        src_close(&E.cur);
    }
    desc_free(&d);
    return ok;
}

static void device_keep(bool want) {
    if (want) {
        E.idle_ms = 0u;
        if (device_running()) return;
        if (!device_open() || ma_device_start(&E.dev) != MA_SUCCESS) {
            // Unplugged or stopped by the system: drop it and try a fresh one next round.
            if (E.dev_ok) { ma_device_uninit(&E.dev); E.dev_ok = false; }
            bp_lock(&E.mu);
            E.device_lost = true;
            bp_wait(&E.cond, &E.mu, 500u);
            bp_unlock(&E.mu);
            return;
        }
        bp_lock(&E.mu);
        E.device_lost = false;
        bp_unlock(&E.mu);
    } else if (device_running() && (E.idle_ms += 50u) > 2000u) {
        ma_device_stop(&E.dev);
    }
}

static void engine_run(void *arg) {
    (void)arg;
    static float chunk[CHUNK * CH];
    uint64_t told_seg = 0u;
    bool told_end = true;
    for (;;) {
        bp_lock(&E.mu);
        bool play = E.has_play, stop = E.has_stop, seek = E.has_seek, dirty = E.next_dirty;
        Desc d = E.play;
        uint64_t play_ms = E.play_ms, seek_ms = E.seek_ms, seek_gen = E.seek_gen, seq = E.seek_seq;
        E.has_play = E.has_stop = E.has_seek = E.next_dirty = false;
        E.play = (Desc){ 0 };
        atomic_store(&E.interrupt, false);
        bp_unlock(&E.mu);

        if (stop) { src_close(&E.cur); src_close(&E.pre); flush(); set_done(true); told_end = true; }
        if (play) { told_end = !do_play(&d, play_ms); told_seg = 0u; }
        desc_free(&d);
        if (seek && !play) { do_seek(seek_gen, seek_ms); told_end = false; }
        if (seek) {
            bp_lock(&E.mu);
            E.seek_done = seq;
            bp_unlock(&E.mu);
            bp_wake();
        }
        if (dirty) unsplice();

        bool paused = atomic_load(&E.paused);
        uint64_t rd = atomic_load(&E.rd), skip = atomic_load(&E.skip), wr = atomic_load(&E.wr);
        uint64_t heard = skip > rd ? skip : rd;
        uint64_t queued = wr - heard;
        bool wrote = false;
        if (E.dev_ok || E.ring) {
            if (!E.cur.open && !told_end) (void)open_next();
            if (E.cur.open && E.mask + 1u - (wr - rd) >= CHUNK) {
                uint64_t n = src_read(&E.cur, chunk, CHUNK);
                if (n == 0u && !interrupted()) at_end_of_source();
                for (uint64_t i = 0u; i < n; i++) memcpy(E.ring + ((wr + i) & E.mask) * CH, chunk + i * CH, CH * sizeof(float));
                atomic_store_explicit(&E.wr, wr + n, memory_order_release);
                wrote = true;
            } else if (E.cur.open && !E.pre.d.src) {
                Desc nx = { 0 };
                uint64_t at = E.cur.cursor * 1000u / E.rate;
                bp_lock(&E.mu);
                if (E.next.src && (E.cur.d.dur_ms == 0u || at + PREFETCH_MS > E.cur.d.dur_ms)) nx = desc_copy(&E.next);
                bp_unlock(&E.mu);
                if (nx.src) src_prefetch(&E.pre, &nx);
                desc_free(&nx);
            }
        }
        device_keep(!paused && (E.cur.open || queued > 0u));

        // Tell the app when a new track becomes audible and when the last one runs out.
        bp_lock(&E.mu);
        uint64_t seg_gen = E.nseg ? E.segs[seg_audible()].d.gen : 0u;
        bool ended = !E.cur.open && !E.next.src && queued == 0u && !wrote && E.nseg > 0u && !E.has_play && !E.has_seek;
        if (ended && !told_end) { E.ended_gen = seg_gen; E.source_done = true; }
        bool news = (seg_gen != told_seg) || (ended && !told_end);
        told_seg = seg_gen;
        if (ended) told_end = true;
        if (E.next.src && E.nseg > 0u && told_end && !E.has_stop) told_end = false;
        bool pending = E.has_play || E.has_stop || E.has_seek || E.next_dirty;
        if (!wrote && !pending) {
            bool active = (!paused && (E.cur.open || queued > 0u)) || device_running();
            bp_wait(&E.cond, &E.mu, active ? (paused ? 50u : 25u) : 60000u);
        }
        bp_unlock(&E.mu);
        if (news) bp_wake();
    }
}

// ---------------------------------------------------------------- app side

static void signal_engine(void) {
    if (!E.started) E.started = bp_thread(engine_run, NULL);
    bp_wake_all(&E.cond);
}

void bp_audio_play(const uint8_t *src, size_t n, uint64_t start_ms, uint64_t dur_ms, uint64_t gen) {
    bp_lock(&E.mu);
    desc_free(&E.play);
    desc_free(&E.next);
    E.play = (Desc){ .src = bp_strndup(src, n), .gen = gen, .dur_ms = dur_ms };
    E.play_ms = start_ms;
    E.has_play = true;
    E.has_seek = false;
    E.source_done = false;
    atomic_store(&E.interrupt, true);
    signal_engine();
    bp_unlock(&E.mu);
}
// The track that follows without a gap. An empty source clears it.
void bp_audio_next(const uint8_t *src, size_t n, uint64_t dur_ms, uint64_t gen) {
    bp_lock(&E.mu);
    desc_free(&E.next);
    if (n) E.next = (Desc){ .src = bp_strndup(src, n), .gen = gen, .dur_ms = dur_ms };
    E.next_dirty = true;
    signal_engine();
    bp_unlock(&E.mu);
}
void bp_audio_stop(void) {
    bp_lock(&E.mu);
    desc_free(&E.play);
    desc_free(&E.next);
    E.has_play = E.has_seek = false;
    E.has_stop = true;
    atomic_store(&E.interrupt, true);
    signal_engine();
    bp_unlock(&E.mu);
}
void bp_audio_seek(uint64_t ms, uint64_t gen, uint64_t seq) {
    bp_lock(&E.mu);
    E.seek_ms = ms;
    E.seek_gen = gen;
    E.has_seek = true;
    E.seek_seq = seq;
    atomic_store(&E.interrupt, true);
    signal_engine();
    bp_unlock(&E.mu);
}
void bp_audio_pause(uint64_t paused) {
    atomic_store(&E.paused, paused != 0u);
    bp_lock(&E.mu);
    if (E.started) bp_wake_all(&E.cond);
    bp_unlock(&E.mu);
}
void bp_audio_volume(double v) {
    if (!(v >= 0.0)) v = 0.0;
    if (v > 1.0) v = 1.0;
    atomic_store(&E.volume, (float)(v * v * v));             // cubic, so the slider feels even
}

// out: audible gen, position ms, waiting for data, last finished seek, ended gen, failed gen, device lost, sample rate, failed for want of ffmpeg
void bp_audio_status(uint64_t *out, size_t n) {
    if (n < 9u) return;
    bp_lock(&E.mu);
    uint64_t rd = atomic_load(&E.rd), skip = atomic_load(&E.skip), wr = atomic_load(&E.wr);
    uint64_t heard = skip > rd ? skip : rd;
    uint64_t gen = 0u, pos = 0u;
    if (E.nseg && E.rate) {
        const Seg *s = &E.segs[seg_audible()];
        gen = s->d.gen;
        pos = (s->base + (heard > s->at ? heard - s->at : 0u)) * 1000u / E.rate;
    }
    out[0] = gen;
    out[1] = pos;
    out[2] = !E.source_done && E.started && wr == heard && !atomic_load(&E.paused);
    out[3] = E.seek_done;
    out[4] = E.ended_gen;
    out[5] = E.err_gen;
    out[6] = E.device_lost;
    out[7] = E.rate;
    out[8] = E.err_ffmpeg;
    bp_unlock(&E.mu);
}
uint64_t bp_audio_error(uint8_t *out, size_t cap) {
    bp_lock(&E.mu);
    size_t n = strlen(E.err);
    if (n > cap) n = cap;
    memcpy(out, E.err, n);
    bp_unlock(&E.mu);
    return n;
}

// The most recent mono samples. The callback delivers in bursts, so the window slides by the clock
// inside the last burst and motion stays even at any frame rate.
uint64_t bp_audio_tap(float *out, size_t n) {
    uint64_t at = atomic_load_explicit(&E.tap_at, memory_order_acquire);
    uint64_t age = now_ns() - atomic_load_explicit(&E.tap_ns, memory_order_relaxed);
    uint64_t period = atomic_load_explicit(&E.period, memory_order_relaxed);
    if (n > TAP / 2u || E.rate == 0u) return 0u;
    uint64_t passed = age * E.rate / 1000000000uLL;
    uint64_t back = passed < period ? period - passed : 0u;
    if (back > TAP / 4u) back = TAP / 4u;
    if (at < n + back) return 0u;
    for (size_t i = 0u; i < n; i++) out[i] = atomic_load_explicit(&E.tap[(at - back - n + i) % TAP], memory_order_relaxed);
    return at;
}
