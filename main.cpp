// SPDX-License-Identifier: GPL-3.0-or-later
//
// StreamBert WebOS — a native webOS TV app replicating the truelockmc/streambert Electron app's
// streaming UI on the webos-native-app-kit. Streaming only: no downloads anywhere in this app.
//
//   ┌────┬─────────────────────────────────────────────────────────┐
//   │ S  │  Hero (trending[0] backdrop)                            │
//   │ e  │  Continue Watching  [card][card][card]…                 │  rails (virtualised)
//   │ a  │  Trending Movies    [card][card][card]…                 │
//   │ r  │  Trending TV        [card][card][card]…                 │
//   │ c  │  …                                                      │
//   │ h  │                                                         │
//   │ H  │                                                         │
//   │ L  │                                                         │
//   │ S  │                                                         │
//   └────┴─────────────────────────────────────────────────────────┘
//
// The sidebar is StreamBert's icon rail widened for the TV: Search, Home, Library & History,
// Settings. It is a focus scope with restore, so Right leaves into the content and Left returns
// (Example B's pattern). Sections switch on focus with the D-pad, on click with the pointer.
//
// First launch without a TMDB token pushes the Setup screen on top; every other launch goes Home.
// Player lifecycle, screen wake and Back semantics follow Example D; network/storage/pool work
// follows Example C.
#include "src/app.hpp"
#include "src/screens/details.hpp"
#include "src/screens/home.hpp"
#include "src/screens/library.hpp"
#include "src/screens/player.hpp"
#include "src/screens/search.hpp"
#include "src/screens/settings.hpp"
#include "src/screens/setup.hpp"
#include "src/theme.hpp"
#include "wnk/log.hpp"
#include "wnk/media/ndl_backend.hpp"
#include "wnk/platform/process.hpp"
#include "wnk/storage/secret.hpp"

#include <nlohmann/json.hpp>

#include <memory>

namespace {

using namespace wnk::ui;
using wnk::input::Action;

constexpr const char *kFallbackAppId = "org.streambert.webos";
constexpr const char *kCat = "streambert";

// Sidebar entry: select on focus with the D-pad, on click with the pointer (Example B's NavItem).
class NavItem : public Button {
 public:
    NavItem(std::string text, std::function<void(Ui &)> on_select)
        : Button(std::move(text)), on_select_(std::move(on_select)) {
        set_align(Align::Stretch, Align::Start);
        set_on_click(on_select_);
    }
    void on_focus_changed(Ui &ui, bool focused) override {
        if (focused && on_select_ && ui.focus_source() != FocusSource::Pointer) on_select_(ui);
    }
    bool selected = false;

 protected:
    void draw(Ui &ui) override {
        Button::draw(ui);
        if (!selected) return;
        const wnk::Rect f = frame();
        ui.renderer().fill_rect({f.x + 14, f.y + f.h * 0.3f, 6, f.h * 0.4f}, ui.fade(ui.theme().accent), 3);
    }

 private:
    std::function<void(Ui &)> on_select_;
};

// The single content host: one Screen whose visible child swaps when a sidebar entry gains focus,
// with focus restored per section (the scope's restore). Details, player and search are pushed on
// the navigator; the four sidebar sections live here as StreamBert's page state did.
class MainScreen : public Screen {
 public:
    MainScreen(streambert::AppState &state) : Screen("StreamBert"), state_(state) {
        name = "main";
        auto &row = add<Row>(0);

        auto &sidebar = row.add<Column>(16);
        sidebar.set_width(Dim::fixed(300));
        sidebar.set_padding({40, 70, 40, 40});
        sidebar.set_focus_scope(false, true);  // Right leaves the sidebar; Back restores into it
        sidebar.set_background(wnk::render::Color::hex(0x111111FF));
        sidebar.add<Label>("StreamBert", TextRole::Title).set_padding({4, 0, 10, 12});

        content_ = &row.add<View>();
        content_->set_width(Dim::fill());
        content_->set_padding({50, 40, 0, 0});

        home_ = &content_->add<streambert::HomeScreen>(state_, *state_.nav);
        library_ = &content_->add<streambert::LibraryScreen>(state_, *state_.nav);
        settings_ = &content_->add<streambert::SettingsScreen>(state_, *state_.nav);
        sections_ = {home_, library_, settings_};
        // Search opens the pushed screen only on OK or click, never on focus: the Navigator's
        // initial focus would otherwise boot the app into Search (seen in the first host run).
        items_ = {&sidebar.add<NavItem>("Search", [](Ui &) {}),
                  &sidebar.add<NavItem>("Home", [this](Ui &) { show_section(0); }),
                  &sidebar.add<NavItem>("Library & History", [this](Ui &) { show_section(1); }),
                  &sidebar.add<NavItem>("Settings", [this](Ui &) { show_section(2); })};
        for (size_t i = 0; i < items_.size(); ++i) {
            items_[i]->name = "nav." + std::to_string(i);
            items_[i]->selected = i == 1;  // Home starts selected
        }
        items_[0]->selected = false;
        items_[0]->set_on_click([this](Ui &ui) { open_search(ui); });
        library_->set_visible(false);
        settings_->set_visible(false);
        show_section(0);
    }

    View &first_focusable() { return *items_[1]; }

    void show_section(int i) {
        if (i == current_) return;
        current_ = i;
        sections_[static_cast<size_t>(i)]->set_visible(true);
        for (size_t s = 0; s < sections_.size(); ++s) {
            if (static_cast<int>(s) != i) sections_[s]->set_visible(false);
        }
        for (size_t s = 0; s < items_.size(); ++s) items_[s]->selected = static_cast<int>(s) == i;
    }

    void open_search(Ui &ui) { state_.open_search(ui); }

