// SPDX-License-Identifier: GPL-3.0-or-later
//
// TMDB client (see tmdb.hpp).
#include "tmdb.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>

namespace streambert {

namespace {

using nlohmann::json;

std::string str_or(const json &j, const char *key, const char *fallback = "") {
    const auto it = j.find(key);
    return it != j.end() && it->is_string() ? it->get<std::string>() : fallback;
}

int int_or(const json &j, const char *key, int fallback = 0) {
    const auto it = j.find(key);
    if (it == j.end()) return fallback;
    if (it->is_number_integer()) return it->get<int>();
    if (it->is_number_float()) return static_cast<int>(it->get<double>());
    return fallback;
}

double num_or(const json &j, const char *key, double fallback = 0) {
    const auto it = j.find(key);
    return it != j.end() && it->is_number() ? it->get<double>() : fallback;
}

bool bool_or(const json &j, const char *key, bool fallback = false) {
    const auto it = j.find(key);
    return it != j.end() && it->is_boolean() ? it->get<bool>() : fallback;
}

std::string year_of(const std::string &date) { return date.size() >= 4 ? date.substr(0, 4) : std::string(); }

// TMDB summaries are HTML fragments; the kit's Label draws plain text.
std::string strip_html(std::string_view html) {
    std::string out;
    out.reserve(html.size());
    bool in_tag = false;
    for (const char c : html) {
        if (c == '<') {
            in_tag = true;
            continue;
        }
        if (c == '>') {
            in_tag = false;
            continue;
        }
        if (!in_tag) out.push_back(c);
    }
    // Named entities TMDB actually uses.
    auto replace_all = [&out](const char *from, const char *to) {
        size_t pos = 0;
        while ((pos = out.find(from, pos)) != std::string::npos) {
            out.replace(pos, std::strlen(from), to);
            pos += std::strlen(to);
        }
    };
    replace_all("&amp;", "&");
    replace_all("&quot;", "\"");
    replace_all("&#39;", "'");
    replace_all("&apos;", "'");
    replace_all("&nbsp;", " ");
    replace_all("&mdash;", "-");
    replace_all("&hellip;", "...");
    replace_all("&laquo;", "<<");
    replace_all("&raquo;", ">>");
    replace_all("&lt;", "<");
    replace_all("&gt;", ">");
    return out;
}

}  // namespace

bool is_anime_item(const MediaItem &i) { return i.media_type == "anime"; }

bool is_anime(const Details &d) {
    if (!d.animation) return false;
    return d.original_language == "ja" || std::find(d.origin_country.begin(), d.origin_country.end(), "JP") != d.origin_country.end();
}

std::string img_url(const std::string &path, const char *size) {
    if (path.empty()) return {};
    return "https://image.tmdb.org/t/p/" + std::string(size) + path;
}

std::string describe_failure(wnk::net::NetError error, long status) {
    using wnk::net::NetError;
    switch (error) {
        case NetError::Unsupported: return "This TV has no usable HTTP stack for TMDB.";
        case NetError::Dns: return "Cannot find api.themoviedb.org: check the TV's network.";
        case NetError::Connect: return "Cannot reach TMDB: check your internet connection.";
        case NetError::Tls: return "The secure connection to TMDB failed.";
        case NetError::Timeout: return "TMDB took too long to respond. Try again.";
        case NetError::Cancelled: return "The request was cancelled.";
        case NetError::None:
            if (status == 401) return "TMDB rejected the token (401). Paste the long JWT Read Access Token, not the short API key.";
            if (status == 403) return "TMDB returned 403 Forbidden: the token may be revoked or the account suspended.";
            if (status == 404) return "TMDB has no such entry.";
            if (status == 429) return "TMDB is rate limiting this TV. Wait a moment and try again.";
            return "TMDB answered HTTP " + std::to_string(status) + ".";
        default: return wnk::net::error_name(error);
    }
}

bool is_transient(wnk::net::NetError error, long status) {
    using wnk::net::NetError;
    return error == NetError::Connect || error == NetError::Timeout || error == NetError::Dns ||
           (error == NetError::None && (status == 502 || status == 503 || status == 504));
}

std::string Outcome::message() const {
    return bad_data.empty() ? describe_failure(error, status)
                            : "TMDB sent a reply the app cannot read.";
}

std::string Outcome::summary() const {
    char s[160];
    if (!bad_data.empty()) {
        std::snprintf(s, sizeof s, "unreadable reply (%s)", bad_data.c_str());
    } else if (error != wnk::net::NetError::None) {
        std::snprintf(s, sizeof s, "%s", wnk::net::error_name(error));
    } else {
        std::snprintf(s, sizeof s, "HTTP %ld", status);
    }
    return s;
}

Tmdb::Tmdb(std::shared_ptr<wnk::net::HttpTransport> http, std::string language)
    : http_(std::move(http)), language_(std::move(language)) {}

Outcome Tmdb::get(const std::string &path, const wnk::async::CancellationToken &t, std::string *body) const {
    Outcome o;
    if (!http_) {
        o.error = wnk::net::NetError::Unsupported;
        return o;
    }
    const std::string sep = path.find('?') == std::string::npos ? "?" : "&";
    wnk::net::HttpRequest req;
    req.url = std::string(base()) + path + sep + "language=" + language_;
    req.headers.emplace_back("Accept", "application/json");
    req.headers.emplace_back("Authorization", "Bearer " + auth_token_);
    req.timeout_ms = 15000;
    const wnk::net::HttpResponse res = http_->perform(req, t);
    o.ok = res.ok();
    o.error = res.error;
    o.status = res.status;
    o.seconds = res.total_seconds;
    if (res.ok()) *body = std::move(res.body);
    return o;
}

bool parse_media_list(std::string_view json_text, const char *media_type, std::vector<MediaItem> *out, std::string *why) {
    const json j = json::parse(json_text, nullptr, false);
    if (j.is_discarded() || !j.is_object()) {
        *why = "not a JSON object";
        return false;
    }
    const auto results = j.find("results");
    if (results == j.end() || !results->is_array()) {
        *why = "no results array";
        return false;
    }
    out->clear();
    for (const auto &r : *results) {
        if (!r.is_object()) continue;
        MediaItem item;
        item.id = int_or(r, "id");
        if (item.id == 0) continue;
        // /search/multi names the kind per entry; list endpoints get it from the caller.
        const auto mt = r.find("media_type");
        item.media_type = mt != r.end() && mt->is_string() ? mt->get<std::string>() : media_type;
        if (item.media_type == "person") continue;  // SearchModal drops these
        item.title = str_or(r, "title");
        if (item.title.empty()) item.title = str_or(r, "name");
        if (item.title.empty()) continue;
        item.overview = strip_html(str_or(r, "overview"));
        item.poster = img_url(str_or(r, "poster_path"), "w342");
        item.backdrop = img_url(str_or(r, "backdrop_path"), "w780");
        item.date = str_or(r, "release_date");
        if (item.date.empty()) item.date = str_or(r, "first_air_date");
        item.rating = static_cast<float>(num_or(r, "vote_average"));
        item.adult = bool_or(r, "adult");
        if (item.media_type != "movie" && item.media_type != "tv") item.media_type = media_type;
        out->push_back(std::move(item));
    }
    return true;
}

bool parse_page(std::string_view json_text, const char *media_type, Page *out, std::string *why) {
    if (!parse_media_list(json_text, media_type, &out->items, why)) return false;
    const json j = json::parse(json_text, nullptr, false);
    out->page = int_or(j, "page", 1);
    out->total_pages = int_or(j, "total_pages", 1);
    return true;
}

bool parse_details(const std::string &json_text, const char *media_type, Details *out, std::string *why) {
    const json j = json::parse(json_text, nullptr, false);
    if (j.is_discarded() || !j.is_object()) {
        *why = "not a JSON object";
        return false;
    }
    const json r = j;
    Details &d = *out;
    d.item.id = int_or(r, "id");
    if (d.item.id == 0) {
        *why = "no id";
        return false;
    }
    d.item.media_type = media_type;
    d.item.title = str_or(r, "title");
    if (d.item.title.empty()) d.item.title = str_or(r, "name");
    d.item.overview = strip_html(str_or(r, "overview"));
    d.item.poster = img_url(str_or(r, "poster_path"), "w500");
    d.item.backdrop = img_url(str_or(r, "backdrop_path"), "w1280");
    d.item.date = str_or(r, "release_date");
    if (d.item.date.empty()) d.item.date = str_or(r, "first_air_date");
    d.item.rating = static_cast<float>(num_or(r, "vote_average"));
    d.item.adult = bool_or(r, "adult");
    d.status = str_or(r, "status");
    d.tagline = str_or(r, "tagline");
    d.runtime = int_or(r, "runtime");
    if (d.runtime == 0) d.runtime = int_or(r, "episode_run_time");
    d.original_language = str_or(r, "original_language");
    const auto countries = r.find("origin_country");
    if (countries != r.end() && countries->is_array()) {
        for (const auto &c : *countries) {
            if (c.is_string()) d.origin_country.push_back(c.get<std::string>());
        }
    }
    const auto genres = r.find("genres");
    if (genres != r.end() && genres->is_array()) {
        for (const auto &g : *genres) {
            if (!g.is_object()) continue;
            const std::string name = str_or(g, "name");
            if (!name.empty()) d.genres.push_back(name);
            if (int_or(g, "id") == 16) d.animation = true;
        }
    }
    // Also catch genre_ids on an item passed in place of details.
    const auto genre_ids = r.find("genre_ids");
    if (genre_ids != r.end() && genre_ids->is_array()) {
        for (const auto &g : *genre_ids) {
            if (g.is_number_integer() && g.get<int>() == 16) d.animation = true;
        }
    }
    const auto cast = r.find("cast");
    if (cast != r.end() && cast->is_array()) {
        for (const auto &c : *cast) {
            if (!c.is_object()) continue;
            CastMember m;
            m.person = str_or(c, "name");
            if (m.person.empty()) continue;
            m.character = str_or(c, "character");
            m.profile = img_url(str_or(c, "profile_path"), "w185");
            d.cast.push_back(std::move(m));
        }
    }
    const auto seasons = r.find("seasons");
    if (seasons != r.end() && seasons->is_array()) {
        for (const auto &s : *seasons) {
            if (!s.is_object()) continue;
            SeasonInfo si;
            si.number = int_or(s, "season_number");
            si.name = str_or(s, "name");
            si.episode_count = int_or(s, "episode_count");
            si.air_date = str_or(s, "air_date");
            si.overview = strip_html(str_or(s, "overview"));
            si.poster = img_url(str_or(s, "poster_path"), "w300");
            if (si.episode_count > 0 || si.number > 0) d.seasons.push_back(std::move(si));
        }
    }
    const auto videos = r.find("videos");
    if (videos != r.end() && videos->is_object()) {
        const auto vr = videos->find("results");
        if (vr != videos->end() && vr->is_array()) {
            for (const auto &v : *vr) {
                if (!v.is_object()) continue;
                if (str_or(v, "site") != "YouTube") continue;
                const std::string type = str_or(v, "type");
                const std::string key = str_or(v, "key");
                if (key.empty()) continue;
                if (type == "Trailer" || d.trailer_key.empty()) d.trailer_key = key;
                if (type == "Trailer") break;
            }
        }
    }
    return true;
}

bool parse_season(const std::string &json_text, SeasonInfo *meta, std::vector<EpisodeInfo> *out, std::string *why) {
    const json j = json::parse(json_text, nullptr, false);
    if (j.is_discarded() || !j.is_object()) {
        *why = "not a JSON object";
        return false;
    }
    meta->name = str_or(j, "name");
    meta->overview = strip_html(str_or(j, "overview"));
    meta->air_date = str_or(j, "air_date");
    meta->poster = img_url(str_or(j, "poster_path"), "w300");
    const auto episodes = j.find("episodes");
    if (episodes == j.end() || !episodes->is_array()) {
        *why = "no episodes array";
        return false;
    }
    out->clear();
    for (const auto &e : *episodes) {
        if (!e.is_object()) continue;
        EpisodeInfo ei;
        ei.season = int_or(e, "season_number");
        ei.episode = int_or(e, "episode_number");
        ei.name = str_or(e, "name");
        ei.overview = strip_html(str_or(e, "overview"));
        ei.still = img_url(str_or(e, "still_path"), "w300");
        ei.air_date = str_or(e, "air_date");
        ei.runtime = int_or(e, "runtime");
        ei.rating = static_cast<float>(num_or(e, "vote_average"));
        out->push_back(std::move(ei));
    }
    return true;
}

Outcome Tmdb::trending(const char *type, const wnk::async::CancellationToken &t, Page *out) const {
    std::string body;
    Outcome o = get("/trending/" + std::string(type) + "/week", t, &body);
    if (o.ok && !parse_page(body, type, out, &o.bad_data)) o.ok = false;
    return o;
}

Outcome Tmdb::list(const char *path, const wnk::async::CancellationToken &t, Page *out) const {
    std::string body;
    Outcome o = get(path, t, &body);
    if (o.ok) {
        // "/movie/popular" -> "movie"
        const std::string kind = std::string(path).substr(1, std::string(path).find('/', 1) - 1);
        if (!parse_page(body, kind.c_str(), out, &o.bad_data)) o.ok = false;
    }
    return o;
}

Outcome Tmdb::search(const std::string &query, int page, const wnk::async::CancellationToken &t, Page *out) const {
    // Query goes into the URL path; HttpClient refuses URLs with whitespace, so encode it.
    std::string encoded;
    encoded.reserve(query.size() * 3);
    for (const unsigned char c : query) {
        const bool safe = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                          c == '-' || c == '_' || c == '.' || c == '~';
        char buf[4];
        if (safe) {
            encoded.push_back(static_cast<char>(c));
        } else {
            std::snprintf(buf, sizeof buf, "%%%02X", c);
            encoded += buf;
        }
    }
    std::string body;
    Outcome o = get("/search/multi?query=" + encoded + "&page=" + std::to_string(page) + "&include_adult=false", t, &body);
    if (o.ok && !parse_page(body, "movie", out, &o.bad_data)) o.ok = false;
    return o;
}

Outcome Tmdb::details(const char *type, int id, const wnk::async::CancellationToken &t, Details *out) const {
    // One request with append_to_response brings credits, videos and external_ids, as
    // StreamBert's useCredits / videos / external_ids calls would but in a single round trip.
    const char *append = std::string_view(type) == "tv" ? "aggregate_credits,videos,external_ids"
                                                        : "credits,videos,external_ids";
    std::string body;
    Outcome o = get("/" + std::string(type) + "/" + std::to_string(id) + "?append_to_response=" + append, t, &body);
    if (o.ok && !parse_details(body, type, out, &o.bad_data)) o.ok = false;
    // parse_details does not read the appended blocks; do that here.
    if (o.ok) {
        const json j = json::parse(body, nullptr, false);
        if (j.is_object()) {
            if (const auto ext = j.find("external_ids"); ext != j.end() && ext->is_object()) {
                out->imdb_id = str_or(*ext, "imdb_id");
            }
        }
    }
    return o;
}

Outcome Tmdb::season(int tv_id, int season, const wnk::async::CancellationToken &t, std::vector<EpisodeInfo> *out) const {
    std::string body;
    SeasonInfo meta;
    Outcome o = get("/tv/" + std::to_string(tv_id) + "/season/" + std::to_string(season), t, &body);
    if (o.ok && !parse_season(body, &meta, out, &o.bad_data)) o.ok = false;
    return o;
}

}  // namespace streambert
