// SPDX-License-Identifier: GPL-3.0-or-later
//
// Settings screen (see settings.hpp).
#include "settings.hpp"

#include "wnk/log.hpp"
#include "wnk/storage/secret.hpp"

#include <algorithm>

namespace streambert {

namespace {
const char *kCat = "streambert.settings";

std::vector<std::string> labels_of(const std::vector<ThemePreset> &presets) {
    std::vector<std::string> out;
    for (const ThemePreset &p : presets) out.push_back(p.label);
    return out;
}

std::vector<std::string> labels_of(const std::vector<AccentPreset> &presets) {
    std::vector<std::string> out;
    for (const AccentPreset &p : presets) out.push_back(p.label);
    return out;
}
}  // namespace

SettingsScreen::SettingsScreen(AppState &state, wnk::ui::Navigator &nav)
    : Screen("Settings"), state_(state), nav_(nav) {
    name = "settings";
    auto &scroll = add<wnk::ui::ScrollView>();
    scroll.set_width(wnk::ui::Dim::fill()).set_height(wnk::ui::Dim::fill());
    scroll.margin = 90;
    auto &col = scroll.add<wnk::ui::Column>(18);
    col.set_padding({40, 60, 100, 40});
    col.add<wnk::ui::Label>("Settings", wnk::ui::TextRole::Title);

    auto &rows = col.add<wnk::ui::Column>(6);
    rows.set_width(wnk::ui::Dim::fixed(1150)).set_align(wnk::ui::Align::Start, wnk::ui::Align::Start);

    // ── Appearance (AppearanceSettingsSection: THEME_PRESETS + ACCENT_PRESETS).
    theme_ = &rows.add<wnk::ui::Choice>("Theme", labels_of(theme_presets()), theme_index(state_.settings.theme),
                                        [this](wnk::ui::Ui &, int i) {
                                            state_.settings.theme = theme_presets()[static_cast<size_t>(i)].id;
                                            save();
                                            state_.ctx.ui().toast("Theme applied next time you open StreamBert");
                                        });
    theme_->name = "settings.theme";
    accent_ = &rows.add<wnk::ui::Choice>("Accent colour", labels_of(accent_presets()),
                                         accent_index(state_.settings.accent), [this](wnk::ui::Ui &, int i) {
                                             state_.settings.accent = accent_presets()[static_cast<size_t>(i)].id;
                                             save();
                                         });
    accent_->name = "settings.accent";

    // ── Content & language (TMDB metadata language; StreamBert's tmdbLanguage section).
    auto &lang = rows.add<wnk::ui::Choice>(
        "Metadata language", std::vector<std::string>{"English (en-US)", "Deutsch (de-DE)", "Français (fr-FR)",
                                                      "Español (es-ES)", "日本語 (ja-JP)"},
        0, [this](wnk::ui::Ui &, int i) {
            static const char *kTags[] = {"en-US", "de-DE", "fr-FR", "es-ES", "ja-JP"};
            state_.settings.language = kTags[i];
            if (state_.tmdb != nullptr) state_.tmdb->set_language(kTags[i]);
            save();
        });
    lang.name = "settings.language";
    const std::string tags[] = {"en-US", "de-DE", "fr-FR", "es-ES", "ja-JP"};
    for (int i = 0; i < 5; ++i) {
        if (state_.settings.language == tags[i]) lang.set_selected(i);
    }

    // ── Playback (playback sections; downloads settings absent by design).
    std::vector<std::string> source_labels;
    for (const PlayerSource &s : player_sources()) source_labels.push_back(s.label);
    int current = 0;
    for (size_t i = 0; i < player_sources().size(); ++i) {
        if (player_sources()[i].id == state_.settings.player_source) current = static_cast<int>(i);
    }
    source_ = &rows.add<wnk::ui::Choice>("Default source", source_labels, current, [this](wnk::ui::Ui &, int i) {
        state_.settings.player_source = player_sources()[static_cast<size_t>(i)].id;
        save();
    });
    source_->name = "settings.source";
    int anime_current = 0;
    for (size_t i = 0; i < player_sources().size(); ++i) {
        if (player_sources()[i].id == state_.settings.anime_source) anime_current = static_cast<int>(i);
    }
    anime_source_ = &rows.add<wnk::ui::Choice>("Anime source", source_labels, anime_current,
                                               [this](wnk::ui::Ui &, int i) {
                                                   state_.settings.anime_source =
                                                       player_sources()[static_cast<size_t>(i)].id;
                                                   save();
                                               });
    anime_source_->name = "settings.anime_source";
    dub_ = &rows.add<wnk::ui::Choice>("Anime audio", std::vector<std::string>{"Subbed", "Dubbed"},
                                      std::string_view(state_.settings.dub_mode) == "dub" ? 1 : 0,
                                      [this](wnk::ui::Ui &, int i) {
                                          state_.settings.dub_mode = i == 1 ? "dub" : "sub";
                                          save();
                                      });
    dub_->name = "settings.dub";
    autoplay_ = &rows.add<wnk::ui::Toggle>("Keep watching where you left off", true, [this](wnk::ui::Ui &, bool on) {
        state_.settings.history_enabled = on;
        save();
    });
    autoplay_->name = "settings.autoplay";
    watched_ = &rows.add<wnk::ui::Slider>("Mark watched after", 50, 100, 5,
                                          static_cast<float>(state_.settings.watched_threshold),
                                          [this](wnk::ui::Ui &, float v) {
                                              state_.settings.watched_threshold = static_cast<int>(v);
                                              watched_->set_format([v](float) {
                                                  return std::to_string(static_cast<int>(v)) + " %";
                                              });
                                              save();
                                          });
    watched_->name = "settings.watched";
    watched_->set_format([](float v) { return std::to_string(static_cast<int>(v)) + " %"; });

    // ── TMDB API key (UpdateModal's token entry; SetupScreen's dialog again).
    token_row_ = &rows.add<wnk::ui::ValueRow>("TMDB token", state_.has_token ? "Saved on this TV" : "Not set",
                                              [this](wnk::ui::Ui &ui) { open_token_dialog(ui); });
    token_row_->name = "settings.token";
    token_row_->set_description("The Read Access Token StreamBert talks to TMDB with");

    // ── About.
    col.add<wnk::ui::Label>("About", wnk::ui::TextRole::Title).set_padding({0, 24, 0, 0});
    col.add<wnk::ui::Label>(
            "StreamBert for webOS · metadata and posters from TMDB, anime metadata from AniList · "
            "streams come from the community sources in the Source picker. This app streams only; "
            "there are no downloads.")
        .set_max_lines(4)
        .set_muted(true);
}

void SettingsScreen::save() {
    state_.save_settings_async([this] {
        state_.apply_current_theme();
        state_.ctx.ui().toast("Theme applied");
    });
    WNK_LOGI(kCat, "settings saved");
}

// Re-entering the token runs the same validated flow as first launch (SetupScreen in a dialog).
void SettingsScreen::open_token_dialog(wnk::ui::Ui &ui) {
    auto d = std::make_unique<wnk::ui::Dialog>("TMDB token");
    wnk::ui::Dialog *dialog = d.get();
    auto &field = d->body().add<wnk::ui::TextField>("eyJhbGciOi...");
    field.name = "settings.token.field";
    field.set_max_length(512).set_width(wnk::ui::Dim::fill());
    d->add_button("Cancel");
    d->add_button("Save", [this, dialog, &field](wnk::ui::Ui &/*u*/) {
        const std::string token = field.text();
        if (token.empty()) return;
        // Store the token and verify it the same way SetupScreen does, on the pool.
        wnk::async::run_then_post<std::string>(
            state_.ctx.pool(), state_.ctx.dispatcher(), life_.weak(), {},
            [http = state_.ctx.http(), token](const wnk::async::CancellationToken &t) {
                if (!http) return std::string("unreachable");
                wnk::net::HttpRequest req;
                req.url = "https://api.themoviedb.org/3/configuration";
                req.headers.emplace_back("Authorization", "Bearer " + token);
                req.timeout_ms = 7000;
                const wnk::net::HttpResponse res = http->perform(req, t);
                if (res.status == 401 || res.status == 403) return std::string("invalid");
                return res.ok() ? std::string("ok") : std::string("error");
            },
            [this, dialog, token](const std::string &verdict) {
                if (verdict != "ok") {
                    state_.ctx.ui().toast(verdict == "invalid" ? "TMDB rejected that token" :
                                                                 "TMDB is unreachable right now");
                    return;
                }
                state_.store_token_async(token, [this](bool ok) {
                    if (ok) {
                        state_.apply_current_theme();
                        token_row_->set_value("Saved on this TV");
                        state_.ctx.ui().toast("TMDB token saved");
                    } else {
                        state_.ctx.ui().toast("Could not store the token on this TV");
                    }
                });
                dialog->dismiss(state_.ctx.ui());

                token_row_->set_value("Saved on this TV");
            });
        });
    ui.show_dialog(std::move(d));
    ui.focus(&field);
}

}  // namespace streambert
