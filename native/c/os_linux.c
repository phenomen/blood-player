#define _GNU_SOURCE
#include "plat.h"
#include <curl/curl.h>
#include <dbus/dbus.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;
extern const uint8_t *const bp_font[2];
extern const size_t bp_font_len[2];

// ---------------------------------------------------------------- threads

typedef struct { bp_thread_fn fn; void *arg; } Start;
static void *thread_main(void *p) {
    Start s = *(Start *)p;
    free(p);
    s.fn(s.arg);
    return NULL;
}
bool bp_thread(bp_thread_fn fn, void *arg) {
    Start *s = malloc(sizeof *s);
    if (!s) return false;
    *s = (Start){ fn, arg };
    pthread_t t;
    if (pthread_create(&t, NULL, thread_main, s) != 0) { free(s); return false; }
    pthread_detach(t);
    return true;
}

// ---------------------------------------------------------------- HTTP (libcurl)

typedef struct {
    const bp_http_req *r;
    int status;
    int64_t length, range_total;
    bool ranges, told, stopped;
    char location[2048];
} Xfer;

static pthread_once_t curl_once = PTHREAD_ONCE_INIT;
static void curl_start(void) { curl_global_init(CURL_GLOBAL_DEFAULT); }

static bool tell_head(Xfer *x) {
    if (x->told) return true;
    x->told = true;
    int64_t total = x->status == 206 ? x->range_total : x->length;
    return x->r->on_head(x->r->ctx, x->status, total, x->ranges || x->status == 206, x->location[0] ? x->location : NULL);
}
static size_t on_header(char *p, size_t one, size_t n, void *ud) {
    (void)one;
    Xfer *x = ud;
    char line[2300];
    size_t k = n < sizeof line - 1u ? n : sizeof line - 1u;
    memcpy(line, p, k);
    while (k && (line[k - 1u] == '\r' || line[k - 1u] == '\n')) k--;
    line[k] = '\0';
    if (strncmp(line, "HTTP/", 5u) == 0) {                    // also resets after a 100 Continue
        const char *sp = strchr(line, ' ');
        x->status = sp ? atoi(sp + 1) : 0;
        x->length = x->range_total = -1;
        x->ranges = false;
    } else if (strncasecmp(line, "content-length:", 15u) == 0) {
        x->length = strtoll(line + 15, NULL, 10);
    } else if (strncasecmp(line, "accept-ranges:", 14u) == 0) {
        x->ranges = strcasestr(line, "bytes") != NULL;
    } else if (strncasecmp(line, "content-range:", 14u) == 0) {
        const char *slash = strchr(line, '/');
        if (slash && slash[1] != '*') x->range_total = strtoll(slash + 1, NULL, 10);
    } else if (strncasecmp(line, "location:", 9u) == 0) {
        const char *v = line + 9;
        while (*v == ' ') v++;
        snprintf(x->location, sizeof x->location, "%s", v);
    } else if (k == 0u && x->status >= 200) {
        if (!tell_head(x)) { x->stopped = true; return 0u; }
    }
    return n;
}
static size_t on_body(char *p, size_t one, size_t n, void *ud) {
    (void)one;
    Xfer *x = ud;
    if (!x->r->on_data(x->r->ctx, (const uint8_t *)p, n)) { x->stopped = true; return CURL_WRITEFUNC_ERROR; }
    return n;
}
static int on_progress(void *ud, curl_off_t a, curl_off_t b, curl_off_t c, curl_off_t d) {
    (void)a; (void)b; (void)c; (void)d;
    Xfer *x = ud;
    return x->r->cancelled && x->r->cancelled(x->r->ctx);
}

