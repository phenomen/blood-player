// The Windows half of the platform layer: WinHTTP, an ffmpeg child, the file dialog, files and settings.
#define COBJMACROS
#include "plat.h"
#include <bcrypt.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <winhttp.h>

// A window program: no console opens beside it. tools/cc-windows.sh passes the same to mingw's linker.
#ifdef _MSC_VER
#pragma comment(linker, "/SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup")
#endif

extern const uint8_t *const bp_font[2];
extern const size_t bp_font_len[2];

static wchar_t *wide(const char *s, int n) {                  // n -1: NUL-terminated
    int k = MultiByteToWideChar(CP_UTF8, 0u, s, n, NULL, 0);
    wchar_t *w = malloc(((size_t)k + 1u) * sizeof *w);
    if (!w) return NULL;
    if (k > 0) (void)MultiByteToWideChar(CP_UTF8, 0u, s, n, w, k);
    w[k] = L'\0';
    return w;
}
static char *utf8(const wchar_t *w) {
    int k = WideCharToMultiByte(CP_UTF8, 0u, w, -1, NULL, 0, NULL, NULL);
    char *s = k > 0 ? malloc((size_t)k) : NULL;
    if (s) (void)WideCharToMultiByte(CP_UTF8, 0u, w, -1, s, k, NULL, NULL);
    return s;
}
// Absolute, with the prefix that lifts the 260 character limit.
wchar_t *bp_wide_path(const char *path) {
    wchar_t *w = wide(path, -1);
    if (!w) return NULL;
    DWORD n = GetFullPathNameW(w, 0u, NULL, NULL);
    wchar_t *out = n ? malloc(((size_t)n + 9u) * sizeof *out) : NULL;
    if (out) {
        wchar_t *full = out + 8;
        DWORD got = GetFullPathNameW(w, n, full, NULL);
        if (got == 0u || got >= n + 1u) { free(out); out = NULL; }
        else if (wcsncmp(full, L"\\\\?\\", 4u) == 0 || wcsncmp(full, L"\\\\.\\", 4u) == 0) memmove(out, full, ((size_t)got + 1u) * sizeof *out);
        else if (full[0] == L'\\' && full[1] == L'\\') {      // \\server\share
            memmove(out + 8, full + 2, ((size_t)got - 1u) * sizeof *out);
            memcpy(out, L"\\\\?\\UNC\\", 8u * sizeof *out);
        } else {
            memmove(out + 4, full, ((size_t)got + 1u) * sizeof *out);
            memcpy(out, L"\\\\?\\", 4u * sizeof *out);
        }
    }
    free(w);
    return out;
}

char *bp_full_path(const char *path) {
    wchar_t *w = wide(path, -1);
    DWORD n = w ? GetFullPathNameW(w, 0u, NULL, NULL) : 0u;
    wchar_t *full = n ? malloc((size_t)n * sizeof *full) : NULL;
    DWORD got = full ? GetFullPathNameW(w, n, full, NULL) : 0u;
    char *s = got && got < n ? utf8(full) : NULL;
    free(full);
    free(w);
    return s;
}

// ---------------------------------------------------------------- threads

typedef struct { bp_thread_fn fn; void *arg; } Start;
static DWORD WINAPI thread_main(void *p) {
    Start s = *(Start *)p;
    free(p);
    s.fn(s.arg);
    return 0u;
}
bool bp_thread(bp_thread_fn fn, void *arg) {
    Start *s = malloc(sizeof *s);
    if (!s) return false;
    *s = (Start){ fn, arg };
    HANDLE t = CreateThread(NULL, 0u, thread_main, s, 0u, NULL);
    if (!t) { free(s); return false; }
    CloseHandle(t);
    return true;
}

// ---------------------------------------------------------------- HTTP

static const char *http_reason(DWORD e) {
    switch (e) {
        case ERROR_WINHTTP_NAME_NOT_RESOLVED: return "Could not resolve hostname";
        case ERROR_WINHTTP_CANNOT_CONNECT: return "Could not connect to server";
        case ERROR_WINHTTP_TIMEOUT: return "Timeout was reached";
        case ERROR_WINHTTP_SECURE_FAILURE: return "The server's certificate is not trusted";
        case ERROR_WINHTTP_INVALID_URL: case ERROR_WINHTTP_UNRECOGNIZED_SCHEME: return "Not a web address";
        default: return "The connection failed";
    }
}
static bool head_text(HINTERNET q, DWORD what, wchar_t *out, DWORD chars) {
    DWORD n = chars * (DWORD)sizeof *out;
    return WinHttpQueryHeaders(q, what, WINHTTP_HEADER_NAME_BY_INDEX, out, &n, WINHTTP_NO_HEADER_INDEX) != 0;
}

