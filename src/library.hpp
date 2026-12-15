// SPDX-License-Identifier: GPL-3.0-or-later
//
// Library persistence: watch progress, watched marks, the watchlist ("saved") and watch history,
// plus app settings. StreamBert keeps these in localStorage and the OS keychain; here they live in
// the kit's key/value store (DB8 on the TV), which survives relaunch and reboot.
//
// Storage layout, mirroring StreamBert's STORAGE_KEYS and progress key format:
//   settings.v1     {"theme":"dark","accent":"red","language":"en-US","playerSource":"vidrift",
//                    "dubMode":"sub","autoplayNext":true,...}
//   progress.v1     {"movie_123": {"pct":42.5,"secs":1800,"total":4320,"updated":1734220800,
//                                 "season":1,"episode":2,"title":"...","poster":"...","type":"movie"}, ...}
//   watched.v1      {"movie_123": true, ...}
//   watchlist.v1    [ {id,type,title,poster,date,rating}, ... ]  (most recent first)
//   history.v1      [ {id,type,title,poster,date,watchedAt,season,episode}, ... ] (newest first)
//   tmdbkey         SecretStore envelope: the TMDB Read Access Token
//
// All calls block (a DB8 round trip on the TV): main thread only at startup for one read, else on
// the worker pool.
#pragma once

#include "tmdb.hpp"
#include "wnk/storage/kv.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace streambert {

constexpr const char *kKeySettings = "settings.v1";
constexpr const char *kKeyProgress = "progress.v1";
constexpr const char *kKeyWatched = "watched.v1";
constexpr const char *kKeyWatchlist = "watchlist.v1";
constexpr const char *kKeyHistory = "history.v1";
constexpr const char *kKeyTmdbToken = "tmdbtoken.v1";

// "movie_123" / "tv_45_s1e2" — StreamBert's progressKey.
std::string progress_key(int id, const std::string &media_type, int season, int episode);

struct Progress {
    float pct = 0;          // 0..100
    int64_t secs = 0;       // watched seconds
    int64_t total = 0;      // duration seconds
    int season = 0, episode = 0;
    std::string type;       // "movie" | "tv" | "anime"
    std::string title;
    std::string poster;
    int64_t updated = 0;    // unix seconds
};

struct SavedItem {
    int id = 0;
    std::string media_type;
    std::string title;
    std::string poster;
    std::string date;
    float rating = 0;
};

struct HistoryItem {
    int id = 0;
    std::string media_type;
    std::string title;
    std::string poster;
    std::string date;
    int64_t watched_at = 0;
    int season = 0, episode = 0;
};

// App settings, one struct for the keys the native app honours (StreamBert's settings page minus
// everything download-related).
struct Settings {
    std::string theme = "dark";           // THEME_PRESETS id
    std::string accent = "red";           // ACCENT_PRESETS id
    std::string language = "en-US";       // TMDB metadata language
    std::string player_source = "vidrift";   // PLAYER_SOURCES id (non-anime default in api.js)
    std::string anime_source = "vidnest";    // anime-capable source id
    std::string dub_mode = "sub";         // "sub" | "dub"
    std::string subtitle_lang = "en";
    bool autoplay_next = true;
    bool history_enabled = true;
    int watched_threshold = 85;           // percent after which an item counts as watched
    int age_limit = 0;                    // 0: no restriction
    std::string start_page = "home";
};

Settings parse_settings(std::string_view json_text);
std::string encode_settings(const Settings &s);

std::map<std::string, Progress> parse_progress(std::string_view json_text);
std::string encode_progress(const std::map<std::string, Progress> &p, size_t max_bytes);

std::map<std::string, bool> parse_watched(std::string_view json_text);
std::string encode_watched(const std::map<std::string, bool> &w, size_t max_bytes);

std::vector<SavedItem> parse_watchlist(std::string_view json_text);
std::string encode_watchlist(const std::vector<SavedItem> &list, size_t max_bytes);

std::vector<HistoryItem> parse_history(std::string_view json_text);
std::string encode_history(const std::vector<HistoryItem> &list, size_t max_bytes);

// Adds `item` to the front of `list` or removes it (StreamBert's saved toggle); at most `max` kept.
void set_watchlisted(std::vector<SavedItem> *list, const SavedItem &item, bool on, size_t max);
bool watchlist_contains(const std::vector<SavedItem> &list, int id, const std::string &type);

// Adds a history entry (newest first, deduped by id+type+episode), at most `max` kept.
void add_history(std::vector<HistoryItem> *list, const HistoryItem &item, size_t max);

// Settings access on the store. Reads block; cache in the app and write through on change.
class Library {
 public:
    explicit Library(wnk::storage::KeyValueStore *store) : store_(store) {}

    bool has_store() const { return store_ != nullptr; }

    // Each returns false (with defaults) when the store is missing or the entry is absent/corrupt.
    bool load_settings(Settings *out);
    bool save_settings(const Settings &s);
    bool load_progress(std::map<std::string, Progress> *out);
    bool save_progress(const std::map<std::string, Progress> &p);
    bool load_watched(std::map<std::string, bool> *out);
    bool save_watched(const std::map<std::string, bool> &w);
    bool load_watchlist(std::vector<SavedItem> *out);
    bool save_watchlist(const std::vector<SavedItem> &list);
    bool load_history(std::vector<HistoryItem> *out);
    bool save_history(const std::vector<HistoryItem> &list);

    // Read-modify-write with revision check for the maps two writers could race on; retries on
    // Conflict, as Example C's set_favourite does.
    bool update_progress(const std::string &key, const Progress &p);
    bool update_watchlist(const SavedItem &item, bool on);

 private:
    wnk::storage::KeyValueStore *store_;
};

}  // namespace streambert
