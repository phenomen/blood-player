// Threads and locks shared by the audio, HTTP and dialog code.
#ifndef BP_PLAT_H
#define BP_PLAT_H
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef _WIN32
#include <windows.h>
typedef SRWLOCK bp_mutex;
typedef CONDITION_VARIABLE bp_cond;
#define BP_MUTEX_INIT SRWLOCK_INIT
#define BP_COND_INIT CONDITION_VARIABLE_INIT
static inline void bp_lock(bp_mutex *m) { AcquireSRWLockExclusive(m); }
static inline void bp_unlock(bp_mutex *m) { ReleaseSRWLockExclusive(m); }
static inline void bp_wait(bp_cond *c, bp_mutex *m, uint32_t ms) { (void)SleepConditionVariableSRW(c, m, ms, 0); }
static inline void bp_wake_all(bp_cond *c) { WakeAllConditionVariable(c); }
#else
#include <pthread.h>
#include <time.h>
typedef pthread_mutex_t bp_mutex;
typedef pthread_cond_t bp_cond;
#define BP_MUTEX_INIT PTHREAD_MUTEX_INITIALIZER
#define BP_COND_INIT PTHREAD_COND_INITIALIZER
static inline void bp_lock(bp_mutex *m) { pthread_mutex_lock(m); }
static inline void bp_unlock(bp_mutex *m) { pthread_mutex_unlock(m); }
static inline void bp_wait(bp_cond *c, bp_mutex *m, uint32_t ms) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += ms / 1000u;
    ts.tv_nsec += (long)(ms % 1000u) * 1000000L;
    if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
    pthread_cond_timedwait(c, m, &ts);
}
static inline void bp_wake_all(bp_cond *c) { pthread_cond_broadcast(c); }
#endif

#ifdef _WIN32
// Absolute and free of the 260 character limit. The caller frees it.
wchar_t *bp_wide_path(const char *path);
// The same without the \\?\ prefix, as people write it: absolute, with backslashes. The caller frees it.
char *bp_full_path(const char *path);
#endif

typedef void (*bp_thread_fn)(void *arg);
// Starts a detached thread. Returns false when the system refuses.
bool bp_thread(bp_thread_fn fn, void *arg);

// A growable byte buffer. `failed` is sticky, so callers check once at the end.
typedef struct { uint8_t *data; size_t len, cap; bool failed; } bp_buf;
void bp_buf_add(bp_buf *b, const void *p, size_t n);
void bp_buf_free(bp_buf *b);
char *bp_strndup(const void *p, size_t n);

// Gives the app loop a turn. Callable from any thread.
void bp_wake(void);

// ---- files ----
int bp_path_kind(const char *path);                          // 0 missing, 1 file, 2 folder
// Reads up to n bytes at off. *size gets the file's length, 0 when it cannot be opened.
size_t bp_read_at(const char *path, uint64_t off, void *out, size_t n, uint64_t *size);
bool bp_file_stamp(const char *path, uint64_t *size, uint64_t *date);    // date: when it was last written, in any unit
bool bp_file_touch(const char *path);                        // as if written now
bool bp_file_remove(const char *path);
bool bp_file_move(const char *from, const char *to);         // over what is there
FILE *bp_file_create(const char *path);                      // to write, with its folders, for this user alone
uint64_t bp_cache_dir(uint8_t *out, size_t cap);
uint64_t bp_random(void);
bool bp_song_paths(char *engine, char *models, char *songs, size_t cap);
bool bp_synth(char *engine, char *model, char *vae, char *request, char *wav, atomic_bool *cancel);
void bp_nap(uint32_t ms);

// ---- one HTTP exchange, implemented per platform ----
typedef struct {
    const char *method, *url;
    const char *headers;        // "Name: value\n" lines, may be empty
    const uint8_t *body;
    size_t body_len;
    int64_t range_from;         // sent as "Range: bytes=N-" when > 0
    void *ctx;
    // Called once when the headers are in. total is the whole resource, -1 when unknown.
    bool (*on_head)(void *ctx, int status, int64_t total, bool ranges, const char *location);
    bool (*on_data)(void *ctx, const uint8_t *p, size_t n);  // false stops the transfer
    bool (*cancelled)(void *ctx);
} bp_http_req;
// Redirects are not followed, so credentials never reach a host the user did not name.
// Returns false with a short reason in err when no complete response arrived.
bool bp_http_run(const bp_http_req *r, char *err, size_t err_cap);

// ---- a file streamed over HTTP with random access ----
typedef struct bp_stream bp_stream;
// Reads give up while *interrupt is set.
bp_stream *bp_stream_open(const char *url, const char *headers, atomic_bool *interrupt);
void bp_stream_close(bp_stream *s);
// Blocks until bytes arrive. Returns 0 at the end, on failure or when interrupted.
size_t bp_stream_read(bp_stream *s, void *out, size_t n);
bool bp_stream_seek(bp_stream *s, int64_t off, int whence);
bool bp_stream_failed(bp_stream *s, char *err, size_t cap);

// ---- files picked in a dialog land in the ui drop queue, so both take one path ----
void ui_drop_push_uris(const char *uris, size_t len, double x, double y);
void ui_drop_begin(double x, double y);
void ui_drop_push_path(const char *path, size_t len);
void ui_drop_commit(void);
#define BP_DIALOG_X(pane) (-1.0 - (double)(pane))            // negative x names a pane instead of a point
void bp_dialog_finish(bool failed);
void bp_dialog_run(bool folder, uint32_t pane);              // on its own thread, blocks until closed
#endif