static INIT_ONCE g_http_once = INIT_ONCE_STATIC_INIT;
static HINTERNET g_http;
static BOOL CALLBACK http_start(INIT_ONCE *o, void *a, void **b) {
    (void)o; (void)a; (void)b;
    g_http = WinHttpOpen(L"BloodPlayer/0.1", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0u);
    if (g_http) (void)WinHttpSetTimeouts(g_http, 10000, 10000, 30000, 30000);
    return TRUE;
}

bool bp_http_run(const bp_http_req *r, char *err, size_t cap) {
    (void)InitOnceExecuteOnce(&g_http_once, http_start, NULL, NULL);
    wchar_t host[512], *url = wide(r->url, -1), *method = wide(r->method, -1), *headers = NULL;
    HINTERNET con = NULL, q = NULL;
    bool ok = false, stopped = false;
    DWORD fault = ERROR_SUCCESS;
    URL_COMPONENTSW u = { .dwStructSize = sizeof u, .lpszHostName = host, .dwHostNameLength = 512u, .dwUrlPathLength = (DWORD)-1, .dwExtraInfoLength = (DWORD)-1 };
    if (!g_http || !url || !method || !WinHttpCrackUrl(url, 0u, 0u, &u)) goto fail;
    if (u.nScheme != INTERNET_SCHEME_HTTP && u.nScheme != INTERNET_SCHEME_HTTPS) { SetLastError(ERROR_WINHTTP_UNRECOGNIZED_SCHEME); goto fail; }
    con = WinHttpConnect(g_http, host, u.nPort, 0u);
    if (!con) goto fail;
    // The path runs on into the query, since both come from the same text.
    q = WinHttpOpenRequest(con, method, u.lpszUrlPath && *u.lpszUrlPath ? u.lpszUrlPath : L"/", NULL, WINHTTP_NO_REFERER,
                           WINHTTP_DEFAULT_ACCEPT_TYPES, u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0u);
    if (!q) goto fail;
    // No redirects, so credentials never reach a host the user did not name; and no Windows sign-in either.
    DWORD off = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
    if (!WinHttpSetOption(q, WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof off)) goto fail;
    {
        bp_buf b = { 0 };
        for (const char *p = r->headers; p && *p;) {
            const char *nl = strchr(p, '\n');
            size_t n = nl ? (size_t)(nl - p) : strlen(p);
            if (n) { bp_buf_add(&b, p, n); bp_buf_add(&b, "\r\n", 2u); }
            p += n + (nl ? 1u : 0u);
        }
        if (r->range_from > 0) {
            char range[64];
            int n = snprintf(range, sizeof range, "Range: bytes=%lld-\r\n", (long long)r->range_from);
            bp_buf_add(&b, range, (size_t)n);
        }
        bp_buf_add(&b, "", 1u);
        headers = b.failed ? NULL : wide((const char *)b.data, -1);
        bp_buf_free(&b);
        if (!headers) { SetLastError(ERROR_OUTOFMEMORY); goto fail; }
    }
    if (!WinHttpSendRequest(q, *headers ? headers : WINHTTP_NO_ADDITIONAL_HEADERS, (DWORD)-1, (void *)r->body, (DWORD)r->body_len, (DWORD)r->body_len, 0u)) goto fail;
    if (!WinHttpReceiveResponse(q, NULL)) goto fail;
    {
        wchar_t v[2048];
        DWORD status = 0u, n = sizeof status;
        (void)WinHttpQueryHeaders(q, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &n, WINHTTP_NO_HEADER_INDEX);
        int64_t total = -1;
        if (status == 206u) {
            const wchar_t *slash = head_text(q, WINHTTP_QUERY_CONTENT_RANGE, v, 2048u) ? wcschr(v, L'/') : NULL;
            if (slash && slash[1] != L'*') total = _wcstoi64(slash + 1, NULL, 10);
        } else if (head_text(q, WINHTTP_QUERY_CONTENT_LENGTH, v, 2048u)) total = _wcstoi64(v, NULL, 10);
        bool ranges = status == 206u || (head_text(q, WINHTTP_QUERY_ACCEPT_RANGES, v, 2048u) && wcsstr(v, L"bytes"));
        char *loc = head_text(q, WINHTTP_QUERY_LOCATION, v, 2048u) ? utf8(v) : NULL;
        stopped = !r->on_head(r->ctx, (int)status, total, ranges, loc);
        free(loc);
    }
    uint8_t buf[16384];
    while (!stopped) {
        if (r->cancelled && r->cancelled(r->ctx)) { stopped = true; break; }
        DWORD got = 0u;
        if (!WinHttpReadData(q, buf, sizeof buf, &got)) goto fail;
        if (got == 0u) { ok = true; break; }
        if (!r->on_data(r->ctx, buf, got)) stopped = true;
    }
    goto done;
fail:
    fault = GetLastError();
done:
    if (!ok) snprintf(err, cap, "%s", stopped ? "stopped" : http_reason(fault));
    if (q) WinHttpCloseHandle(q);
    if (con) WinHttpCloseHandle(con);
    free(headers);
    free(method);
    free(url);
    return ok;
}