bool bp_http_run(const bp_http_req *r, char *err, size_t cap) {
    pthread_once(&curl_once, curl_start);
    CURL *c = curl_easy_init();
    if (!c) { snprintf(err, cap, "out of memory"); return false; }
    Xfer x = { .r = r, .length = -1, .range_total = -1 };
    struct curl_slist *hs = NULL;
    for (const char *p = r->headers; p && *p;) {
        const char *nl = strchr(p, '\n');
        size_t n = nl ? (size_t)(nl - p) : strlen(p);
        char *line = n ? bp_strndup(p, n) : NULL;
        if (line) {
            struct curl_slist *more = curl_slist_append(hs, line);
            if (more) hs = more;
            free(line);
        }
        p += n + (nl ? 1u : 0u);
    }
    curl_easy_setopt(c, CURLOPT_URL, r->url);
    curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "BloodPlayer/0.1");
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 30L);
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, hs);
    curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, on_header);
    curl_easy_setopt(c, CURLOPT_HEADERDATA, &x);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_body);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &x);
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, on_progress);
    curl_easy_setopt(c, CURLOPT_XFERINFODATA, &x);
    if (strcmp(r->method, "GET") != 0) {
        curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, r->method);
        curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)r->body_len);
        curl_easy_setopt(c, CURLOPT_POSTFIELDS, r->body_len ? (const char *)r->body : "");
    }
    char range[40];
    if (r->range_from > 0) {
        snprintf(range, sizeof range, "%lld-", (long long)r->range_from);
        curl_easy_setopt(c, CURLOPT_RANGE, range);
    }
    CURLcode rc = curl_easy_perform(c);
    bool ok = rc == CURLE_OK && !x.stopped;
    if (!ok) snprintf(err, cap, "%s", x.stopped ? "stopped" : curl_easy_strerror(rc));
    curl_slist_free_all(hs);
    curl_easy_cleanup(c);
    return ok;
}

// ---------------------------------------------------------------- ffmpeg

struct bp_child { pid_t pid; int fd; };

static bool find_ffmpeg(char *out, size_t cap) {
    const char *path = getenv("PATH");
    while (path && *path) {
        const char *colon = strchr(path, ':');
        int n = colon ? (int)(colon - path) : (int)strlen(path);
        if (n > 0 && snprintf(out, cap, "%.*s/ffmpeg", n, path) < (int)cap && access(out, X_OK) == 0) return true;
        path = colon ? colon + 1 : NULL;
    }
    return false;
}
bool bp_ffmpeg_present(void) {
    char p[4096];
    return find_ffmpeg(p, sizeof p);
}
bp_child *bp_ffmpeg_open(const char *path, uint32_t rate, double start_s) {
    char exe[4096], ss[32], ar[16];
    if (!find_ffmpeg(exe, sizeof exe)) return NULL;
    size_t n = strlen(path) + 6u;
    char *url = malloc(n);
    int fds[2];
    if (!url || pipe2(fds, O_CLOEXEC) != 0) { free(url); return NULL; }
    snprintf(url, n, "file:%s", path);
    snprintf(ss, sizeof ss, "%.3f", start_s);
    snprintf(ar, sizeof ar, "%u", rate);
    // file only: a crafted playlist must not make ffmpeg reach the network.
    char *argv[] = { exe, "-v", "quiet", "-nostdin", "-protocol_whitelist", "file", "-ss", ss, "-i", url,
                     "-map", "0:a:0", "-f", "f32le", "-ac", "2", "-ar", ar, "pipe:1", NULL };
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, fds[1], 1);
    pid_t pid;
    int rc = posix_spawn(&pid, exe, &fa, NULL, argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    free(url);
    close(fds[1]);
    bp_child *c = rc == 0 ? malloc(sizeof *c) : NULL;
    if (!c) {
        close(fds[0]);
        if (rc == 0) { kill(pid, SIGKILL); waitpid(pid, NULL, 0); }
        return NULL;
    }
    *c = (bp_child){ pid, fds[0] };
    return c;
}
size_t bp_child_read(bp_child *c, void *out, size_t n) {
    size_t got = 0u;
    while (got < n) {
        ssize_t r = read(c->fd, (char *)out + got, n - got);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        got += (size_t)r;
    }
    return got;
}
void bp_child_close(bp_child *c) {
    if (!c) return;
    close(c->fd);
    kill(c->pid, SIGKILL);
    while (waitpid(c->pid, NULL, 0) < 0 && errno == EINTR) {}
    free(c);
}

