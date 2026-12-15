// SPDX-License-Identifier: GPL-3.0-or-later
//
// Settings: StreamBert's SettingsPage with the sections that map onto a TV — Appearance (theme and
// accent presets), Content & Language (TMDB metadata language), Playback (default sources, sub/dub,
// autoplay next, watched threshold, age limit), API key (re-enter the token), and About. The
// Downloads section, Discord RPC, backup/restore and notification sections do not apply to a TV
// and are left out; nothing download-related exists anywhere.
//
// Rows are the kit's form controls (Toggle, Choice, Slider, ValueRow); each change writes through
// to DB8 on the pool and applies at once where the kit can (theme/accent need the next launch's
// shell re-read, so they are stored and shown as "applies next time you open StreamBert").
#pragma once

#include "../app.hpp"
#include "wnk/ui/collection.hpp"
#include "wnk/ui/forms.hpp"
#include "wnk/ui/widgets.hpp"

namespace streambert {

class SettingsScreen : public wnk::ui::Screen {
 public:
    SettingsScreen(AppState &state, wnk::ui::Navigator &nav);

 private:
    void save();
    void open_token_dialog(wnk::ui::Ui &ui);

    AppState &state_;
    wnk::ui::Navigator &nav_;
    wnk::async::Lifetime life_;

    wnk::ui::Choice *theme_ = nullptr, *accent_ = nullptr;
    wnk::ui::Toggle *autoplay_ = nullptr;
    wnk::ui::Slider *watched_ = nullptr;
    wnk::ui::Choice *dub_ = nullptr;
    wnk::ui::Choice *source_ = nullptr, *anime_source_ = nullptr;
    wnk::ui::ValueRow *token_row_ = nullptr;
    wnk::ui::Toggle *history_toggle_ = nullptr;
};

}  // namespace streambert
