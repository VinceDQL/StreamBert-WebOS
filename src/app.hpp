// SPDX-License-Identifier: GPL-3.0-or-later
//
// Shared app state the screens pass between themselves: services, the library data in memory, and
// the callbacks a screen uses to open another one. The Delegate owns this and hands references out.
//
// AppState holds the worker Lifetime workers post through, so results for a destroyed app are
// dropped (the kit's async::Lifetime contract). The Delegate's AppConfig is where the theme lives;
// apply_current_theme() writes it there before the shell reads it at run().
#pragma once

#include "anilist.hpp"
#include "library.hpp"
#include "sources.hpp"
#include "theme.hpp"
#include "tmdb.hpp"
#include "wnk/app/app.hpp"
#include "wnk/storage/secret.hpp"
#include "wnk/ui/navigation.hpp"
#include "wnk/ui/ui.hpp"

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace streambert {

// The state every screen shares.
class AppState {
 public:
    AppState(wnk::app::Context &ctx, wnk::app::AppConfig &config)
        : ctx(ctx), app_config(config) {}

    wnk::app::Context &ctx;
    wnk::app::AppConfig &app_config;
    wnk::ui::Navigator *nav = nullptr;
    wnk::async::Lifetime life;  // worker results for a dead app are dropped

    // Services.
    std::unique_ptr<Tmdb> tmdb;
    std::unique_ptr<Library> library;
    wnk::storage::SecretStore *secrets = nullptr;  // owned by the Delegate
    std::shared_ptr<wnk::net::HttpTransport> media_http;  // cookie-keeping transport for streams

    // Settings and library state, loaded on start and refreshed after edits.
    Settings settings;
    std::map<std::string, Progress> progress;
    std::map<std::string, bool> watched;
    std::vector<SavedItem> watchlist;
    std::vector<HistoryItem> history;
    bool has_token = false;
    wnk::render::Color border = wnk::render::Color::hex(0x2A2A2AFF);  // the theme's --border

    // Screen-open callbacks the screens get instead of reaching into each other's headers.
    std::function<void(wnk::ui::Ui &, const MediaItem &)> open_details;
    std::function<void(wnk::ui::Ui &)> open_search;
    std::function<void(wnk::ui::Ui &)> open_settings;

    // Applies the saved theme/accent onto the AppConfig (call before run(), and after a settings
    // change; the kit re-reads the theme each frame, so a mid-run change shows at once).
    void apply_current_theme();

    // Persistence helpers that write through to DB8 on the pool and refresh the in-memory copy.
    void reload_library_async(std::function<void()> done);
    void save_settings_async(std::function<void()> done);
    void set_watchlisted_async(const SavedItem &item, bool on, std::function<void(bool)> done);
    void record_progress_async(const std::string &key, const Progress &p, std::function<void()> done);
    void mark_watched_async(const std::string &key, bool on, std::function<void(bool)> done);
    // Stores the TMDB token in the SecretStore (blocking put on the pool) and wires it into Tmdb.
    void store_token_async(std::string token, std::function<void(bool)> done);
    // Loads the token from the SecretStore at start; sets has_token and feeds Tmdb.
    void load_token_async(std::function<void(bool)> done);
};

// Indexes into theme_presets()/accent_presets() for the Settings screen.
int theme_index(const std::string &id);
int accent_index(const std::string &id);

}  // namespace streambert
