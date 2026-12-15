// SPDX-License-Identifier: GPL-3.0-or-later
//
// TMDB API client data layer: the endpoints StreamBert's src/utils/api.js and pages use, kept free
// of UI and threads so it can run on the worker pool (as Example C's catalogue.cpp does).
//
// All requests carry the viewer's Read Access Token as a Bearer header and the metadata language as
// the language query parameter. Responses are parsed leniently: missing fields become defaults, an
// unreadable document is a parse error, never an exception.
//
// Endpoints used (from App.jsx, HomePage.jsx, MoviePage.jsx, TVPage.jsx, SearchModal.jsx):
//   /trending/{movie|tv}/week, /movie/popular, /tv/popular, /movie/top_rated, /tv/top_rated
//   /search/multi?query=&page=, /{movie|tv}/ID, /{movie|tv}/ID/credits|aggregate_credits
//   /{movie|tv}/ID/videos, /{movie|tv}/ID/external_ids, /{movie|tv}/ID/recommendations
//   /tv/ID/season/N
#pragma once

#include "wnk/net/http.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace streambert {

// The one card/detail item shape the UI needs, across movies, TV and anime.
struct MediaItem {
    int id = 0;
    std::string media_type;  // "movie" | "tv" | "anime"
    std::string title;       // title or name, already resolved
    std::string overview;
    std::string poster;      // full https URL, or empty
    std::string backdrop;    // full https URL, or empty
    std::string date;        // release_date / first_air_date, YYYY-MM-DD
    float rating = 0;        // vote_average, 0..10; 0 = not rated
    bool adult = false;
};

struct CastMember {
    std::string person;
    std::string character;
    std::string profile;  // full https URL, or empty
};

struct SeasonInfo {
    int number = 0;
    std::string name;
    int episode_count = 0;
    std::string air_date;   // YYYY-MM-DD, or empty
    std::string overview;
    std::string poster;     // full https URL, or empty
};

struct EpisodeInfo {
    int season = 0;
    int episode = 0;
    std::string name;
    std::string overview;
    std::string still;   // full https URL, or empty
    std::string air_date;
    int runtime = 0;     // minutes, 0 unknown
    float rating = 0;
};

struct Details {
    MediaItem item;
    std::string status;      // "Released", "Returning Series", ...
    std::string tagline;
    int runtime = 0;         // minutes, 0 unknown
    std::vector<std::string> genres;
    std::vector<CastMember> cast;
    std::vector<SeasonInfo> seasons;
    std::string trailer_key;  // YouTube key of the trailer, or empty
    std::string imdb_id;      // tt…, or empty
    std::string original_language;
    std::vector<std::string> origin_country;
    bool animation = false;   // genre 16 present: with JP origin/language this is anime
};

struct Page {
    std::vector<MediaItem> items;
    int page = 1;
    int total_pages = 1;
    bool end() const { return page >= total_pages; }
};

// True when TMDB genre 16 (Animation) combines with a Japanese origin or language: StreamBert's
// isAnimeContent().
bool is_anime(const Details &d);
bool is_anime_item(const MediaItem &i);

// Poster/backdrop URL builder, StreamBert's imgUrl(): TMDB gives a path, the app picks a size.
std::string img_url(const std::string &path, const char *size = "w500");

// One sentence a viewer can act on for a failed request (Example C's describe_failure pattern),
// with TMDB's 401 case called out: StreamBert's SetupScreen tells a 401 from other failures.
std::string describe_failure(wnk::net::NetError error, long status);
bool is_transient(wnk::net::NetError error, long status);

// A TMDB reply arrived but is not what the API returns.
struct Outcome {
    bool ok = false;
    wnk::net::NetError error = wnk::net::NetError::None;
    long status = 0;
    std::string bad_data;
    double seconds = 0;

    std::string message() const;
    std::string summary() const;
};

// Parses (non-throwing). Entries without an id or a title are skipped rather than failing the page.
bool parse_media_list(std::string_view json, const char *media_type, std::vector<MediaItem> *out, std::string *why);
bool parse_details(const std::string &json, const char *media_type, Details *out, std::string *why);
bool parse_page(std::string_view json, const char *media_type, Page *out, std::string *why);
bool parse_season(const std::string &json, SeasonInfo *meta, std::vector<EpisodeInfo> *out, std::string *why);

// One blocking request against TMDB. `auth_error` is set (401/403) so the UI can send the viewer
// back to setup, as StreamBert's setApiErrorHandlers does.
class Tmdb {
 public:
    explicit Tmdb(std::shared_ptr<wnk::net::HttpTransport> http, std::string language);

    void set_language(std::string language) { language_ = std::move(language); }
    const std::string &language() const { return language_; }
    // The viewer's TMDB Read Access Token, sent as a Bearer header on every request.
    void set_token(std::string token) { auth_token_ = std::move(token); }
    const std::string &token() const { return auth_token_; }

    Outcome get(const std::string &path, const wnk::async::CancellationToken &t, std::string *body) const;

    // Convenience wrappers the screens use. Each is blocking: call on a worker.
    Outcome trending(const char *type, const wnk::async::CancellationToken &t, Page *out) const;
    Outcome list(const char *path, const wnk::async::CancellationToken &t, Page *out) const;
    Outcome search(const std::string &query, int page, const wnk::async::CancellationToken &t, Page *out) const;
    Outcome details(const char *type, int id, const wnk::async::CancellationToken &t, Details *out) const;
    Outcome season(int tv_id, int season, const wnk::async::CancellationToken &t, std::vector<EpisodeInfo> *out) const;

    // /trending/movie/week with no key at all: the setup screen's reachability probe.
    static const char *base() { return "https://api.themoviedb.org/3"; }

 private:
    std::shared_ptr<wnk::net::HttpTransport> http_;
    std::string language_;
    std::string auth_token_;
};

}  // namespace streambert
