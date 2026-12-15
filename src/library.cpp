// SPDX-License-Identifier: GPL-3.0-or-later
//
// Library persistence (see library.hpp).
#include "library.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdio>
#include <ctime>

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

int64_t now_s() { return static_cast<int64_t>(std::time(nullptr)); }

}  // namespace

std::string progress_key(int id, const std::string &media_type, int season, int episode) {
    std::string key = media_type + "_" + std::to_string(id);
    if ((media_type == "tv" || media_type == "anime") && season > 0 && episode > 0) {
        key += "_s" + std::to_string(season) + "e" + std::to_string(episode);
    }
    return key;
}

Settings parse_settings(std::string_view json_text) {
    Settings s;
    const json j = json::parse(json_text, nullptr, false);
    if (j.is_discarded() || !j.is_object()) return s;
    s.theme = str_or(j, "theme", "dark");
    s.accent = str_or(j, "accent", "red");
    s.language = str_or(j, "language", "en-US");
    s.player_source = str_or(j, "playerSource", "vidrift");
    s.anime_source = str_or(j, "animeSource", "vidnest");
    s.dub_mode = str_or(j, "dubMode", "sub");
    s.subtitle_lang = str_or(j, "subtitleLang", "en");
    s.autoplay_next = bool_or(j, "autoplayNext", true);
    s.history_enabled = bool_or(j, "historyEnabled", true);
    s.watched_threshold = int_or(j, "watchedThreshold", 85);
    s.age_limit = int_or(j, "ageLimit", 0);
    s.start_page = str_or(j, "startPage", "home");
    return s;
}

std::string encode_settings(const Settings &s) {
    return json{{"theme", s.theme},
                {"accent", s.accent},
                {"language", s.language},
                {"playerSource", s.player_source},
                {"animeSource", s.anime_source},
                {"dubMode", s.dub_mode},
                {"subtitleLang", s.subtitle_lang},
                {"autoplayNext", s.autoplay_next},
                {"historyEnabled", s.history_enabled},
                {"watchedThreshold", s.watched_threshold},
                {"ageLimit", s.age_limit},
                {"startPage", s.start_page}}
        .dump();
}

std::map<std::string, Progress> parse_progress(std::string_view json_text) {
    std::map<std::string, Progress> out;
    const json j = json::parse(json_text, nullptr, false);
    if (j.is_discarded() || !j.is_object()) return out;
    for (auto it = j.begin(); it != j.end(); ++it) {
        if (!it.value().is_object()) continue;
        Progress p;
        p.pct = static_cast<float>(num_or(it.value(), "pct"));
        p.secs = static_cast<int64_t>(num_or(it.value(), "secs"));
        p.total = static_cast<int64_t>(num_or(it.value(), "total"));
        p.season = int_or(it.value(), "season");
        p.episode = int_or(it.value(), "episode");
        p.type = str_or(it.value(), "type");
        p.title = str_or(it.value(), "title");
        p.poster = str_or(it.value(), "poster");
        p.updated = static_cast<int64_t>(num_or(it.value(), "updated"));
        out[it.key()] = std::move(p);
    }
    return out;
}

std::string encode_progress(const std::map<std::string, Progress> &p, size_t max_bytes) {
    json j = json::object();
    for (const auto &kv : p) {
        j[kv.first] = {{"pct", kv.second.pct},
                       {"secs", kv.second.secs},
                       {"total", kv.second.total},
                       {"season", kv.second.season},
                       {"episode", kv.second.episode},
                       {"type", kv.second.type},
                       {"title", kv.second.title},
                       {"poster", kv.second.poster},
                       {"updated", kv.second.updated}};
    }
    std::string out = j.dump();
    // Entries drop from the oldest-updated end until the value fits the store's limit, so a growing
    // history cannot fail the save with TooLarge (Example C's encode_shows approach).
    if (out.size() <= max_bytes) return out;
    std::vector<std::pair<std::string, int64_t>> order;
    for (const auto &kv : p) order.emplace_back(kv.first, kv.second.updated);
    std::sort(order.begin(), order.end(), [](const auto &a, const auto &b) { return a.second < b.second; });
    for (const auto &old : order) {
        j.erase(old.first);
        out = j.dump();
        if (out.size() <= max_bytes) break;
    }
    return out;
}

