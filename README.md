# Blood Player

A small, fast music player for Windows, Linux (Wayland) and the browser, written in [Blood](https://github.com/anomalyco/blood).

Five playlists, no library. Open or drop files and folders, or play from a Jellyfin server.

<img src="assets/screenshot.png" width="360" alt="Blood Player playing a song from a playlist of twelve songs in twelve languages">

## Use

- Use **FILE** or **FOLDER** at the bottom, or drop files and folders onto the window. Drop on a tab, A to E, to choose a list.
- **SERVER** signs in to a Jellyfin server and remembers it.
- The button after Next switches between playing in order and shuffling. Either way every track plays once, then the
  list starts over. Picking a track yourself gives every track its turn again.
- One track plays at a time. Starting one in another list stops the first.
- A title too long for its place scrolls while its track plays.
- Click the visualizer to switch between bars and waveform.
- Drag rows to reorder them, or onto another tab to move them.
- From a shell: `blood-player song.flac ~/Music/Album`

| Key | Does |
| --- | --- |
| Space, S | play or pause, stop |
| N, P | next, previous |
| Up, Down, Page Up, Page Down, Home, End | move in the list |
| Enter, Delete | play, remove |
| Alt+Up, Alt+Down | move the track |
| Left, Right, 1 to 5 | switch playlist |
| M | send the track to the next playlist |
| Ctrl+Left, Ctrl+Right | back or forward 10 s |
| -, = | volume |
| V | visualizer |
| R | order or shuffle |
| Ctrl+O, Ctrl+Shift+O | open files, open a folder |
| Escape | back |

## Formats

MP3, FLAC, WAV and Ogg Vorbis are built in. On Windows and Linux everything else (M4A, AAC, Opus, WMA, APE, ...)
plays when `ffmpeg` is on the `PATH` or, on Windows, next to the player. The browser version plays what the browser can.

When a track needs ffmpeg and it is missing, the player offers it:

- **Windows:** INSTALL runs `winget install --id Gyan.FFmpeg` in its own window, then the track becomes playable. It is a
  download of about 260 MB.
- **Linux:** the player shows your distribution's install command and COPY puts it on the clipboard. It never runs a
  package manager itself. Once ffmpeg is there, the player notices without a restart.

LATER hides the offer until the next start. Packages of the player for a distribution should list ffmpeg as a dependency
(recommended or required), so that nobody has to see this.

## Build

Needs Linux with Blood 0.0.23 in `~/.blood`, Clang 19 or newer (the web build needs LLVM 21 or newer), and the
development files for wayland, xkbcommon, xcb, freetype, harfbuzz, fontconfig, dbus and libcurl.

```sh
tools/setup.sh            # wgpu-native and lld into .deps; add "windows" to cross-build for Windows
tools/build-linux.sh      # dist/linux/blood-player, keep libwgpu_native.so beside it
tools/build-windows.sh    # dist/windows/blood-player.exe
tools/build-web.sh        # dist/web, serve it with any static file server
blood test core
```

Pushing a version tag, such as `git tag v0.2.0 && git push origin v0.2.0`, makes GitHub Actions build all three and
publish them as a release ([release.yml](.github/workflows/release.yml)). Other pushes build nothing.

On Windows itself, `blood build app.main -o blood-player.exe` should work with Clang, the MSVC Build Tools and the
Windows SDK. That route has not been tried.

## Where things are

| Folder | Holds |
| --- | --- |
| `core/` | everything the three versions share: state, layout, drawing, tags, Jellyfin, visualizers |
| `native/` | the Windows and Linux program: audio, HTTP, dialogs and disk in C |
| `web/` | the browser version, with its JavaScript in `web/www` |
| `pkg/` | Blood's UI toolkit with local changes, see [pkg/VENDORED.md](pkg/VENDORED.md) |

Settings, playlists and servers are saved in `~/.config/blood-player/player.json`, in `%APPDATA%\Blood Player` on
Windows, and in the browser's local storage. Passwords are never saved. Jellyfin access tokens are, in plain text,
readable only by your user account.

## Known limits

- In the browser, picked files are gone after a reload, a page served over HTTPS cannot reach an HTTP server, and
  the Jellyfin server has to allow the page's origin.
- Playlist rows are painted, so screen readers do not read them. Buttons and fields are exposed.

Third-party parts: miniaudio and stb_vorbis (public domain), Open Mono (OFL), wgpu-native (MIT/Apache-2.0).