// Installing needs root and differs per distribution, so the player only names the command.
// ID comes first in os-release's order of trust, then the ancestors in ID_LIKE.
static const char *command_for(const char *id) {
    static const char *const known[][2] = {
        { "arch", "sudo pacman -S ffmpeg" },
        { "debian", "sudo apt install ffmpeg" },
        { "ubuntu", "sudo apt install ffmpeg" },
        { "fedora", "sudo dnf install ffmpeg-free" },
        { "rhel", "sudo dnf install ffmpeg-free" },
        { "suse", "sudo zypper install ffmpeg" },
        { "opensuse", "sudo zypper install ffmpeg" },
        { "alpine", "doas apk add ffmpeg" },
        { "void", "sudo xbps-install ffmpeg" },
        { "gentoo", "sudo emerge media-video/ffmpeg" },
        { "solus", "sudo eopkg install ffmpeg" },
        // Read-only or declarative systems, where the family's command would not work.
        { "steamos", "" }, { "nixos", "" }, { "opensuse-microos", "" }, { "opensuse-aeon", "" },
    };
    for (size_t i = 0u; i < sizeof known / sizeof *known; i++) if (strcmp(id, known[i][0]) == 0) return known[i][1];
    return NULL;
}
static const char *setup_command(const char *release, bool ostree) {
    char line[512], ids[2][256] = { "", "" };
    FILE *f = fopen(release, "re");
    if (!f) return "";
    while (fgets(line, sizeof line, f)) {
        int k = strncmp(line, "ID=", 3u) == 0 ? 0 : strncmp(line, "ID_LIKE=", 8u) == 0 ? 1 : -1;
        if (k < 0) continue;
        size_t n = 0u;
        for (const char *p = strchr(line, '=') + 1; *p && *p != '\n' && n < sizeof ids[k] - 1u; p++) if (*p != '"' && *p != '\'') ids[k][n++] = *p;
        ids[k][n] = '\0';
    }
    fclose(f);
    for (int k = 0; k < 2; k++) {
        char *save = NULL;
        for (char *id = strtok_r(ids[k], " ", &save); id; id = strtok_r(NULL, " ", &save)) {
            const char *c = command_for(id);
            // Image-based Fedoras have no working dnf.
            if (c && ostree) return strstr(c, " dnf ") ? "rpm-ostree install ffmpeg-free" : "";
            if (c) return c;
        }
    }
    return "";
}
uint64_t bp_setup_command(uint8_t *out, size_t cap) {
    const char *c = setup_command(access("/etc/os-release", R_OK) == 0 ? "/etc/os-release" : "/usr/lib/os-release", access("/run/ostree-booted", F_OK) == 0);
    size_t n = strlen(c);
    if (n > cap) return 0u;
    memcpy(out, c, n);
    return n;
}
bool bp_setup_can_run(void) { return false; }
bool bp_setup_install(void) { return false; }

// ---------------------------------------------------------------- file dialog (xdg-desktop-portal)

static void opt_bool(DBusMessageIter *dict, const char *key, dbus_bool_t v) {
    DBusMessageIter e, var;
    dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, NULL, &e);
    dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &key);
    dbus_message_iter_open_container(&e, DBUS_TYPE_VARIANT, "b", &var);
    dbus_message_iter_append_basic(&var, DBUS_TYPE_BOOLEAN, &v);
    dbus_message_iter_close_container(&e, &var);
    dbus_message_iter_close_container(dict, &e);
}
static void opt_str(DBusMessageIter *dict, const char *key, const char *v) {
    DBusMessageIter e, var;
    dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, NULL, &e);
    dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &key);
    dbus_message_iter_open_container(&e, DBUS_TYPE_VARIANT, "s", &var);
    dbus_message_iter_append_basic(&var, DBUS_TYPE_STRING, &v);
    dbus_message_iter_close_container(&e, &var);
    dbus_message_iter_close_container(dict, &e);
}
static void add_filter(DBusMessageIter *filters, const char *name, dbus_uint32_t kind, const char *match) {
    DBusMessageIter st, list, one;
    dbus_message_iter_open_container(filters, DBUS_TYPE_STRUCT, NULL, &st);
    dbus_message_iter_append_basic(&st, DBUS_TYPE_STRING, &name);
    dbus_message_iter_open_container(&st, DBUS_TYPE_ARRAY, "(us)", &list);
    dbus_message_iter_open_container(&list, DBUS_TYPE_STRUCT, NULL, &one);
    dbus_message_iter_append_basic(&one, DBUS_TYPE_UINT32, &kind);
    dbus_message_iter_append_basic(&one, DBUS_TYPE_STRING, &match);
    dbus_message_iter_close_container(&list, &one);
    dbus_message_iter_close_container(&st, &list);
    dbus_message_iter_close_container(filters, &st);
}