std::map<std::string, bool> parse_watched(std::string_view json_text) {
    std::map<std::string, bool> out;
    const json j = json::parse(json_text, nullptr, false);
    if (j.is_discarded() || !j.is_object()) return out;
    for (auto it = j.begin(); it != j.end(); ++it) {
        if (it.value().is_boolean()) out[it.key()] = it.value().get<bool>();
    }
    return out;
}

std::string encode_watched(const std::map<std::string, bool> &w, size_t max_bytes) {
    json j = json::object();
    for (const auto &kv : w) j[kv.first] = kv.second;
    return j.dump().substr(0, max_bytes);  // keys are small; a cut only loses the tail
}

std::vector<SavedItem> parse_watchlist(std::string_view json_text) {
    std::vector<SavedItem> out;
    const json j = json::parse(json_text, nullptr, false);
    if (j.is_discarded() || !j.is_array()) return out;
    for (const auto &e : j) {
        if (!e.is_object()) continue;
        SavedItem s;
        s.id = int_or(e, "id");
        if (s.id == 0) continue;
        s.media_type = str_or(e, "type", "movie");
        s.title = str_or(e, "title");
        s.poster = str_or(e, "poster");
        s.date = str_or(e, "date");
        s.rating = static_cast<float>(num_or(e, "rating"));
        out.push_back(std::move(s));
    }
    return out;
}

std::string encode_watchlist(const std::vector<SavedItem> &list, size_t max_bytes) {
    json j = json::array();
    for (const auto &s : list) {
        j.push_back({{"id", s.id},
                     {"type", s.media_type},
                     {"title", s.title},
                     {"poster", s.poster},
                     {"date", s.date},
                     {"rating", s.rating}});
    }
    std::string out = j.dump();
    while (out.size() > max_bytes && !j.empty()) {
        j.erase(j.size() - 1);
        out = j.dump();
    }
    return out;
}

std::vector<HistoryItem> parse_history(std::string_view json_text) {
    std::vector<HistoryItem> out;
    const json j = json::parse(json_text, nullptr, false);
    if (j.is_discarded() || !j.is_array()) return out;
    for (const auto &e : j) {
        if (!e.is_object()) continue;
        HistoryItem h;
        h.id = int_or(e, "id");
        if (h.id == 0) continue;
        h.media_type = str_or(e, "type", "movie");
        h.title = str_or(e, "title");
        h.poster = str_or(e, "poster");
        h.date = str_or(e, "date");
        h.watched_at = static_cast<int64_t>(num_or(e, "watchedAt"));
        h.season = int_or(e, "season");
        h.episode = int_or(e, "episode");
        out.push_back(std::move(h));
    }
    return out;
}

std::string encode_history(const std::vector<HistoryItem> &list, size_t max_bytes) {
    json j = json::array();
    for (const auto &h : list) {
        j.push_back({{"id", h.id},
                     {"type", h.media_type},
                     {"title", h.title},
                     {"poster", h.poster},
                     {"date", h.date},
                     {"watchedAt", h.watched_at},
                     {"season", h.season},
                     {"episode", h.episode}});
    }
    std::string out = j.dump();
    while (out.size() > max_bytes && !j.empty()) {
        j.erase(j.size() - 1);
        out = j.dump();
    }
    return out;
}

void set_watchlisted(std::vector<SavedItem> *list, const SavedItem &item, bool on, size_t max) {
    const auto it = std::find_if(list->begin(), list->end(), [&](const SavedItem &s) {
        return s.id == item.id && s.media_type == item.media_type;
    });
    if (!on) {
        if (it != list->end()) list->erase(it);
        return;
    }
    if (it != list->end()) {
        *it = item;  // refresh poster/title with the newer copy
        return;
    }
    list->insert(list->begin(), item);
    if (list->size() > max) list->resize(max);
}

bool watchlist_contains(const std::vector<SavedItem> &list, int id, const std::string &type) {
    return std::any_of(list.begin(), list.end(),
                       [&](const SavedItem &s) { return s.id == id && s.media_type == type; });
}

void add_history(std::vector<HistoryItem> *list, const HistoryItem &item, size_t max) {
    const auto it = std::find_if(list->begin(), list->end(), [&](const HistoryItem &h) {
        return h.id == item.id && h.media_type == item.media_type && h.season == item.season &&
               h.episode == item.episode;
    });
    if (it != list->end()) list->erase(it);
    list->insert(list->begin(), item);
    if (list->size() > max) list->resize(max);
}

