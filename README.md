# StreamBert WebOS

A **native webOS TV app** (C++17 / SDL2 / OpenGL ES 2) that replicates the streaming
UI and behaviour of [truelockmc/streambert](https://github.com/truelockmc/streambert)
on LG TVs — with every download feature removed and full remote-control (D-pad) support.

Built on [Native-Webos/webos-native-app-kit](https://github.com/Native-Webos/webos-native-app-kit).
Not a WebView, Electron or Node app: one native binary packaged as a webOS IPK.

Package id: `org.streambert.webos` · License: GPL-3.0-or-later

## Features

- **Setup** — first-launch TMDB API key entry with the TV on-screen keyboard, stored in `SecretStore`
- **Home** — trending hero + poster rails (popular movies / TV / anime from TMDB + AniList)
- **Search** — TMDB multi-search + AniList, paged, cancellable on Back
- **Details** — movie/TV/anime pages: overview, rating, cast modal, trailer modal, seasons & episodes
- **Streaming** — real source resolution (VidSrc / videasy / 2Embed / vidking, HiAnime+AllManga for anime)
  with fallback chain, done in native HTTP on a worker pool; HLS/DASH/mp4 playback via the kit's player
  (Starfish/NDL auto-backend)
- **Library** — watch history, watchlist and continue-watching in DB8
- **Settings** — theme, language, API key, source & playback preferences
- **Subtitles** — audio and subtitle track menus; tracks come from the stream itself (no downloads)

There is **no download feature anywhere** by design.

## Remote control

| Key | Action |
|---|---|
| D-pad / left stick | move focus (sidebar, rails, grids, player controls) |
| OK / A (Enter) | confirm, open, play |
| B (Back/Escape) | back — hides player controls first, exits the app on second press at root |
| Start | play / pause |

## Building

Requires the [webOS NDK](https://github.com/openlgtv/buildroot-nc4/releases)
(`arm-webos-linux-gnueabi_sdk-buildroot`, run its `relocate-sdk.sh` after extracting)
and the native app kit checked out next to this folder (or `WNK_KIT_DIR` pointing at it).

```sh
./build.sh webos      # cross-build + package: build/webos-release/dist/*.ipk
./build.sh install    # install the newest IPK on the TV (ares-cli configured)
./build.sh launch     # start it on the TV
./build.sh host       # host debug build + smoke test (SDL offscreen)
./build.sh run        # run on the desktop (arrow keys, Enter, Escape)
```

FFmpeg and SDL-webOS are built automatically by the kit at configure time
(cached under `~/.cache/wnk` and the build tree).

## CI

`.github/workflows/main.yml` builds the ARM IPK on every push to `streambert-webos/**`
(or manually via *Run workflow*). The IPK lands in the run's artifacts as
`streambert-webos-ipk`.

## Installing the IPK

```sh
ares-install org.streambert.webos_*.ipk
```

with the TV set as the target device in ares-cli (`ares-setup-device`).
