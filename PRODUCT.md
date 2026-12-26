# Product

<!-- impeccable:product-schema 1 -->

## Platform

web

The value above is the closest one Impeccable offers. The same interface ships as a native program for Windows and
Linux (Wayland only) and as a WebAssembly page. It follows no operating system's own look.

## Users

People who keep music in folders or on a Jellyfin server and want a player, not a library. It sits in a corner of the
screen while they do something else.

Game masters who play music at a tabletop game, and their players, who listen to it from their own computers.

## Product Purpose

A native, minimalist music player: fast to start, small on screen, nothing to maintain.

## Positioning

Local folders and a Jellyfin server play side by side in two plain playlists, with nothing to import, scan or organize.

## Operating Context

- Music arrives by opening or dropping files and folders, from the command line, or from a Jellyfin server.
- The window is small and usually not the one in use, so it is read at a glance.
- Everyday actions have a key as well as a button.

## Capabilities and Constraints

- **Playlists:** five, A to E, shown as tabs in a compact window laid out like Winamp. One track plays at a time, whichever
  list it is in.
- **Order:** a button switches between playing in order and shuffling. Either way each track plays once. Picking a track by
  hand gives every track its turn again.
- **Loop:** the next button chooses what happens after the last track: the playlist again (the default), or silence. Its
  third setting repeats one track.
- **Streaming (Windows and Linux):** a GM hosts on port 31005, players connect with an address and a code. A track starts
  when all players have downloaded it, or when the GM presses Play. A connected player has the volume and DISCONNECT,
  nothing else.
- **Formats:** MP3, FLAC, WAV, AIFF and Ogg Vorbis on Windows and Linux. The browser version plays what the browser can.
  Tracks in other formats say UNSUPPORTED in the playlist and are skipped.
- **Browser limits:** picked files are gone after a reload, and the Jellyfin server has to allow the page's origin.
- **Passwords** are never saved. Jellyfin access tokens are.
- **Not confirmed:** there is no equalizer, because the brief asks for minimal.

## Brand Commitments

- The name is Blood Player.
- It wears Blood's near-black and red, but not its logo or typeface. The font is Geist Mono. [DESIGN.md](DESIGN.md) says
  how they are used.

## Evidence on Hand

- [README.md](README.md) describes features, keys, formats and known limits.
- There are no testimonials, user numbers, benchmarks or press. Do not invent any.

## Product Principles

1. **A player, not a library.** Nothing to import, scan, tag or organize.
2. **Small on purpose.** A new feature has to fit the compact window.
3. **Folders and servers are equals.** Both feed the same five playlists.
4. **The music keeps going.** Lists repeat unless told not to, and a track that fails is skipped.