bool Library::load_settings(Settings *out) {
    if (store_ == nullptr) return false;
    wnk::storage::Entry e;
    if (store_->get(kKeySettings, &e) != wnk::storage::Status::Ok) return false;
    *out = parse_settings(e.value);
    return true;
}

bool Library::save_settings(const Settings &s) {
    if (store_ == nullptr) return false;
    return store_->put(kKeySettings, encode_settings(s)).status == wnk::storage::Status::Ok;
}

bool Library::load_progress(std::map<std::string, Progress> *out) {
    if (store_ == nullptr) return false;
    wnk::storage::Entry e;
    if (store_->get(kKeyProgress, &e) != wnk::storage::Status::Ok) return false;
    *out = parse_progress(e.value);
    return true;
}

bool Library::save_progress(const std::map<std::string, Progress> &p) {
    if (store_ == nullptr) return false;
    return store_->put(kKeyProgress, encode_progress(p, store_->max_value_bytes())).status ==
           wnk::storage::Status::Ok;
}

bool Library::load_watched(std::map<std::string, bool> *out) {
    if (store_ == nullptr) return false;
    wnk::storage::Entry e;
    if (store_->get(kKeyWatched, &e) != wnk::storage::Status::Ok) return false;
    *out = parse_watched(e.value);
    return true;
}

bool Library::save_watched(const std::map<std::string, bool> &w) {
    if (store_ == nullptr) return false;
    return store_->put(kKeyWatched, encode_watched(w, store_->max_value_bytes())).status ==
           wnk::storage::Status::Ok;
}

bool Library::load_watchlist(std::vector<SavedItem> *out) {
    if (store_ == nullptr) return false;
    wnk::storage::Entry e;
    if (store_->get(kKeyWatchlist, &e) != wnk::storage::Status::Ok) return false;
    *out = parse_watchlist(e.value);
    return true;
}

bool Library::save_watchlist(const std::vector<SavedItem> &list) {
    if (store_ == nullptr) return false;
    return store_->put(kKeyWatchlist, encode_watchlist(list, store_->max_value_bytes())).status ==
           wnk::storage::Status::Ok;
}

bool Library::load_history(std::vector<HistoryItem> *out) {
    if (store_ == nullptr) return false;
    wnk::storage::Entry e;
    if (store_->get(kKeyHistory, &e) != wnk::storage::Status::Ok) return false;
    *out = parse_history(e.value);
    return true;
}

bool Library::save_history(const std::vector<HistoryItem> &list) {
    if (store_ == nullptr) return false;
    return store_->put(kKeyHistory, encode_history(list, store_->max_value_bytes())).status ==
           wnk::storage::Status::Ok;
}

bool Library::update_progress(const std::string &key, const Progress &p) {
    if (store_ == nullptr) return false;
    for (int attempt = 0; attempt < 4; ++attempt) {
        wnk::storage::Entry e;
        const wnk::storage::Status st = store_->get(kKeyProgress, &e);
        if (st != wnk::storage::Status::Ok && st != wnk::storage::Status::NotFound) return false;
        auto map = st == wnk::storage::Status::Ok ? parse_progress(e.value) : std::map<std::string, Progress>{};
        map[key] = p;
        const uint64_t expected = st == wnk::storage::Status::Ok ? e.revision : wnk::storage::kMustNotExist;
        const wnk::storage::PutResult put =
            store_->put(kKeyProgress, encode_progress(map, store_->max_value_bytes()), expected);
        if (put.status != wnk::storage::Status::Conflict) return put.status == wnk::storage::Status::Ok;
    }
    return false;
}

bool Library::update_watchlist(const SavedItem &item, bool on) {
    if (store_ == nullptr) return false;
    for (int attempt = 0; attempt < 4; ++attempt) {
        wnk::storage::Entry e;
        const wnk::storage::Status st = store_->get(kKeyWatchlist, &e);
        if (st != wnk::storage::Status::Ok && st != wnk::storage::Status::NotFound) return false;
        auto list = st == wnk::storage::Status::Ok ? parse_watchlist(e.value) : std::vector<SavedItem>{};
        set_watchlisted(&list, item, on, 200);
        const uint64_t expected = st == wnk::storage::Status::Ok ? e.revision : wnk::storage::kMustNotExist;
        const wnk::storage::PutResult put =
            store_->put(kKeyWatchlist, encode_watchlist(list, store_->max_value_bytes()), expected);
        if (put.status != wnk::storage::Status::Conflict) return put.status == wnk::storage::Status::Ok;
    }
    return false;
}

}  // namespace streambert