// ---------------------------------------------------------------- ffmpeg

struct bp_child { HANDLE process, out; };

static bool is_file(const wchar_t *p) {
    DWORD a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
// Looks through a PATH-like list. Only absolute folders count: a relative one may be anyone's.
static bool find_in(const wchar_t *list, wchar_t *out, DWORD cap) {
    for (const wchar_t *p = list; p;) {
        const wchar_t *end = wcschr(p, L';');
        size_t k = end ? (size_t)(end - p) : wcslen(p);
        if (k >= 2u && p[0] == L'"' && p[k - 1u] == L'"') { p++; k -= 2u; }
        if (k > 2u && p[1] == L':' && k + 13u < cap) {
            memcpy(out, p, k * sizeof *p);
            wcscpy(out + k, L"\\ffmpeg.exe");
            if (is_file(out)) return true;
        }
        p = end ? end + 1 : NULL;
    }
    return false;
}
static bool find_in_registry(HKEY root, const wchar_t *key, wchar_t *out, DWORD cap) {
    DWORD size = 0u;
    if (RegGetValueW(root, key, L"Path", RRF_RT_REG_SZ, NULL, NULL, &size) != ERROR_SUCCESS) return false;
    wchar_t *list = malloc(size);
    bool found = list && RegGetValueW(root, key, L"Path", RRF_RT_REG_SZ, NULL, list, &size) == ERROR_SUCCESS && find_in(list, out, cap);
    free(list);
    return found;
}
static bool in_local_app_data(const wchar_t *rest, wchar_t *out, DWORD cap) {
    wchar_t *dir = NULL;
    bool ok = SUCCEEDED(SHGetKnownFolderPath(&FOLDERID_LocalAppData, 0u, NULL, &dir)) && wcslen(dir) + wcslen(rest) < cap;
    if (ok) { wcscpy(out, dir); wcscat(out, rest); }
    CoTaskMemFree(dir);
    // winget.exe is an app execution alias, a link only CreateProcess can follow. Its attributes still read.
    return ok && GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES;
}

// Next to the player, then PATH as this process got it, then PATH as it is now: an installer that ran since
// the player started has changed only the registry. Never the current folder.
static bool find_ffmpeg(wchar_t *out, DWORD cap) {
    DWORD n = GetModuleFileNameW(NULL, out, cap);
    wchar_t *cut = n && n < cap ? wcsrchr(out, L'\\') : NULL;
    if (cut && (size_t)(cut - out) + 12u < cap) {
        wcscpy(cut + 1, L"ffmpeg.exe");
        if (is_file(out)) return true;
    }
    DWORD len = GetEnvironmentVariableW(L"PATH", NULL, 0u);
    wchar_t *path = len ? malloc((size_t)len * sizeof *path) : NULL;
    bool found = path && GetEnvironmentVariableW(L"PATH", path, len) && find_in(path, out, cap);
    free(path);
    return found || find_in_registry(HKEY_CURRENT_USER, L"Environment", out, cap)
        || find_in_registry(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Environment", out, cap)
        || in_local_app_data(L"\\Microsoft\\WinGet\\Links\\ffmpeg.exe", out, cap);
}
bool bp_ffmpeg_present(void) {
    wchar_t p[2048];
    return find_ffmpeg(p, 2048u);
}
bp_child *bp_ffmpeg_open(const char *path, uint32_t rate, double start_s) {
    wchar_t exe[2048];
    if (!find_ffmpeg(exe, 2048u)) return NULL;
    wchar_t *file = wide(path, -1);
    size_t n = file ? wcslen(file) + wcslen(exe) + 256u : 0u;
    wchar_t *cmd = n ? malloc(n * sizeof *cmd) : NULL;
    SECURITY_ATTRIBUTES sa = { .nLength = sizeof sa, .bInheritHandle = TRUE };
    HANDLE rd = NULL, wr = NULL;
    bp_child *c = NULL;
    // A Windows file name cannot hold a quote, so quoting it is enough.
    if (!cmd || wcschr(file, L'"') || !CreatePipe(&rd, &wr, &sa, 1u << 16)) goto done;
    (void)SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0u);
    int s = (int)start_s, ms = (int)((start_s - s) * 1000.0);
    // file only: a crafted playlist must not make ffmpeg reach the network.
    _snwprintf(cmd, n, L"\"%ls\" -v quiet -nostdin -protocol_whitelist file -ss %d.%03d -i \"file:%ls\" -map 0:a:0 -f f32le -ac 2 -ar %u pipe:1",
               exe, s, ms, file, rate);
    cmd[n - 1u] = L'\0';
    SIZE_T room = 0u;
    (void)InitializeProcThreadAttributeList(NULL, 1u, 0u, &room);
    STARTUPINFOEXW si = { .StartupInfo = { .cb = sizeof si, .dwFlags = STARTF_USESTDHANDLES, .hStdOutput = wr } };
    si.lpAttributeList = malloc(room);
    PROCESS_INFORMATION pi = { 0 };
    // Only the pipe is inherited, whatever other threads have open.
    if (si.lpAttributeList && InitializeProcThreadAttributeList(si.lpAttributeList, 1u, 0u, &room)) {
        if (UpdateProcThreadAttribute(si.lpAttributeList, 0u, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &wr, sizeof wr, NULL, NULL)
            && CreateProcessW(exe, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, NULL, NULL, &si.StartupInfo, &pi)) {
            CloseHandle(pi.hThread);
            c = malloc(sizeof *c);
            if (c) { *c = (bp_child){ pi.hProcess, rd }; rd = NULL; }
            else { TerminateProcess(pi.hProcess, 1u); CloseHandle(pi.hProcess); }
        }
        DeleteProcThreadAttributeList(si.lpAttributeList);
    }
    free(si.lpAttributeList);
done:
    if (wr) CloseHandle(wr);
    if (rd) CloseHandle(rd);
    free(cmd);
    free(file);
    return c;
}
size_t bp_child_read(bp_child *c, void *out, size_t n) {
    size_t got = 0u;
    while (got < n) {
        DWORD r = 0u, want = n - got > 1u << 20 ? 1u << 20 : (DWORD)(n - got);
        if (!ReadFile(c->out, (char *)out + got, want, &r, NULL) || r == 0u) break;
        got += r;
    }
    return got;
}
void bp_child_close(bp_child *c) {
    if (!c) return;
    CloseHandle(c->out);
    (void)TerminateProcess(c->process, 1u);
    CloseHandle(c->process);
    free(c);
}

static bool find_winget(wchar_t *out, DWORD cap) { return in_local_app_data(L"\\Microsoft\\WindowsApps\\winget.exe", out, cap); }
bool bp_setup_can_run(void) {
    wchar_t p[2048];
    return find_winget(p, 2048u);
}
uint64_t bp_setup_command(uint8_t *out, size_t cap) { (void)out; (void)cap; return 0u; }

// winget runs in a console of its own, so the user sees the download, can stop it, and answers any licence question.
// Not Gyan.FFmpeg.Essentials, half the size: its manifest for 9.1 names a folder that is not in the zip.
bool bp_setup_install(void) {
    wchar_t exe[2048], cmd[2300], title[] = L"Installing ffmpeg";
    if (!find_winget(exe, 2048u)) return false;
    _snwprintf(cmd, 2300u, L"\"%ls\" install --id Gyan.FFmpeg --exact --source winget", exe);
    cmd[2299] = L'\0';
    STARTUPINFOW si = { .cb = sizeof si, .lpTitle = title };
    PROCESS_INFORMATION pi = { 0 };
    if (!CreateProcessW(exe, cmd, NULL, NULL, FALSE, CREATE_NEW_CONSOLE, NULL, NULL, &si, &pi)) return false;
    CloseHandle(pi.hThread);
    (void)WaitForSingleObject(pi.hProcess, INFINITE);
    CloseHandle(pi.hProcess);
    // winget's exit code also objects to "already installed", so ask the question that matters.
    return bp_ffmpeg_present();
}

// ---------------------------------------------------------------- file dialog

void bp_dialog_run(bool folder, uint32_t pane) {
    bool failed = true;
    if (FAILED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) { bp_dialog_finish(true); return; }
    IFileOpenDialog *d = NULL;
    if (SUCCEEDED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOpenDialog, (void **)&d))) {
        static const COMDLG_FILTERSPEC types[] = {
            { L"Audio", L"*.mp3;*.flac;*.ogg;*.oga;*.opus;*.wav;*.m4a;*.m4b;*.mp4;*.aac;*.aif;*.aiff;*.wma;*.ape;*.wv;*.mka;*.webm;*.mpc;*.tta;*.dsf;*.dff;*.ac3" },
            { L"All files", L"*.*" },
        };
        FILEOPENDIALOGOPTIONS o = 0u;
        (void)IFileOpenDialog_GetOptions(d, &o);
        (void)IFileOpenDialog_SetOptions(d, o | FOS_ALLOWMULTISELECT | FOS_FORCEFILESYSTEM | (folder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST));
        if (!folder) (void)IFileOpenDialog_SetFileTypes(d, 2u, types);
        // Owned by the player's window, so it stays in front and focus returns there.
        HWND owner = GetForegroundWindow();
        DWORD pid = 0u;
        if (owner) (void)GetWindowThreadProcessId(owner, &pid);
        HRESULT hr = IFileOpenDialog_Show(d, pid == GetCurrentProcessId() ? owner : NULL);
        failed = FAILED(hr) && hr != HRESULT_FROM_WIN32(ERROR_CANCELLED);
        IShellItemArray *items = NULL;
        if (SUCCEEDED(hr) && SUCCEEDED(IFileOpenDialog_GetResults(d, &items))) {
            DWORD count = 0u;
            (void)IShellItemArray_GetCount(items, &count);
            ui_drop_begin(BP_DIALOG_X(pane), 0.0);
            for (DWORD i = 0u; i < count; i++) {
                IShellItem *it = NULL;
                wchar_t *w = NULL;
                if (SUCCEEDED(IShellItemArray_GetItemAt(items, i, &it))) {
                    if (SUCCEEDED(IShellItem_GetDisplayName(it, SIGDN_FILESYSPATH, &w))) {
                        char *s = utf8(w);
                        if (s) ui_drop_push_path(s, strlen(s));
                        free(s);
                        CoTaskMemFree(w);
                    }
                    IShellItem_Release(it);
                }
            }
            ui_drop_commit();
            IShellItemArray_Release(items);
        }
        IFileOpenDialog_Release(d);
    }
    CoUninitialize();
    bp_dialog_finish(failed);
}

