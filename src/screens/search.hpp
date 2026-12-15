// SPDX-License-Identifier: GPL-3.0-or-later
//
// Search: StreamBert's SearchModal as a full screen — a TextField (the TV's on-screen keyboard
// opens for it), a debounced /search/multi with AniList alongside it, a result grid, and the
// recent-search chips from storage. A newer query cancels the older request (SearchModal's
// controller + timer, via the kit's cancellation tokens); Back while typing leaves the field,
// Back afterwards pops the screen.
#pragma once

#include "../app.hpp"
#include "wnk/ui/collection.hpp"
#include "wnk/ui/forms.hpp"
#include "wnk/ui/widgets.hpp"

namespace streambert {

class SearchScreen : public wnk::ui::Screen {
 public:
    SearchScreen(AppState &state, wnk::ui::Navigator &nav);

 protected:
    void update(wnk::ui::Ui &ui, float dt) override;

 private:
    void run_query(const std::string &query);

    AppState &state_;
    wnk::ui::Navigator &nav_;
    wnk::async::Lifetime life_;
    wnk::async::CancellationSource cancel_;
    std::string pending_query_;
    double last_edit_ms_ = 0;

    wnk::ui::TextField *field_ = nullptr;
    wnk::ui::CollectionView *grid_ = nullptr;
    wnk::ui::Row *busy_ = nullptr;
    wnk::ui::Label *status_ = nullptr;
    std::vector<MediaItem> results_;
    std::vector<MediaItem> anilist_results_;
};

}  // namespace streambert