static void take_response(DBusMessage *m, uint32_t pane) {
    DBusMessageIter it, dict;
    if (!dbus_message_iter_init(m, &it) || dbus_message_iter_get_arg_type(&it) != DBUS_TYPE_UINT32) return;
    dbus_uint32_t code = 1u;
    dbus_message_iter_get_basic(&it, &code);
    if (code != 0u || !dbus_message_iter_next(&it) || dbus_message_iter_get_arg_type(&it) != DBUS_TYPE_ARRAY) return;
    bp_buf uris = { 0 };
    for (dbus_message_iter_recurse(&it, &dict); dbus_message_iter_get_arg_type(&dict) == DBUS_TYPE_DICT_ENTRY; dbus_message_iter_next(&dict)) {
        DBusMessageIter e, var, arr;
        const char *key = "";
        dbus_message_iter_recurse(&dict, &e);
        dbus_message_iter_get_basic(&e, &key);
        if (strcmp(key, "uris") != 0 || !dbus_message_iter_next(&e)) continue;
        dbus_message_iter_recurse(&e, &var);
        if (dbus_message_iter_get_arg_type(&var) != DBUS_TYPE_ARRAY) continue;
        for (dbus_message_iter_recurse(&var, &arr); dbus_message_iter_get_arg_type(&arr) == DBUS_TYPE_STRING; dbus_message_iter_next(&arr)) {
            const char *u = NULL;
            dbus_message_iter_get_basic(&arr, &u);
            bp_buf_add(&uris, u, strlen(u));
            bp_buf_add(&uris, "\n", 1u);
        }
    }
    if (uris.len && !uris.failed) ui_drop_push_uris((const char *)uris.data, uris.len, BP_DIALOG_X(pane), 0.0);
    bp_buf_free(&uris);
}

void bp_dialog_run(bool folder, uint32_t pane) {
    DBusConnection *c = dbus_bus_get_private(DBUS_BUS_SESSION, NULL);
    if (!c) { bp_dialog_finish(true); return; }
    dbus_connection_set_exit_on_disconnect(c, FALSE);
    // The reply path is known up front, so the match is in place before the portal can answer.
    char token[32], sender[128], path[256], match[512];
    snprintf(token, sizeof token, "blood%ld", (long)getpid());
    snprintf(sender, sizeof sender, "%s", dbus_bus_get_unique_name(c) + 1);
    for (char *p = sender; *p; p++) if (*p == '.') *p = '_';
    snprintf(path, sizeof path, "/org/freedesktop/portal/desktop/request/%s/%s", sender, token);
    snprintf(match, sizeof match, "type='signal',interface='org.freedesktop.portal.Request',member='Response',path='%s'", path);
    dbus_bus_add_match(c, match, NULL);

    DBusMessage *m = dbus_message_new_method_call("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
                                                  "org.freedesktop.portal.FileChooser", "OpenFile");
    const char *parent = "", *title = folder ? "Open folder" : "Open files";
    DBusMessageIter it, dict;
    dbus_message_iter_init_append(m, &it);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &parent);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &title);
    dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "{sv}", &dict);
    opt_str(&dict, "handle_token", token);
    opt_bool(&dict, "multiple", TRUE);
    opt_bool(&dict, "directory", folder);
    if (!folder) {
        DBusMessageIter e, var, filters;
        const char *key = "filters";
        dbus_message_iter_open_container(&dict, DBUS_TYPE_DICT_ENTRY, NULL, &e);
        dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &key);
        dbus_message_iter_open_container(&e, DBUS_TYPE_VARIANT, "a(sa(us))", &var);
        dbus_message_iter_open_container(&var, DBUS_TYPE_ARRAY, "(sa(us))", &filters);
        add_filter(&filters, "Audio", 1u, "audio/*");
        add_filter(&filters, "All files", 0u, "*");
        dbus_message_iter_close_container(&var, &filters);
        dbus_message_iter_close_container(&e, &var);
        dbus_message_iter_close_container(&dict, &e);
    }
    dbus_message_iter_close_container(&it, &dict);
    DBusMessage *reply = dbus_connection_send_with_reply_and_block(c, m, 25000, NULL);
    dbus_message_unref(m);
    bool failed = reply == NULL;
    if (reply) dbus_message_unref(reply);
    for (bool open = !failed; open && dbus_connection_read_write(c, -1);) {
        while ((m = dbus_connection_pop_message(c)) != NULL) {
            if (dbus_message_is_signal(m, "org.freedesktop.portal.Request", "Response") && dbus_message_has_path(m, path)) {
                take_response(m, pane);
                open = false;
            }
            dbus_message_unref(m);
        }
    }
    dbus_connection_close(c);
    dbus_connection_unref(c);
    bp_dialog_finish(failed);
}

// ---------------------------------------------------------------- files

// Where settings live, without a trailing slash. Empty when there is no home directory.
uint64_t bp_config_dir(uint8_t *out, size_t cap) {
    const char *xdg = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
    int n = xdg && xdg[0] == '/' ? snprintf((char *)out, cap, "%s/blood-player", xdg)
          : home && home[0] ? snprintf((char *)out, cap, "%s/.config/blood-player", home) : 0;
    return n > 0 && (size_t)n < cap ? (uint64_t)n : 0u;
}

