// SPDX-License-Identifier: GPL-3.0-or-later
//
// Shared app state (see app.hpp).
#include "app.hpp"

#include "wnk/storage/secret.hpp"

#include <algorithm>
#include <cstdlib>

namespace streambert {

namespace {
const char *kCat = "streambert";
}  // namespace

int theme_index(const std::string &id) {
    const auto &presets = theme_presets();
    for (size_t i = 0; i < presets.size(); ++i) {
        if (id == presets[i].id) return static_cast<int>(i);
    }
    return 0;
}

int accent_index(const std::string &id) {
    const auto &presets = accent_presets();
    for (size_t i = 0; i < presets.size(); ++i) {
        if (id == presets[i].id) return static_cast<int>(i);
    }
    return 0;
}

void AppState::reload_library_async(std::function<void()> done) {
    struct Loaded {
        std::map<std::string, Progress> progress;
        std::map<std::string, bool> watched;
        std::vector<SavedItem> watchlist;
        std::vector<HistoryItem> history;
    };
    Library *lib = library.get();
    wnk::async::run_then_post<Loaded>(
        ctx.pool(), ctx.dispatcher(), life.weak(), {},
        [lib](const wnk::async::CancellationToken &) {
            Loaded l;
            lib->load_progress(&l.progress);
            lib->load_watched(&l.watched);
            lib->load_watchlist(&l.watchlist);
            lib->load_history(&l.history);
            return l;
        },
        [this, done = std::move(done)](Loaded l) {
            progress = std::move(l.progress);
            watched = std::move(l.watched);
            watchlist = std::move(l.watchlist);
            history = std::move(l.history);
            if (done) done();
        });
}

void AppState::save_settings_async(std::function<void()> done) {
    Library *lib = library.get();
    const Settings snapshot = settings;
    ctx.pool().submit([lib, snapshot, done = std::move(done)](const wnk::async::CancellationToken &) {
        lib->save_settings(snapshot);
    });
}

void AppState::set_watchlisted_async(const SavedItem &item, bool on, std::function<void(bool)> done) {
    Library *lib = library.get();
    wnk::async::run_then_post<bool>(
        ctx.pool(), ctx.dispatcher(), life.weak(), {},
        [lib, item, on](const wnk::async::CancellationToken &) { return lib->update_watchlist(item, on); },
        [this, item, on, done = std::move(done)](bool ok) {
            if (ok) set_watchlisted(&watchlist, item, on, 200);
            if (done) done(ok);
        });
}

void AppState::record_progress_async(const std::string &key, const Progress &p, std::function<void()> done) {
    Library *lib = library.get();
    wnk::async::run_then_post<bool>(
        ctx.pool(), ctx.dispatcher(), life.weak(), {},
        [lib, key, p](const wnk::async::CancellationToken &) { return lib->update_progress(key, p); },
        [this, lib, key, p, done = std::move(done)](bool ok) {
            if (ok) progress[key] = p;
            // An entry in the watch history when history is enabled (STORAGE_KEYS.HISTORY_ENABLED).
            if (ok && settings.history_enabled) {
                HistoryItem h;
                h.media_type = p.type;
                h.title = p.title;
                h.poster = p.poster;
                h.watched_at = p.updated;
                h.season = p.season;
                h.episode = p.episode;
                // The id sits inside the progress key: "type_id[_sSeE]".
                const size_t us = key.find('_');
                if (us != std::string::npos) {
                    const size_t end = key.find('_', us + 1);
                    h.id = std::atoi(key.substr(us + 1, end == std::string::npos ? std::string::npos : end - us - 1)
                                         .c_str());
                }
                if (h.id != 0) {
                    add_history(&history, h, 200);
                    const std::vector<HistoryItem> snapshot = history;
                    lib->save_history(snapshot);
                }
            }
            if (done) done();
        });
}

void AppState::mark_watched_async(const std::string &key, bool on, std::function<void(bool)> done) {
    // Watched marks live in one map only this screen writes; a plain save is enough.
    Library *lib = library.get();
    wnk::async::run_then_post<bool>(
        ctx.pool(), ctx.dispatcher(), life.weak(), {},
        [lib, key, on](const wnk::async::CancellationToken &) {
            std::map<std::string, bool> map;
            lib->load_watched(&map);
            if (on) {
                map[key] = true;
            } else {
                map.erase(key);
            }
            return lib->save_watched(map);
        },
        [this, key, on, done = std::move(done)](bool ok) {
            if (ok) {
                if (on) {
                    watched[key] = true;
                } else {
                    watched.erase(key);
                }
            }
            if (done) done(ok);
        });
}

void AppState::store_token_async(std::string token, std::function<void(bool)> done) {
    wnk::storage::SecretStore *secrets_ptr = secrets;
    Tmdb *tmdb_ptr = tmdb.get();
    wnk::async::run_then_post<bool>(
        ctx.pool(), ctx.dispatcher(), life.weak(), {},
        [secrets_ptr, token](const wnk::async::CancellationToken &) {
            if (secrets_ptr == nullptr) return false;
            return secrets_ptr->put("tmdbtoken.v1", token) == wnk::storage::SecretStatus::Ok;
        },
        [this, tmdb_ptr, token = std::move(token), done = std::move(done)](bool ok) {
            // The token is a credential: it is wired into the client, never logged.
            if (ok && tmdb_ptr != nullptr) tmdb_ptr->set_token(token);
            has_token = ok;
            if (done) done(ok);
        });
}

void AppState::load_token_async(std::function<void(bool)> done) {
    wnk::storage::SecretStore *secrets_ptr = secrets;
    Tmdb *tmdb_ptr = tmdb.get();
    wnk::async::run_then_post<std::string>(
        ctx.pool(), ctx.dispatcher(), life.weak(), {},
        [secrets_ptr](const wnk::async::CancellationToken &) {
            std::string token;
            if (secrets_ptr != nullptr) secrets_ptr->get("tmdbtoken.v1", &token);
            return token;
        },
        [this, tmdb_ptr, done = std::move(done)](std::string token) {
            has_token = !token.empty();
            if (has_token && tmdb_ptr != nullptr) tmdb_ptr->set_token(std::move(token));
            if (done) done(has_token);
        });
}

void AppState::apply_current_theme() {
    apply_theme(app_config, theme_index(settings.theme), accent_index(settings.accent), &border);
}

}  // namespace streambert
