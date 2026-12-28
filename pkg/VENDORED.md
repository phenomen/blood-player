# Vendored toolkit

`pkg/ui`, `pkg/abi`, `pkg/color`, `pkg/gpu` and `pkg/motion` are copies of Blood's own packages, from
github.com/anomalyco/blood at v0.0.24, without tests, simulators, examples and the Android and iOS hosts. They keep
Blood's licence (`pkg/LICENSE`).

They live here because Blood refuses project-local headers (wgpu-native) for fetched packages. Workspace
packages are not checked that way, so review changes under `pkg/` like your own code.

Changes from upstream:

| File | Change |
| --- | --- |
| `ui/field/field.blood` | Preserve line breaks in the desktop lyrics editor |
| `ui/drop.h`, `ui/drop.c` | New: file drops and dialog results, handed to the player as paths |
| `ui/linux/wayland_linux.c` | Accepts file drags and reports hover |
| `ui/linux/text_linux.c` | Finds an installed font for scripts the first two lack, and shapes each stretch in its own direction |
| `ui/win/shell_win.c` | Handles `WM_DROPFILES`, gives windows the program's icon |
| `ui/win/text_win.c`, `ui/win/d3d12_win.c`, `ui/win/ui_win.h` | Clears and uploads only the glyph atlas rows in use, which saves about 40 MB of RAM |
| `ui/package.blood`, other `package.blood` | Lists the new files, drops the test packages |
| `ui/web/surface.blood` | `Surface.invalidate` |
| `ui/slab/slab.blood`, `ui/slab/field.blood` | Optional text selection background for single-line fields |
| `ui/web/js/host.js` | Key mapping hook, frame hooks, Canvas 2D option, password fields and names for painted controls |
| `ui/web/js/window.js` | Access to raw state |
| `ui/web/js/render.js` | Geist Mono, Canvas 2D choice |