// ---------------------------------------------------------------- files

typedef struct { char *name; bool dir; } bp_entry;

size_t bp_list_dir(const char *path, bp_entry **out) {
    size_t n = 0u, cap = 0u;
    bp_entry *es = NULL;
    *out = NULL;
    wchar_t *dir = bp_wide_path(path);
    size_t k = dir ? wcslen(dir) : 0u;
    wchar_t *glob = k ? malloc((k + 3u) * sizeof *glob) : NULL;
    if (glob) {
        memcpy(glob, dir, k * sizeof *glob);
        if (glob[k - 1u] != L'\\') glob[k++] = L'\\';
        glob[k] = L'*';
        glob[k + 1u] = L'\0';
        WIN32_FIND_DATAW f;
        HANDLE h = FindFirstFileExW(glob, FindExInfoBasic, &f, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                bool sub = (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0u;
                if (f.cFileName[0] == L'.' || (f.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM))) continue;
                // Folder links are where cycles come from. Cloud files are reparse points too, and are fine.
                if (sub && (f.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && (f.dwReserved0 == IO_REPARSE_TAG_SYMLINK || f.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT)) continue;
                if (n == cap) {
                    cap = cap ? cap * 2u : 64u;
                    bp_entry *grown = realloc(es, cap * sizeof *es);
                    if (!grown) break;
                    es = grown;
                }
                char *name = utf8(f.cFileName);
                if (!name) break;
                es[n++] = (bp_entry){ name, sub };
            } while (FindNextFileW(h, &f));
            FindClose(h);
        }
    }
    free(glob);
    free(dir);
    *out = es;
    return n;
}
int bp_path_kind(const char *path) {
    wchar_t *w = bp_wide_path(path);
    DWORD a = w ? GetFileAttributesW(w) : INVALID_FILE_ATTRIBUTES;
    free(w);
    return a == INVALID_FILE_ATTRIBUTES ? 0 : a & FILE_ATTRIBUTE_DIRECTORY ? 2 : 1;
}
size_t bp_read_at(const char *path, uint64_t off, void *out, size_t n, uint64_t *size) {
    *size = 0u;
    wchar_t *w = bp_wide_path(path);
    HANDLE h = w ? CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL) : INVALID_HANDLE_VALUE;
    free(w);
    if (h == INVALID_HANDLE_VALUE) return 0u;
    LARGE_INTEGER len, at = { .QuadPart = (LONGLONG)off };
    size_t got = 0u;
    if (GetFileSizeEx(h, &len)) *size = (uint64_t)len.QuadPart;
    if (SetFilePointerEx(h, at, NULL, FILE_BEGIN)) {
        while (got < n) {
            DWORD r = 0u, want = n - got > 1u << 20 ? 1u << 20 : (DWORD)(n - got);
            if (!ReadFile(h, (char *)out + got, want, &r, NULL) || r == 0u) break;
            got += r;
        }
    }
    CloseHandle(h);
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

