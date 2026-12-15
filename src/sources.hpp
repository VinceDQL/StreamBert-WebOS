// SPDX-License-Identifier: GPL-3.0-or-later
//
// Streaming source resolver: StreamBert's src/utils/api.js PLAYER_SOURCES logic and the anime
// episode resolver (src/ipc/hianime.js), rewritten as native HTTP on the kit's transport.
//
// The Electron app embeds provider web pages in a webview and lets the page's own player run; a
// native app cannot run that page, so this resolver instead fetches the provider's page/endpoint
// and extracts the actual media URL the page would have played:
//
//   - HiAnime (anime, tagged ANIME in PLAYER_SOURCES): the ani-cli method hianime.js implements —
//     search /search?keyword=, episode list /api/theme/episode/list/{id}, servers
//     /api/theme/episode/servers?episodeId=, the ZokoAnime server's base64 data-hash embed URL, the
//     embed page's window.__P blob (base64 of JSON XOR "otaku-embed-v1") -> master .m3u8 + subtitle.
//     The resolver returns the m3u8 with its Referer; the player feeds both to AdaptiveSource.
//   - Vidnest's anime route (AniList id + episode + sub/dub) and the TMDB-id routes (VidSrc
//     vsembed, Vidfast, Vidlove, Aether, Vidrift): these providers serve a page whose stream the
//     Electron app captured with a webRequest interceptor. Natively the page itself is fetched and
//     the first .m3u8/.mp4 reference in it is taken; when a provider changes its markup the
//     resolver fails cleanly and the UI offers the next source (the "Try again" path).
//
// Everything here blocks: call on the worker pool, pass a cancellation token (Back cancels).
#pragma once

#include "tmdb.hpp"
#include "wnk/net/http.hpp"

#include <string>
#include <vector>

namespace streambert {

// The PLAYER_SOURCES rows the native app carries (downloads excluded by design).
struct PlayerSource {
    const char *id;
    const char *label;
    const char *tag;        // "ANIME" for anime-only sources, nullptr otherwise
    bool supports_anime;    // has an AniList-id anime route (Vidnest)
    bool movie_only;        // no series route (none in this set, kept for parity)
    // Builds the page/endpoint URL for a movie or an episode. Empty string: not available.
    std::string (*url)(const std::string &id, int season, int episode, int anilist_id, const char *dub);
};

const std::vector<PlayerSource> &player_sources();
const PlayerSource *find_source(const std::string &id);
const PlayerSource *default_source(bool anime);
// The next non-anime source after `current` in PLAYER_SOURCES order (getNextNonAsyncSource).
const PlayerSource *next_source(const std::string &current);

// What the resolver hands the player.
struct Stream {
    std::string url;        // .m3u8 / .mpd / direct .mp4
    bool direct = false;    // true: a plain file (FfmpegSource); false: adaptive
    std::string referer;    // Referer/Origin the stream expects, or empty
    std::string subtitle;   // a subtitle URL the provider handed out (VTT), or empty
    std::string source_label;
    std::string detail;     // resolver progress for the loading screen
};

struct StreamResult {
    bool ok = false;
    std::string error;      // one sentence for the error panel
    Stream stream;
};

// Resolves the stream for a movie (type "movie", season/episode 0) or an episode.
// For anime, `anilist_id` and the AniList season's own episode number drive the anime route;
// `tmdb_id`/title drive the HiAnime search. Falls back through the sources when `allow_fallback`.
StreamResult resolve_stream(std::shared_ptr<wnk::net::HttpTransport> http, const PlayerSource &source,
                            const std::string &type, const std::string &tmdb_id, const std::string &imdb_id,
                            int season, int episode, const std::string &title, int anilist_id,
                            int anilist_episode, const char *dub, bool allow_fallback,
                            const wnk::async::CancellationToken &t);

// The HiAnime pipeline from hianime.js on its own, so the details screen can resolve one episode.
StreamResult resolve_hianime(std::shared_ptr<wnk::net::HttpTransport> http, const std::string &title,
                             int season, int episode, const char *dub,
                             const wnk::async::CancellationToken &t);

}  // namespace streambert
