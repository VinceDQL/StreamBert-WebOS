// SPDX-License-Identifier: GPL-3.0-or-later
//
// Streaming source resolver (see sources.hpp).
#include "sources.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace streambert {

namespace {

using nlohmann::json;


// StreamBert's browser-like requests: providers reject unknown clients.
const char *kUserAgent =
    "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/124.0.0.0 Safari/537.36";
const char *kHianimeBase = "https://hianime.at";
// hianime.js OBFUSCATION_KEY and SERVER_NAME.
const char *kObfuscationKey = "otaku-embed-v1";
const char *kServerName = "ZokoAnime";

struct Http {
    std::shared_ptr<wnk::net::HttpTransport> http;
    const wnk::async::CancellationToken &t;

    bool get(const std::string &url, const std::vector<std::pair<std::string, std::string>> &headers,
             std::string *body, std::string *err, long *status = nullptr) const {
        if (!http) {
            *err = "No usable HTTP stack on this TV.";
            return false;
        }
        wnk::net::HttpRequest req;
        req.url = url;
        req.headers.emplace_back("Accept", "text/html,application/json,*/*");
        for (const auto &h : headers) req.headers.emplace_back(h);
        req.timeout_ms = 20000;
        req.max_response_bytes = 5u << 20;  // scraped pages are never larger (hianime.js MAX_TEXT_BYTES)
        const wnk::net::HttpResponse res = http->perform(req, t);
        if (status != nullptr) *status = res.status;
        if (res.error != wnk::net::NetError::None) {
            *err = res.error == wnk::net::NetError::Cancelled ? "cancelled" : wnk::net::error_name(res.error);
            return false;
        }
        if (res.status < 200 || res.status >= 300) {
            char s[32];
            std::snprintf(s, sizeof s, "HTTP %ld", res.status);
            *err = s;
            return false;
        }
        *body = std::move(res.body);
        return true;
    }
};

// Fetches a URL with a browser UA and optional Referer, returning the final URL too (redirects).
bool fetch_page(const Http &http, const std::string &url, const std::string &referer, std::string *body,
                std::string *err) {
    std::vector<std::pair<std::string, std::string>> headers;
    headers.emplace_back("User-Agent", kUserAgent);
    if (!referer.empty()) {
        headers.emplace_back("Referer", referer);
        // Origin from the referer.
        const std::string scheme = referer.substr(0, referer.find("://") + 3);
        const std::string rest = referer.substr(scheme.size());
        const std::string host = rest.substr(0, rest.find_first_of('/'));
        headers.emplace_back("Origin", scheme + host);
    }
    return http.get(url, headers, body, err);
}

// Finds the first stream reference in an HTML/JSON page. Providers embed their player source in
// script; the Electron app caught the network request instead. We take the first .m3u8 / .mp4 /
// .mpd URL literal, un-escaping JSON backslashes.
bool extract_stream_url(const std::string &page, std::string *out) {
    static const char *kExt[] = {".m3u8", ".mpd", ".mp4"};
    for (const char *ext : kExt) {
        size_t pos = 0;
        while ((pos = page.find(ext, pos)) != std::string::npos) {
            const size_t end = pos + std::strlen(ext);
            const size_t begin = page.find_last_of("\"' \t\r\n({[,;", pos);
            if (begin == std::string::npos) {
                pos = end;
                continue;
            }
            std::string url = page.substr(begin + 1, end - begin - 1);
            // Trim URL-legal trailing characters that belong to the literal's end.
            while (!url.empty() && (url.back() == '\\' || url.back() == '"' || url.back() == '\'')) url.pop_back();
            // JSON-escaped: \/ and \\ in the literal.
            std::string clean;
            clean.reserve(url.size());
            for (size_t i = 0; i < url.size(); ++i) {
                if (url[i] == '\\' && i + 1 < url.size()) {
                    ++i;
                }
                clean.push_back(url[i]);
            }
            if (clean.rfind("http://", 0) == 0 || clean.rfind("https://", 0) == 0) {
                *out = clean;
                return true;
            }
            // Provider-relative path (e.g. /playlist.m3u8): keep the whole literal; the caller
            // resolves it against the page URL.
            if (!clean.empty() && clean[0] == '/') {
                *out = clean;
                return true;
            }
            pos = end;
        }
    }
    return false;
}

std::string resolve_relative(const std::string &base, const std::string &ref) {
    if (ref.rfind("http://", 0) == 0 || ref.rfind("https://", 0) == 0) return ref;
    if (ref.empty() || ref[0] != '/') return ref;
    const std::string scheme_end = "://";
    const size_t se = base.find(scheme_end);
    if (se == std::string::npos) return ref;
    const size_t host_end = base.find('/', se + scheme_end.size());
    return host_end == std::string::npos ? base + ref : base.substr(0, host_end) + ref;
}

std::string sanitize_title(std::string title) {
    // hianime.js sanitizeTitle: lowercase, non-alphanumerics collapse to single spaces, trimmed.
    std::string out;
    bool space = false;
    for (const char c : title) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (std::isalnum(u) != 0) {
            out.push_back(static_cast<char>(std::tolower(u)));
            space = false;
        } else if (!space && !out.empty()) {
            out.push_back(' ');
            space = true;
        }
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

// base64 decode (standard alphabet, padding tolerated).
bool b64_decode(const std::string &in, std::string *out) {
    static const char *kAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    int8_t table[256];
    std::memset(table, -1, sizeof table);
    for (int i = 0; i < 64; ++i) table[static_cast<uint8_t>(kAlphabet[i])] = static_cast<int8_t>(i);
    out->clear();
    out->reserve(in.size() / 4 * 3);
    uint32_t acc = 0;
    int bits = 0;
    for (const char c : in) {
        if (c == '=' || c == '\n' || c == '\r') continue;
        const int8_t v = table[static_cast<uint8_t>(c)];
        if (v < 0) return false;
        acc = (acc << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out->push_back(static_cast<char>((acc >> bits) & 0xFF));
        }
    }
    return true;
}

// XOR of the bytes with the repeating key (hianime.js deobfuscateBlob).
std::string xor_key(const std::string &data, const std::string &key) {
    std::string out;
    out.reserve(data.size());
    for (size_t i = 0; i < data.size(); ++i) out.push_back(static_cast<char>(data[i] ^ key[i % key.size()]));
    return out;
}

std::string str_or(const json &j, const char *key, const char *fallback = "") {
    const auto it = j.find(key);
    return it != j.end() && it->is_string() ? it->get<std::string>() : fallback;
}

// ── HiAnime pipeline (hianime.js steps 1-6) ─────────────────────────────────

bool hianime_search(const Http &http, const std::string &title, std::string *show_id, std::string *show_title,
                    std::string *err) {
    std::string encoded;
    for (const char c : title) {
        if (std::isalnum(static_cast<unsigned char>(c)) != 0) {
            encoded.push_back(c);
        } else {
            char buf[8];
            std::snprintf(buf, sizeof buf, "%%%02X", static_cast<unsigned char>(c));
            encoded += buf;
        }
    }
    std::string page;
    if (!fetch_page(http, std::string(kHianimeBase) + "/search?keyword=" + encoded, "", &page, err)) return false;
    // The site's SSR markup carries entries as <a href="/watch/<slug>"><h3 class="film-name">Title</h3>.
    const std::string marker = "film-name";
    size_t pos = page.find(marker);
    if (pos == std::string::npos) {
        *err = "no results for: " + title;
        return false;
    }
    // Walk backwards to the entry's href.
    const size_t href_end = page.rfind("href=\"", pos);
    if (href_end == std::string::npos) {
        *err = "no results for: " + title;
        return false;
    }
    const size_t href_start = href_end + 6;
    const size_t href_close = page.find('"', href_start);
    if (href_close == std::string::npos) {
        *err = "no results for: " + title;
        return false;
    }
    std::string href = page.substr(href_start, href_close - href_start);
    // "/watch/<slug>": the numeric id trails after the last '-'.
    const size_t last_dash = href.find_last_of('-');
    if (last_dash == std::string::npos || last_dash + 1 >= href.size()) {
        *err = "no results for: " + title;
        return false;
    }
    std::string id = href.substr(last_dash + 1);
    if (id.find('?') != std::string::npos) id = id.substr(0, id.find('?'));
    if (id.find('&') != std::string::npos) id = id.substr(0, id.find('&'));
    bool numeric = !id.empty();
    for (const char c : id) numeric = numeric && std::isdigit(static_cast<unsigned char>(c)) != 0;
    if (!numeric) {
        *err = "no results for: " + title;
        return false;
    }
    // The display title sits inside the film-name element's first tag.
    size_t name_start = page.find('>', pos + marker.size());
    if (name_start == std::string::npos) {
        *show_title = title;
    } else {
        const size_t name_end = page.find('<', name_start + 1);
        *show_title = name_end == std::string::npos ? title
                                                    : page.substr(name_start + 1, name_end - name_start - 1);
    }
    *show_id = id;
    return true;
}

bool hianime_episodes(const Http &http, const std::string &show_id, std::vector<std::pair<std::string, std::string>> *out,
                      std::string *err) {
    const std::string url = std::string(kHianimeBase) + "/api/theme/episode/list/" + show_id;
    std::vector<std::pair<std::string, std::string>> headers{{"Referer", kHianimeBase}, {"User-Agent", kUserAgent}};
    std::string body;
    if (!http.get(url, headers, &body, err)) return false;
    const json j = json::parse(body, nullptr, false);
    if (j.is_discarded() || !j.is_object()) {
        *err = "unreadable episode list";
        return false;
    }
    const auto items = j.find("html");
    std::string html = items != j.end() && items->is_string() ? items->get<std::string>() : body;
    // Each episode: data-id="<episodeId>" data-number="<number>".
    size_t pos = 0;
    while ((pos = html.find("data-number=\"", pos)) != std::string::npos) {
        const size_t num_start = pos + 13;
        const size_t num_end = html.find('"', num_start);
        if (num_end == std::string::npos) break;
        const size_t id_marker = html.find("data-id=\"", num_end);
        if (id_marker == std::string::npos) break;
        const size_t id_start = id_marker + 9;
        const size_t id_end = html.find('"', id_start);
        if (id_end == std::string::npos) break;
        out->emplace_back(html.substr(num_start, num_end - num_start), html.substr(id_start, id_end - id_start));
        pos = id_end;
    }
    return !out->empty();
}

bool hianime_servers(const Http &http, const std::string &episode_id, const char *dub, std::string *embed_url,
                     std::string *err) {
    const std::string url =
        std::string(kHianimeBase) + "/api/theme/episode/servers?episodeId=" + episode_id;
    std::vector<std::pair<std::string, std::string>> headers{{"Referer", kHianimeBase}, {"User-Agent", kUserAgent}};
    std::string body;
    if (!http.get(url, headers, &body, err)) return false;
    const json j = json::parse(body, nullptr, false);
    if (j.is_discarded() || !j.is_object()) {
        *err = "unreadable server list";
        return false;
    }
    // The server list arrives as SSR HTML with one <div class="server-item" data-server-id=".."
    // data-type="sub|dub" data-hash="<base64 embed url>"> per server; pick ZokoAnime first, then
    // the first server of the wanted type.
    std::string html = body;
    const auto items = j.find("html");
    if (items != j.end() && items->is_string()) html = items->get<std::string>();
    const std::string want_type = dub;
    std::string best_type, best_hash, any_type, any_hash;
    size_t pos = 0;
    while ((pos = html.find("data-hash=\"", pos)) != std::string::npos) {
        const size_t hash_start = pos + 11;
        const size_t hash_end = html.find('"', hash_start);
        if (hash_end == std::string::npos) break;
        const std::string hash = html.substr(hash_start, hash_end - hash_start);
        // The type attribute precedes the hash in each item block; find the nearest one before.
        const size_t type_marker = html.rfind("data-type=\"", pos);
        std::string type = "sub";
        if (type_marker != std::string::npos && pos - type_marker < 400) {
            const size_t ts = type_marker + 11;
            const size_t te = html.find('"', ts);
            if (te != std::string::npos) type = html.substr(ts, te - ts);
        }
        // The server name is in the block too; prefer ZokoAnime but keep any.
        const size_t name_end = html.find("data-server-id", hash_end);
        const bool zoko = html.find(kServerName, hash_end) < name_end;
        if (type == want_type) {
            if (zoko || best_hash.empty()) {
                best_hash = hash;
                best_type = type;
            }
        } else if (any_hash.empty()) {
            any_hash = hash;
            any_type = type;
        }
        pos = hash_end;
    }
    const std::string &chosen = !best_hash.empty() ? best_hash : any_hash;
    if (chosen.empty()) {
        *err = "no stream servers answered";
        return false;
    }
    std::string decoded;
    if (!b64_decode(chosen, &decoded)) {
        *err = "unreadable server entry";
        return false;
    }
    *embed_url = decoded;
    return true;
}

// The embed page ships window.__P="<blob>"; blob = base64(json XOR "otaku-embed-v1") ->
// {src: "<master.m3u8>", subtitles: [...]}, and the master playlist wants the embed origin as
// Referer.
bool hianime_stream(const Http &http, const std::string &embed_url, const char *dub, Stream *out,
                    std::string *err) {
    std::string page;
    if (!fetch_page(http, embed_url, "", &page, err)) return false;
    static const char *kMarker = "window.__P=\"";
    const size_t at = page.find(kMarker);
    if (at == std::string::npos) {
        *err = "the stream page did not load its player";
        return false;
    }
    const size_t blob_start = at + std::strlen(kMarker);
    const size_t blob_end = page.find('"', blob_start);
    if (blob_end == std::string::npos) {
        *err = "the stream page did not load its player";
        return false;
    }
    std::string raw;
    if (!b64_decode(page.substr(blob_start, blob_end - blob_start), &raw)) {
        *err = "unreadable player data";
        return false;
    }
    const std::string plain = xor_key(raw, kObfuscationKey);
    const json j = json::parse(plain, nullptr, false);
    if (j.is_discarded() || !j.is_object()) {
        *err = "unreadable player data";
        return false;
    }
    std::string src = str_or(j, "src");
    if (src.empty()) {
        // Some entries nest it: {"sources":[{"src":...}]} or a plain {"src":...} inside "data".
        for (const char *k : {"data", "sources"}) {
            const auto it = j.find(k);
            if (it != j.end()) {
                if (it->is_object()) src = str_or(*it, "src");
                if (it->is_array() && !it->empty()) src = str_or(it->front(), "src");
                if (!src.empty()) break;
            }
        }
    }
    if (src.empty() || src.find(".m3u8") == std::string::npos) {
        *err = "no stream found for this episode";
        return false;
    }
    // The embed origin is the Referer the master playlist checks (hianime.js rewrites it with this).
    const size_t se = embed_url.find("://");
    const size_t he = embed_url.find('/', se == std::string::npos ? 0 : se + 3);
    out->referer = he == std::string::npos ? embed_url : embed_url.substr(0, he);
    out->url = resolve_relative(out->referer, src);
    out->direct = false;
    // The de-obfuscated JSON may carry subtitles; the first VTT entry becomes the default track.
    const auto subs = j.find("subtitles");
    if (subs != j.end() && subs->is_array() && !subs->empty()) {
        for (const auto &s : *subs) {
            if (!s.is_object()) continue;
            std::string u = str_or(s, "src");
            if (u.empty()) u = str_or(s, "url");
            if (!u.empty() && u.find(".vtt") != std::string::npos) {
                out->subtitle = resolve_relative(out->referer, u);
                break;
            }
        }
    }
    (void)dub;
    return true;
}

}  // namespace

const std::vector<PlayerSource> &player_sources() {
    static const std::vector<PlayerSource> kSources = {
        // Rows mirror PLAYER_SOURCES in api.js (tag, anime capability, URL builders); the native
        // resolver reaches the media itself instead of embedding a page.
        {"vidsrc", "VidSrc", nullptr, false, false,
         [](const std::string &id, int season, int episode, int, const char *) -> std::string {
             if (season <= 0) return "https://vsembed.su/embed/movie/" + id;
             return "https://vsembed.su/embed/tv/" + id + "/" + std::to_string(season) + "/" + std::to_string(episode);
         }},
        {"vidfast", "Vidfast", nullptr, false, false,
         [](const std::string &id, int season, int episode, int, const char *) -> std::string {
             if (season <= 0) return "https://vidfast.vc/movie/" + id + "?autoPlay=true&poster=true";
             return "https://vidfast.vc/tv/" + id + "/" + std::to_string(season) + "/" + std::to_string(episode) +
                    "?autoPlay=true";
         }},
        {"vidlove", "Vidlove", nullptr, false, false,
         [](const std::string &id, int season, int episode, int, const char *) -> std::string {
             if (season <= 0) return "https://player.vidlove.cc/embed/movie/" + id + "?autoplay=true";
             return "https://player.vidlove.cc/embed/tv/" + id + "/" + std::to_string(season) + "/" +
                    std::to_string(episode) + "?autoplay=true";
         }},
        {"aether", "Aether", nullptr, false, false,
         [](const std::string &id, int season, int episode, int, const char *) -> std::string {
             if (season <= 0) return "https://aether.ist/media/tmdb-movie-" + id;
             return "https://aether.ist/media/tmdb-tv-" + id + "/" + std::to_string(season) + "/" +
                    std::to_string(episode);
         }},
        {"vidrift", "Vidrift", nullptr, false, false,
         [](const std::string &id, int season, int episode, int, const char *sub_lang) -> std::string {
             const std::string lang = sub_lang != nullptr && *sub_lang != 0 ? sub_lang : "en";
             if (season <= 0) {
                 return "https://embed.vidrift.net/embed/movie/" + id + "?sub=" + lang + "&title=true";
             }
             return "https://embed.vidrift.net/embed/tv/" + id + "/" + std::to_string(season) + "/" +
                    std::to_string(episode) + "?sub=" + lang + "&title=true";
         }},
        {"vidnest", "Vidnest", nullptr, true, false,
         [](const std::string &id, int season, int episode, int anilist_id, const char *dub) -> std::string {
             // Anime-capable: the AniList route first (getAnimeSourceUrl), else the TMDB route.
             const char *mode = dub != nullptr && std::string_view(dub) == "dub" ? "dub" : "sub";
             if (anilist_id > 0 && episode > 0) {
                 return "https://vidnest.fun/anime/" + std::to_string(anilist_id) + "/" + std::to_string(episode) +
                        "/" + mode;
             }
             if (season <= 0) return "https://vidnest.fun/movie/" + id;
             return "https://vidnest.fun/tv/" + id + "/" + std::to_string(season) + "/" + std::to_string(episode);
         }},
        {"hianime", "HiAnime", "ANIME", false, false,
         [](const std::string &, int, int, int, const char *) -> std::string {
             // The async source: the resolver drives the pipeline, the URL is hianime's own.
             return kHianimeBase;
         }},
    };
    return kSources;
}

const PlayerSource *find_source(const std::string &id) {
    for (const auto &s : player_sources()) {
        if (id == s.id) return &s;
    }
    return nullptr;
}

const PlayerSource *default_source(bool anime) {
    // api.js: ANIME_DEFAULT_SOURCE / NON_ANIME_DEFAULT_SOURCE. The Electron defaults (hianime,
    // vidrift) stand; an anime-capable fallback is Vidnest for the non-anime default when the
    // resolver needs an anime route natively.
    return find_source(anime ? "hianime" : "vidrift");
}

const PlayerSource *next_source(const std::string &current) {
    const auto &all = player_sources();
    // The async (HiAnime) source comes last in the Electron order and is skipped by
    // getNextNonAsyncSource; here every source is resolvable natively, so the walk covers all and
    // only skips the one that just failed.
    for (size_t i = 0; i < all.size(); ++i) {
        if (all[i].id == current) return &all[(i + 1) % all.size()];
    }
    return all.empty() ? nullptr : &all.front();
}

StreamResult resolve_hianime(std::shared_ptr<wnk::net::HttpTransport> http, const std::string &title, int /*season*/,
                             int episode, const char *dub, const wnk::async::CancellationToken &t) {
    StreamResult r;
    Http httpwrap{std::move(http), t};
    const char *mode = dub != nullptr && std::string_view(dub) == "dub" ? "dub" : "sub";

    // 1. AniList title for S2+ entries (anilistSeasonTitle): the season's own title is what
    //    HiAnime indexes; without it a season number past the first falls back to the bare title.
    std::string search_title = title;

    // 2. Search (candidates as hianime.js builds them: exact, then sanitized).
    std::string show_id, show_title;
    std::string err;
    for (const std::string &candidate : {search_title, sanitize_title(search_title)}) {
        if (candidate.empty()) continue;
        err.clear();
        if (hianime_search(httpwrap, candidate, &show_id, &show_title, &err)) break;
    }
    if (show_id.empty()) {
        r.error = err.empty() ? "No results for: " + title : err;
        return r;
    }

    // 3. Episode list -> episode id.
    std::vector<std::pair<std::string, std::string>> episodes;
    if (!hianime_episodes(httpwrap, show_id, &episodes, &err)) {
        r.error = err.empty() ? "No episodes found for: " + show_title : err;
        return r;
    }
    std::string want = std::to_string(episode);
    const auto match = std::find_if(episodes.begin(), episodes.end(),
                                    [&](const auto &e) { return e.first == want; });
    const auto loose = std::find_if(episodes.begin(), episodes.end(), [&](const auto &e) {
        return std::fabs(std::atof(e.first.c_str()) - static_cast<double>(episode)) < 0.5;
    });
    if (match == episodes.end() && loose == episodes.end()) {
        r.error = "Episode " + want + " not found";
        return r;
    }
    const std::string &ep_id = match != episodes.end() ? match->second : loose->second;

    // 4. Servers -> embed URL.
    std::string embed;
    if (!hianime_servers(httpwrap, ep_id, mode, &embed, &err)) {
        r.error = err.empty() ? "No stream servers for this episode" : err;
        return r;
    }

    // 5. Embed page -> de-obfuscated master playlist.
    Stream stream;
    if (!hianime_stream(httpwrap, embed, mode, &stream, &err)) {
        r.error = err.empty() ? "The stream did not open" : err;
        return r;
    }
    stream.source_label = kServerName;
    stream.detail = show_title;
    r.stream = std::move(stream);
    r.ok = true;
    return r;
}

StreamResult resolve_stream(std::shared_ptr<wnk::net::HttpTransport> http, const PlayerSource &source,
                            const std::string &type, const std::string &tmdb_id, const std::string &/*imdb_id*/,
                            int season, int episode, const std::string &title, int anilist_id,
                            int /*anilist_episode*/, const char *dub, bool allow_fallback,
                            const wnk::async::CancellationToken &t) {
    StreamResult r;
    const bool anime = type != "movie" && type != "tv";
    const PlayerSource *src = &source;

    while (src != nullptr) {
        // HiAnime drives its own pipeline (api.js: sourceIsAsync).
        if (std::string_view(src->id) == "hianime") {
            if (anime || std::string_view(type) != "movie") {
                r = resolve_hianime(std::move(http), title, season, std::max(episode, 1), dub, t);
            } else {
                // A movie through HiAnime: hianime.js resolves the first "episode".
                r = resolve_hianime(std::move(http), title, 1, 1, dub, t);
            }
            if (r.ok) return r;
        } else {
            // The page/embed providers: which id does this source take?
            std::string id = tmdb_id;
            std::string provider_url;
            // Vidnest takes the AniList id on its anime route, which its url() builder picks.
            provider_url = src->url(id, season, episode, anilist_id, dub);
            if (provider_url.empty()) {
                src = allow_fallback ? next_source(src->id) : nullptr;
                continue;
            }
            std::string page, err;
            Http httpwrap{http, t};
            if (fetch_page(httpwrap, provider_url, "", &page, &err)) {
                std::string stream_url;
                if (extract_stream_url(page, &stream_url)) {
                    const std::string final_url = resolve_relative(provider_url, stream_url);
                    r.ok = true;
                    r.stream.url = final_url;
                    r.stream.direct = final_url.find(".mp4") != std::string::npos &&
                                      final_url.find(".mp4a") == std::string::npos;
                    r.stream.referer = provider_url.substr(0, provider_url.find('/', provider_url.find("://") + 3));
                    r.stream.source_label = src->label;
                    r.stream.detail = src->id;
                    return r;
                }
                r.error = src->label + std::string(" did not offer a stream the TV can play directly.");
            } else {
                r.error = src->label + std::string(": ") + err;
            }
        }
        if (!allow_fallback) return r;
        // Failover (TVPage's getNextNonAsyncSource path): try the next source, remember nothing.
        src = next_source(src->id);
        if (src == &source) break;  // walked the whole table
    }
    if (r.error.empty()) r.error = "No source could play this title.";
    return r;
}

}  // namespace streambert