// Writes beside the target and swaps it in one step.
static bool replace_file(const wchar_t *path, const uint8_t *data, size_t len) {
    size_t k = wcslen(path);
    wchar_t *tmp = malloc((k + 5u) * sizeof *tmp);
    if (!tmp) return false;
    memcpy(tmp, path, k * sizeof *tmp);
    wcscpy(tmp + k, L".tmp");
    HANDLE h = CreateFileW(tmp, GENERIC_WRITE, 0u, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    bool ok = h != INVALID_HANDLE_VALUE;
    for (size_t at = 0u; ok && at < len;) {
        DWORD w = 0u, want = len - at > 1u << 20 ? 1u << 20 : (DWORD)(len - at);
        ok = WriteFile(h, data + at, want, &w, NULL) && w > 0u;
        at += w;
    }
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    if (ok) ok = MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
    if (!ok) (void)DeleteFileW(tmp);
    free(tmp);
    return ok;
}
static uint64_t folder_of(const KNOWNFOLDERID *id, uint8_t *out, size_t cap) {
    wchar_t *w = NULL;
    int n = 0;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_CREATE, NULL, &w))) {
        char *s = utf8(w);
        if (s) n = snprintf((char *)out, cap, "%s\\Blood Player", s);
        free(s);
    }
    CoTaskMemFree(w);
    return n > 0 && (size_t)n < cap ? (uint64_t)n : 0u;
}
uint64_t bp_config_dir(uint8_t *out, size_t cap) { return folder_of(&FOLDERID_RoamingAppData, out, cap); }

