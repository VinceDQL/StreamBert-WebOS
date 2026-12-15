// SPDX-License-Identifier: GPL-3.0-or-later
//
// Setup / first launch: the TMDB Read Access Token screen, replicating StreamBert's SetupScreen —
// a token field, a validation request against /trending/movie/week, and the same failure messages
// (invalid token, access denied, timeout, unreachable). The token is saved in the SecretStore and
// never logged.
//
// "Skip" (onSkip) lets the viewer look around; every TMDB fetch then shows the setup prompt.
#pragma once

#include "../app.hpp"
#include "wnk/ui/widgets.hpp"

namespace streambert {

class SetupScreen : public wnk::ui::Screen {
 public:
    SetupScreen(AppState &state, wnk::storage::SecretStore *secrets,
                std::function<void(wnk::ui::Ui &)> on_saved, std::function<void(wnk::ui::Ui &)> on_skip);

    ~SetupScreen() override;

    void on_show(wnk::ui::Ui &ui) override;

 private:
    void validate(wnk::ui::Ui &ui);
    void show_error(const std::string &title, const std::string &body);

    AppState &state_;
    wnk::storage::SecretStore *secrets_;
    std::function<void(wnk::ui::Ui &)> on_saved_;
    std::function<void(wnk::ui::Ui &)> on_skip_;
    wnk::async::Lifetime life_;
    wnk::async::CancellationSource cancel_;
    wnk::ui::TextField *field_ = nullptr;
    wnk::ui::Button *save_ = nullptr, *skip_ = nullptr, *retry_ = nullptr;
    wnk::ui::Row *busy_ = nullptr;
    wnk::ui::Label *error_title_ = nullptr, *error_body_ = nullptr;
    bool validating_ = false;
};

}  // namespace streambert
