// SPDX-License-Identifier: GPL-3.0-or-later
//
// Details: the MoviePage/TVPage detail layout — poster left, title/meta/genres/overview and the
// action row right, seasons and episodes for TV/anime, cast and trailer as dialogs (the modals).
//
// Buttons: Play (resolves the stream and pushes the player), Watchlist (saved toggle), Watched
// toggle, Trailer, Cast, and the source picker (a focusable list of PLAYER_SOURCES rows, StreamBert's
// source dropdown). TV/anime: a season Choice row and an episode CollectionView.
//
// Data: /{movie|tv}/ID?append_to_response=credits,videos,external_ids on the pool, cancelled on
// Back; for anime, an AniList search adds the AniList id the anime sources' routes take.
#pragma once

#include "../app.hpp"
#include "wnk/ui/collection.hpp"
#include "wnk/ui/forms.hpp"
#include "wnk/ui/widgets.hpp"

namespace streambert {

class DetailsScreen : public wnk::ui::Screen {
 public:
    DetailsScreen(AppState &state, const MediaItem &item);
    ~DetailsScreen() override;

    void on_show(wnk::ui::Ui &ui) override;

    // Opens the player with the current selection. `state.open_details` wired screens call this
    // through the Play button; the screen keeps it public so a relaunch deep link can reuse it.
    void play(wnk::ui::Ui &ui);
    void play_episode(wnk::ui::Ui &ui, int episode);

 private:
    void load();
    void fill(const Details &d);
    void load_anilist();
    void load_season(int season);
    void apply_source(std::string source_id);
    void open_cast(wnk::ui::Ui &ui);
    void open_trailer(wnk::ui::Ui &ui);
    void open_sources(wnk::ui::Ui &ui);
    void toggle_watchlist();
    void toggle_watched();
    void show_error(const std::string &message);
    void show_resolve_error(const std::string &message);
    std::string meta_line() const;

    AppState &state_;
    MediaItem item_;
    Details details_;
    bool loaded_ = false;
    bool is_anime_ = false;

    // AniList data for anime (the id and season list the anime routes need).
    AniListMedia anilist_;
    std::vector<AniListSeason> anilist_seasons_;
    int anilist_season_ = 1;   // 1-based season of the AniList chain
    bool has_anilist_ = false;

    int season_ = 1;
    std::vector<EpisodeInfo> episodes_;
    std::string source_id_;    // PLAYER_SOURCES id in use

    wnk::async::Lifetime life_;
    wnk::async::CancellationSource cancel_;

    wnk::ui::ImageView *poster_ = nullptr;
    wnk::ui::Label *title_ = nullptr, *meta_ = nullptr, *genres_ = nullptr, *overview_ = nullptr;
    wnk::ui::Button *play_ = nullptr, *watchlist_btn_ = nullptr, *watched_btn_ = nullptr,
                    *trailer_btn_ = nullptr, *cast_btn_ = nullptr, *sources_btn_ = nullptr;
    wnk::ui::Button *retry_ = nullptr;
    wnk::ui::Row *busy_ = nullptr;
    wnk::ui::Label *error_ = nullptr;
    wnk::ui::Choice *season_choice_ = nullptr;
    wnk::ui::CollectionView *episode_list_ = nullptr;
    wnk::ui::Column *episodes_box_ = nullptr;
    wnk::ui::Row *episodes_busy_ = nullptr;
};

}  // namespace streambert
