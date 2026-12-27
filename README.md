# Blood Player

A small, fast music player for Windows, Linux (Wayland) and the browser, written in [Blood](https://github.com/anomalyco/blood).

Five playlists, no library. Open or drop files and folders, or play from a Jellyfin server. A host can stream what plays
to connected clients, wherever they are.

<img src="assets/screenshot.png" width="360" alt="Blood Player playing a song from a playlist of twelve songs in twelve languages">

## Use

- Use **FILE** or **FOLDER** at the bottom, or drop files and folders onto the window. Drop on a tab, A to E, to choose a list.
- **JELLYFIN** signs in to a Jellyfin server and remembers it.
- The button after Next switches between playing in order and shuffling. Either way every track plays once. Picking a
  track yourself gives every track its turn again.
- The button after that says what happens then: the list starts over, the same track repeats, or the music stops.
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
| L | loop the playlist, loop one track, or no loop |
| Ctrl+O, Ctrl+Shift+O | open files, open a folder |
| Escape | back |

## Stream to clients

The Windows and Linux versions can stream what plays to other computers. **STREAM** at the bottom opens the page for it.

**The host** presses **HOST** and sends clients the address that **COPY** takes, such as `203.0.113.45:31005/K7QF2M`. The
last part is a code: nobody gets in without it, and it stays the same from one session to the next. Then play music as
usual.

- Clients outside your network reach you through TCP port 31005. Blood Player asks the router to open it (UPnP) and takes
  that back when you stop. If the router does not answer or refuses, forward the port to your computer by hand.
- The page then says whether the port is open. When it cannot confirm that, the port may still be: many routers do not
  let you reach your own address from inside. It checks again every 30 seconds.
- When the router does not tell your public address, Blood Player asks a public STUN server of Cloudflare or Google for
  it, as video call apps do. The server sees your address, but neither the code nor what you play. With a VPN on, it may
  be the VPN's address.
- Some providers share one address among several customers. Forwarding cannot work there. Use a VPN such as Tailscale and
  give out your address in it, followed by `:31005/` and the code.
- Your firewall may ask whether Blood Player may accept connections. It has to.
- A track starts once every client has downloaded it. The small squares beside its time are the clients: filled for
  done, empty for still downloading. Press Play to start without the ones that are missing.
- The next track is sent ahead, so it usually follows without a pause.

**Clients** enter the address and press **CONNECT**. Until they press **DISCONNECT** the host decides what plays, and only
the volume is theirs. Someone who joins in the middle of a track hears it from where the host is.

The last 20 tracks stay on the client's disk, in `~/.cache/blood-player/stream` or `%LOCALAPPDATA%\Blood Player\Stream`,
so they are not downloaded again. Tracks from a Jellyfin server work too: they pass through the host's computer, and
clients never see the server's address or token.

## Formats

The desktop versions play MP3, FLAC, WAV, AIFF and Ogg Vorbis. The browser version plays what the browser can.

Files in other formats, such as M4A, Opus or WMA, can be added, but their row says UNSUPPORTED once their turn comes,
and the player goes on to the next track. A Jellyfin server converts what the player cannot play.

## Build

Needs Linux with Blood 0.0.24 in `~/.blood`, Clang 19 or newer (the web build needs LLVM 21 or newer), and the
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
| `native/vendor/` | miniaudio, stb_vorbis and miniupnpc |
| `web/` | the browser version, with its JavaScript in `web/www` |
| `pkg/` | Blood's UI toolkit with local changes, see [pkg/VENDORED.md](pkg/VENDORED.md) |

Settings, playlists and servers are saved in `~/.config/blood-player/player.json`, in `%APPDATA%\Blood Player` on
Windows, and in the browser's local storage. Passwords are never saved. Jellyfin access tokens are, in plain text,
readable only by your user account.

## Known limits

- In the browser, picked files are gone after a reload, a page served over HTTPS cannot reach an HTTP server, and
  the Jellyfin server has to allow the page's origin.
- Streaming is not encrypted. Someone who can watch the network between host and client can read the code and the music.
- Hosting works over IPv4 only, with up to 64 clients.
- Playlist rows are painted, so screen readers do not read them. Buttons and fields are exposed.

Third-party parts: miniaudio and stb_vorbis (public domain), miniupnpc (BSD-3-Clause), Geist Mono (OFL), wgpu-native (MIT/Apache-2.0).