// Only the user can read their own AppData, which matters here: the file holds server tokens.
uint64_t bp_save_private(const uint8_t *path_, size_t path_len, const uint8_t *data, size_t len) {
    char *path = bp_strndup(path_, path_len);
    wchar_t *w = path ? bp_wide_path(path) : NULL;
    bool ok = false;
    wchar_t *cut = w ? wcsrchr(w, L'\\') : NULL;
    if (cut) {
        *cut = L'\0';
        (void)CreateDirectoryW(w, NULL);
        *cut = L'\\';
        ok = replace_file(w, data, len);
    }
    free(w);
    free(path);
    return ok;
}
// DirectWrite opens fonts by path, so the embedded one is kept in the local app folder.
uint64_t bp_font_path(uint64_t bold, uint8_t *out, size_t cap) {
    size_t which = bold ? 1u : 0u, len = bp_font_len[which];
    uint64_t n = folder_of(&FOLDERID_LocalAppData, out, cap);
    if (n == 0u) return 0u;
    int k = snprintf((char *)out + n, cap - n, "\\OpenMono-%s.ttf", which ? "Bold" : "Regular");
    if (k <= 0 || (size_t)k >= cap - n) return 0u;
    n += (uint64_t)k;
    uint8_t *old = malloc(len);
    uint64_t size = 0u;
    bool same = old && bp_read_at((const char *)out, 0u, old, len, &size) == len && size == len && memcmp(old, bp_font[which], len) == 0;
    free(old);
    return same || bp_save_private(out, n, bp_font[which], len) ? n : 0u;
}
uint64_t bp_random(void) {
    uint64_t v = 0u;
    if (BCryptGenRandom(NULL, (PUCHAR)&v, sizeof v, BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) v = GetTickCount64() * 2654435761u ^ GetCurrentProcessId();
    return v;
}