// Replaces the file in one step and keeps it readable by the user alone: it holds server tokens.
uint64_t bp_save_private(const uint8_t *path_, size_t path_len, const uint8_t *data, size_t len) {
    char path[4096], tmp[4104];
    if (path_len == 0u || path_len >= sizeof path) return 0u;
    memcpy(path, path_, path_len);
    path[path_len] = '\0';
    for (char *p = path + 1; *p; p++) {
        if (*p != '/') continue;
        *p = '\0';
        (void)mkdir(path, 0700);
        *p = '/';
    }
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) return 0u;
    bool ok = fchmod(fd, 0600) == 0;
    for (size_t at = 0u; ok && at < len;) {
        ssize_t w = write(fd, data + at, len - at);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) ok = false; else at += (size_t)w;
    }
    ok = close(fd) == 0 && ok;
    if (ok) ok = rename(tmp, path) == 0;
    if (!ok) (void)unlink(tmp);
    return ok;
}

// FreeType opens fonts by path, so the embedded one is served from an anonymous file.
uint64_t bp_font_path(uint64_t bold, uint8_t *out, size_t cap) {
    size_t which = bold ? 1u : 0u, len = bp_font_len[which];
    static int fds[2] = { -1, -1 };
    int fd = fds[which];
    if (fd < 0) {
        fd = memfd_create("OpenMono.ttf", MFD_CLOEXEC);
        for (size_t at = 0u; fd >= 0 && at < len;) {
            ssize_t w = write(fd, bp_font[which] + at, len - at);
            if (w <= 0) { close(fd); fd = -1; } else at += (size_t)w;
        }
        fds[which] = fd;
    }
    int n = fd >= 0 ? snprintf((char *)out, cap, "/proc/self/fd/%d", fd) : 0;
    return n > 0 && (size_t)n < cap ? (uint64_t)n : 0u;
}

typedef struct { char *name; bool dir; } bp_entry;

size_t bp_list_dir(const char *path, bp_entry **out) {
    DIR *d = opendir(path);
    size_t n = 0u, cap = 0u;
    bp_entry *es = NULL;
    for (struct dirent *e; d && (e = readdir(d)) != NULL;) {
        if (e->d_name[0] == '.') continue;
        struct stat st;
        // Follows links to files, but not to folders: that is where cycles come from.
        if (fstatat(dirfd(d), e->d_name, &st, 0) != 0) continue;
        bool dir = S_ISDIR(st.st_mode);
        if (dir && fstatat(dirfd(d), e->d_name, &st, AT_SYMLINK_NOFOLLOW) == 0 && S_ISLNK(st.st_mode)) continue;
        if (!dir && !S_ISREG(st.st_mode)) continue;
        if (n == cap) {
            cap = cap ? cap * 2u : 64u;
            bp_entry *grown = realloc(es, cap * sizeof *es);
            if (!grown) break;
            es = grown;
        }
        char *name = strdup(e->d_name);
        if (!name) break;
        es[n++] = (bp_entry){ name, dir };
    }
    if (d) closedir(d);
    *out = es;
    return n;
}
int bp_path_kind(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) return 0;
    return S_ISDIR(st.st_mode) ? 2 : S_ISREG(st.st_mode) ? 1 : 0;
}
size_t bp_read_at(const char *path, uint64_t off, void *out, size_t n, uint64_t *size) {
    *size = 0u;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    struct stat st;
    size_t got = 0u;
    if (fd >= 0 && fstat(fd, &st) == 0 && S_ISREG(st.st_mode)) {
        *size = (uint64_t)st.st_size;
        while (got < n) {
            ssize_t r = pread(fd, (char *)out + got, n - got, (off_t)(off + got));
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) break;
            got += (size_t)r;
        }
    }
    if (fd >= 0) close(fd);
    return got;
}
// A whole file, for settings. Returns its size, and fills out only when that fits.
uint64_t bp_load(const uint8_t *path_, size_t path_len, uint8_t *out, size_t cap) {
    char *path = bp_strndup(path_, path_len);
    uint64_t size = 0u;
    if (path) (void)bp_read_at(path, 0u, out, cap, &size);
    free(path);
    return size;
}
uint64_t bp_random(void) {
    uint64_t v = 0u;
    if (getentropy(&v, sizeof v) != 0) v = (uint64_t)time(NULL) * 2654435761u ^ (uint64_t)getpid();
    return v;
}
