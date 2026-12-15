// SPDX-License-Identifier: GPL-3.0-or-later
//
// Home: hero + rails, replicating StreamBert's HomePage — a backdrop hero for trending[0] with
// type/rating/year/overview, then "Continue Watching", "Trending Movies", "Trending TV",
// "Recommended" and "Top Rated" poster rails (StreamBert's HOME_ROWS order; the Downloads row is
// gone by design). Section titles use the .section-title look: bold display text with the rail
// below.
//
// Data: /trending/movie/week, /trending/tv/week, /movie/popular, /tv/popular, /movie/top_rated,
// plus /recommendations from recent history. Rails load on the pool; Back cancels; a failure keeps
// whatever is shown and offers Try again when nothing loaded yet.
#pragma once

#include "../app.hpp"
#include "wnk/ui/collection.hpp"
#include "wnk/ui/forms.hpp"
#include "wnk/ui/widgets.hpp"

namespace streambert {

class HomeScreen : public wnk::ui::Screen {
 public:
    HomeScreen(AppState &state, wnk::ui::Navigator &nav);

    void on_show(wnk::ui::Ui &ui) override;
    void on_resumed();

 private:
    static constexpr int kRailCount = 5;
    enum RailIndex { Continue = 0, TrendingMovies = 1, TrendingTV = 2, Recommended = 3, TopRated = 4 };

    struct Rail {
        const char *title = nullptr;
        std::vector<MediaItem> items;
        wnk::ui::CollectionView *view = nullptr;
        wnk::ui::Column *box = nullptr;
    };

    void refresh();
    void fill(size_t rail, std::vector<MediaItem> items);
    void fill_continue();
    void apply_trending(Page movies, Page tv, Page popular);
    void show_hero(const MediaItem &hero);
    void show_error(const std::string &message);

    AppState &state_;
    wnk::ui::Navigator &nav_;
    wnk::async::Lifetime life_;
    wnk::async::CancellationSource refresh_;

    wnk::ui::Column *hero_ = nullptr;
    wnk::ui::ImageView *hero_backdrop_ = nullptr;
    wnk::ui::Label *hero_type_ = nullptr, *hero_title_ = nullptr, *hero_meta_ = nullptr,
                   *hero_overview_ = nullptr;

    Rail rails_[kRailCount];
    wnk::ui::Column *rails_box_ = nullptr;
    wnk::ui::Row *loading_ = nullptr;
    wnk::ui::Column *error_ = nullptr;
    wnk::ui::Label *error_text_ = nullptr;
    wnk::ui::Button *retry_ = nullptr;
    bool requested_ = false;
    int64_t shown_at_ = 0;
};

}  // namespace streambert