    streambert::HomeScreen *home() { return home_; }

 private:
    streambert::AppState &state_;
    View *content_ = nullptr;
    std::vector<View *> sections_;
    std::vector<NavItem *> items_;
    streambert::HomeScreen *home_ = nullptr;
    streambert::LibraryScreen *library_ = nullptr;
    streambert::SettingsScreen *settings_ = nullptr;
    int current_ = -1;
};

class StreamBertApp : public wnk::app::Delegate {
 public:
    explicit StreamBertApp(wnk::app::AppConfig &config) : config_(config) {}

    void on_start(wnk::app::Context &ctx) override {
        state_ = std::make_unique<streambert::AppState>(ctx, config_);

        // Services. AppConfig::http/storage are on; the cookie-keeping transport is for streams.
        std::string curl_error;
        wnk::net::CurlOptions co;
        co.user_agent = "StreamBert/1.0";
        co.cookies = true;
        state_->media_http = wnk::net::make_curl_transport(co, &curl_error);
        if (!state_->media_http) WNK_LOGW(kCat, "no streaming transport: %s", curl_error.c_str());
        state_->library = std::make_unique<streambert::Library>(ctx.store());
        static wnk::storage::SecretStore secrets(*ctx.store(), wnk::storage::luna_keymanager3(),
                                                 std::string(ctx.launch().app_id) + ".secrets.v1");
        state_->secrets = &secrets;
        state_->tmdb = std::make_unique<streambert::Tmdb>(ctx.http(), state_->settings.language);
        if (ctx.store() == nullptr) WNK_LOGW(kCat, "no store: settings and library are session-only");

        Ui &ui = ctx.ui();
        state_->nav = &ui.root().add<Navigator>();
        state_->nav->on_change = [](Ui &, Screen &s) { WNK_LOGI(kCat, "screen %s", s.title().c_str()); };

        // Screen-open callbacks (wired before the main screen builds its rails).
        state_->open_details = [this](Ui &u, const streambert::MediaItem &item) {
            state_->nav->push(u, std::make_unique<streambert::DetailsScreen>(*state_, item));
        };
        state_->open_search = [this](Ui &u) {
            state_->nav->push(u, std::make_unique<streambert::SearchScreen>(*state_, *state_->nav));
        };

        main_ = &static_cast<MainScreen &>(state_->nav->push(ui, std::make_unique<MainScreen>(*state_)));
        ui.focus(&main_->first_focusable());

        // Settings and library load off the main thread; the token gates the setup prompt.
        state_->load_token_async([this](bool have_token) {
            state_->has_token = have_token;
            // Apply saved theme/accent now that settings are loaded.
            state_->apply_current_theme();
            if (!have_token) {
                // SetupScreen on top; saving pops it and Home's rails can then load.
                state_->nav->push(state_->ctx.ui(),
                                  std::make_unique<streambert::SetupScreen>(
                                      *state_, state_->secrets,
                                      [this](Ui &u) {
                                          state_->apply_current_theme();
                                          state_->nav->pop(u);
                                      },
                                      [this](Ui &u) { state_->nav->pop(u); }));
            }
            state_->reload_library_async(nullptr);
        });
    }

    // Leaving the app: pause and release the decoder (Example D).
    void on_lifecycle(wnk::app::Context &, const wnk::app::Lifecycle::Transition &t) override {
        if (t.to == wnk::app::State::Suspended) {
            if (auto *p = dynamic_cast<streambert::PlayerScreen *>(state_->nav->top())) p->pause_for_background();
            if (wnk::platform::kIsWebOS) wnk::media::NdlBackend::set_app_foreground(false);
        } else if (t.to == wnk::app::State::Resuming) {
            if (wnk::platform::kIsWebOS) wnk::media::NdlBackend::set_app_foreground(true);
        } else if (t.from == wnk::app::State::Resuming && t.to == wnk::app::State::Running) {
            if (auto *p = dynamic_cast<streambert::PlayerScreen *>(state_->nav->top())) {
                p->return_from_background();
            } else if (main_ != nullptr) {
                main_->home()->on_resumed();
            }
        }
    }

    void on_stop(wnk::app::Context &) override {
        if (state_ == nullptr || state_->nav == nullptr) return;
        if (auto *p = dynamic_cast<streambert::PlayerScreen *>(state_->nav->top())) p->stop_for_shutdown();
    }

 private:
    wnk::app::AppConfig &config_;
    std::unique_ptr<streambert::AppState> state_;
    MainScreen *main_ = nullptr;
};

}  // namespace

int main(int argc, char **argv) {
    wnk::app::AppConfig config;
    config.fallback_app_id = kFallbackAppId;
    config.title = "StreamBert";
    config.script_env_prefix = "STREAMBERT";
    config.http = true;                     // TMDB, AniList, stream providers, posters
    config.http_cache = true;               // posters and API replies cache on disk
    config.images = true;                   // poster/backdrop ImageView loading
    config.storage = true;                  // DB8: settings, progress, watchlist, history
    config.worker_threads = 4;              // posters and API requests share the pool (Example C)
    config.image_memory_bytes = 96u << 20;  // poster grids are the app's main memory consumer
    config.texture_bytes = 96u << 20;

    // Font paths relative to app directory (fonts/ copied by wnk_add_webos_package EXTRA_DIRS).
    config.font_regular = "fonts/AtkinsonHyperlegible-Regular.ttf";
    config.font_bold = "fonts/AtkinsonHyperlegible-Bold.ttf";

    // StreamBert's dark + red defaults (AppConfig::theme before run()).
    streambert::apply_theme(config, 0, 0, nullptr);

    return wnk::app::run(argc, argv, config, [&config] { return std::make_unique<StreamBertApp>(config); });
}
