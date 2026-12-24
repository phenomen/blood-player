// OS file drop (local addition to vendored Blood `ui`, see pkg/VENDORED.md).
// Shells push absolute paths and hover points; the app takes them on its own turn.
#ifndef BLOOD_UI_DROP_H
#define BLOOD_UI_DROP_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

// Posted to the app loop so it takes a turn after a drop or a hover change. The scene ignores it.
#define UI_EV_DROP 90u

// `uris` is a text/uri-list. Only local file:// entries are kept, percent-decoded.
void ui_drop_push_uris(const char *uris, size_t len, double x, double y);
// One absolute UTF-8 path; call begin first and commit last.
void ui_drop_begin(double x, double y);
void ui_drop_push_path(const char *path, size_t len);
void ui_drop_commit(void);
// Returns true when the hover state changed.
bool ui_drop_hover(bool over, double x, double y);

// App side. Points are in window points from the top left.
uint64_t blood_ui_drop_len(void);                         // bytes queued, 0 when none
uint64_t blood_ui_drop_take(uint8_t *out, uint64_t cap);  // NUL separated paths
double   blood_ui_drop_x(void);                           // where the queued drop landed
double   blood_ui_drop_y(void);
double   blood_ui_drop_hover_x(void);                     // negative when nothing hovers
double   blood_ui_drop_hover_y(void);
#endif
