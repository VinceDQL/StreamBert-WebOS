// SPDX-License-Identifier: GPL-3.0-or-later
//
// Library & History: replicating LibraryPage without the Downloads tab — "Continue Watching"
// (in-progress items with a progress bar on the card), "Watchlist" (the saved list), and "History"
// (recently played). All three come from DB8 through AppState's in-memory copy; edits elsewhere
// refresh it. A Clear history control mirrors LibraryPage's privacy action.
#pragma once

#include "../app.hpp"
#include "wnk/ui/collection.hpp"
#include "wnk/ui/forms.hpp"
#include "wnk/ui/widgets.hpp"

namespace streambert {

class LibraryScreen : public wnk::ui::Screen {
 public:
    LibraryScreen(AppState &state, wnk::ui::Navigator &nav);

    void on_show(wnk::ui::Ui &ui) override;

 private:
    void rebuild();
    void confirm_clear_history(wnk::ui::Ui &ui);

    AppState &state_;
    wnk::ui::Navigator &nav_;
    wnk::async::Lifetime life_;

    wnk::ui::CollectionView *continue_grid_ = nullptr;
    wnk::ui::CollectionView *watchlist_grid_ = nullptr;
    wnk::ui::CollectionView *history_grid_ = nullptr;
    wnk::ui::Column *continue_box_ = nullptr, *watchlist_box_ = nullptr, *history_box_ = nullptr;
    wnk::ui::Label *empty_ = nullptr;
};

}  // namespace streambert
