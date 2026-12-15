// SPDX-License-Identifier: GPL-3.0-or-later
//
// Details screen (see details.hpp).
#include "details.hpp"

#include "screens/player.hpp"
#include "wnk/log.hpp"

#include <algorithm>
#include <cstdio>

namespace streambert {

namespace {
const char *kCat = "streambert.details";

std::string year_of(const std::string &date) { return date.size() >= 4 ? date.substr(0, 4) : std::string(); }

std::string rating_text(float r) {
    if (r <= 0) return {};
    char b[16];
    std::snprintf(b, sizeof b, "%.1f", static_cast<double>(r));
    return b;
}
}  // namespace

DetailsScreen::DetailsScreen(AppState &state, const MediaItem &item)
    : Screen(item.title), state_(state), item_(item) {
    name = "details";
    source_id_ = item_.media_type != "movie" && item_.media_type != "tv" ? state_.settings.anime_source
                                                                          : state_.settings.player_source;
    if (find_source(source_id_) == nullptr) {
        const PlayerSource *fallback = default_source(item_.media_type == "anime");
        source_id_ = fallback != nullptr ? fallback->id : "vidrift";
    }

    set_padding({90, 70, 110, 50});
    auto &row = add<wnk::ui::Row>(56);

    auto &poster_col = row.add<wnk::ui::Column>(0);
    poster_col.set_width(wnk::ui::Dim::fixed(440));
    poster_ = &poster_col.add<wnk::ui::ImageView>(item_.poster);
    poster_->set_size(440, static_cast<int>(440 * kPosterAspect));
    poster_->set_align(wnk::ui::Align::Start, wnk::ui::Align::Start);
    poster_->set_background(std::nullopt, 8);

    auto &scroll = row.add<wnk::ui::ScrollView>();
    scroll.set_width(wnk::ui::Dim::fill());
    auto &col = scroll.add<wnk::ui::Column>(20);

    title_ = &col.add<wnk::ui::Label>(item_.title, wnk::ui::TextRole::Title);
    title_->set_max_lines(2);
    meta_ = &col.add<wnk::ui::Label>(meta_line());
    meta_->set_muted(true);
    genres_ = &col.add<wnk::ui::Label>();
    genres_->set_muted(true);
    overview_ = &col.add<wnk::ui::Label>(item_.overview);
    overview_->set_max_lines(6);

    auto &buttons = col.add<wnk::ui::Row>(20);
    buttons.set_padding({0, 10, 0, 10});
    play_ = &buttons.add<wnk::ui::Button>("Play", [this](wnk::ui::Ui &ui) { play(ui); });
    play_->name = "details.play";
    watchlist_btn_ = &buttons.add<wnk::ui::Button>("Add to Watchlist", [this](wnk::ui::Ui &) { toggle_watchlist(); });
    watchlist_btn_->name = "details.watchlist";
    watched_btn_ = &buttons.add<wnk::ui::Button>("Mark Watched", [this](wnk::ui::Ui &) { toggle_watched(); });
    watched_btn_->name = "details.watched";
    trailer_btn_ = &buttons.add<wnk::ui::Button>("Trailer", [this](wnk::ui::Ui &ui) { open_trailer(ui); });
    trailer_btn_->name = "details.trailer";
    cast_btn_ = &buttons.add<wnk::ui::Button>("Cast", [this](wnk::ui::Ui &ui) { open_cast(ui); });
    cast_btn_->name = "details.cast";
    sources_btn_ = &buttons.add<wnk::ui::Button>("Source", [this](wnk::ui::Ui &ui) { open_sources(ui); });
    sources_btn_->name = "details.sources";

    busy_ = &col.add<wnk::ui::Row>(20);
    busy_->add<wnk::ui::Spinner>(48);
    busy_->add<wnk::ui::Label>("Loading details…").set_muted(true);

    error_ = &col.add<wnk::ui::Label>();
    error_->set_max_lines(3).set_visible(false);
    retry_ = &col.add<wnk::ui::Button>("Try again", [this](wnk::ui::Ui &) { load(); });
    retry_->name = "details.retry";
    retry_->set_align(wnk::ui::Align::Start, wnk::ui::Align::Start);
    retry_->set_visible(false);

    // TV and anime: season picker and episode list.
    episodes_box_ = &col.add<wnk::ui::Column>(14);
    episodes_box_->set_visible(false);
    season_choice_ = &episodes_box_->add<wnk::ui::Choice>(
        "Season", std::vector<std::string>{"Season 1"}, 0, [this](wnk::ui::Ui &, int i) {
            season_ = i + 1;
            load_season(season_);
        });
    season_choice_->name = "details.season";
    episodes_busy_ = &episodes_box_->add<wnk::ui::Row>(16);
    episodes_busy_->add<wnk::ui::Spinner>(36);
    episodes_busy_->add<wnk::ui::Label>("Loading episodes…", wnk::ui::TextRole::Small).set_muted(true);
    episodes_busy_->set_visible(false);
    episode_list_ = &episodes_box_->add<wnk::ui::CollectionView>(
        wnk::ui::Axis::Vertical, 1, wnk::Size{1100, 84}, 10);
    episode_list_->set_width(wnk::ui::Dim::fixed(1100));
    episode_list_->name = "details.episodes";
    episode_list_->on_activate = [this](wnk::ui::Ui &ui, size_t i) {
        if (i < episodes_.size()) {
            season_ = episodes_[i].season;
            play_episode(ui, episodes_[i].episode);
        }
    };
}

DetailsScreen::~DetailsScreen() {
    // Leaving while anything loads: stop the transfers (Example C's DetailsScreen).
    cancel_.cancel();
}

void DetailsScreen::on_show(wnk::ui::Ui &ui) {
    Screen::on_show(ui);
    if (!loaded_) load();
}

std::string DetailsScreen::meta_line() const {
    std::string out = year_of(item_.date);
    if (item_.rating > 0) out += (out.empty() ? "" : "  ·  ") + rating_text(item_.rating);
    if (!details_.status.empty()) out += (out.empty() ? "" : "  ·  ") + details_.status;
    if (details_.runtime > 0) out += (out.empty() ? "" : "  ·  ") + std::to_string(details_.runtime) + " min";
    return out;
}

void DetailsScreen::load() {
    cancel_ = wnk::async::CancellationSource();
    busy_->set_visible(true);
    error_->set_visible(false);
    retry_->set_visible(false);
    Tmdb *tmdb = state_.tmdb.get();
    const wnk::async::CancellationSource load_cancel = wnk::async::CancellationSource();
    cancel_ = load_cancel;
    const char *kind = item_.media_type == "tv" ? "tv" : "movie";
    const int id = item_.id;
    wnk::async::run_then_post<Details>(
        state_.ctx.pool(), state_.ctx.dispatcher(), life_.weak(), load_cancel.token(),
        [tmdb, kind, id](const wnk::async::CancellationToken &t) {
            Details d;
            if (tmdb != nullptr) tmdb->details(kind, id, t, &d);
            return d;
        },
        [this](Details d) {
            busy_->set_visible(false);
            if (d.item.id == 0) {
                show_error("TMDB has no details for this title.");
                return;
            }
            loaded_ = true;
            details_ = std::move(d);
            is_anime_ = is_anime(details_) || item_.media_type == "anime";
            fill(details_);
            if (is_anime_) load_anilist();
        });
}

void DetailsScreen::fill(const Details &d) {
    title_->set_text(d.item.title);
    meta_->set_text(meta_line());
    std::string genres;
    for (const std::string &g : d.genres) genres += (genres.empty() ? "" : ", ") + g;
    genres_->set_text(genres);
    if (!d.item.overview.empty() || d.item.overview != item_.overview) overview_->set_text(d.item.overview);
    if (!d.item.poster.empty()) poster_->set_url(d.item.poster);
    if (!d.trailer_key.empty() && trailer_btn_ != nullptr) trailer_btn_->set_enabled(true);

    // TV and anime get the season picker; movies fold the section away.
    const bool episodic = item_.media_type == "tv" || is_anime_;
    if (episodic && !d.seasons.empty()) {
        std::vector<std::string> names;
        for (const SeasonInfo &s : d.seasons) {
            names.push_back(s.name.empty() ? "Season " + std::to_string(s.number) : s.name);
        }
        season_choice_->set_options(names, 0);
        season_ = d.seasons.front().number > 0 ? d.seasons.front().number : 1;
        episodes_box_->set_visible(true);
        load_season(season_);
    }
}

void DetailsScreen::load_anilist() {
    if (!state_.ctx.http()) return;
    // AniList search by title (fetchAnilistData): gives the AniList id and the SEQUEL chain.
    wnk::async::run_then_post<AniListResult>(
        state_.ctx.pool(), state_.ctx.dispatcher(), life_.weak(), cancel_.token(),
        [http = state_.ctx.http(), title = details_.item.title](const wnk::async::CancellationToken &t) {
            return anilist_search(http, title, t);
        },
        [this](AniListResult r) {
            if (!r.ok) return;
            anilist_ = r.media;
            anilist_seasons_ = r.seasons;
            has_anilist_ = true;
            // The AniList chain replaces the season list for anime: each season is its own entry.
            if (anilist_seasons_.size() > 1) {
                std::vector<std::string> names;
                for (const AniListSeason &s : anilist_seasons_) {
                    names.push_back("Season " + std::to_string(s.season_num) +
                                    (s.title.empty() ? "" : " · " + s.title));
                }
                season_choice_->set_options(names, 0);
            }
        });
}

void DetailsScreen::load_season(int season) {
    if (item_.media_type != "tv" && !is_anime_) return;
    if (!episodes_.empty() && episodes_.front().season == season) return;
    episodes_busy_->set_visible(true);
    episode_list_->set_items(0, [](wnk::ui::Ui &, size_t) { return nullptr; });
    Tmdb *tmdb = state_.tmdb.get();
    const int tv_id = item_.id;
    const wnk::async::CancellationSource sc = wnk::async::CancellationSource();
    cancel_ = sc;
    wnk::async::run_then_post<std::vector<EpisodeInfo>>(
        state_.ctx.pool(), state_.ctx.dispatcher(), life_.weak(), sc.token(),
        [tmdb, tv_id, season](const wnk::async::CancellationToken &t) {
            std::vector<EpisodeInfo> out;
            if (tmdb != nullptr) tmdb->season(tv_id, season, t, &out);
            return out;
        },
        [this, season](std::vector<EpisodeInfo> eps) {
            episodes_busy_->set_visible(false);
            episodes_ = std::move(eps);
            season_ = season;
            episode_list_->set_items(episodes_.size(), [this](wnk::ui::Ui &, size_t i) {
                const EpisodeInfo &e = episodes_[i];
                char num[24];
                std::snprintf(num, sizeof num, "%d", e.episode);
                auto btn = std::make_unique<wnk::ui::Button>(std::string(num) + "  ·  " +
                                                             (e.name.empty() ? "Episode " + std::string(num) : e.name));
                btn->name = "details.ep." + std::to_string(i);
                return btn;
            });
            episode_list_->on_activate = [this](wnk::ui::Ui &ui, size_t i) {
                if (i < episodes_.size()) play_episode(ui, episodes_[i].episode);
            };
        });
}

void DetailsScreen::apply_source(std::string source_id) {
    source_id_ = std::move(source_id);
    // Persist: PLAYER_SOURCE / anime choice per kind (App.jsx stores one playerSource with the
    // anime default separate).
    if (item_.media_type != "movie" && item_.media_type != "tv") {
        state_.settings.anime_source = source_id_;
    } else if (is_anime_) {
        state_.settings.anime_source = source_id_;
    } else {
        state_.settings.player_source = source_id_;
    }
    state_.save_settings_async({});  // fire and forget
}

void DetailsScreen::open_sources(wnk::ui::Ui &ui) {
    auto d = std::make_unique<wnk::ui::Dialog>("Streaming source",
                                               "Where the stream comes from. HiAnime resolves episodes itself.");
    wnk::ui::Dialog *dialog = d.get();
    auto &body = d->body();
    wnk::ui::Button *current = nullptr;
    for (const PlayerSource &s : player_sources()) {
        const bool on = source_id_ == s.id;
        std::string label = s.label;
        if (s.tag != nullptr) label += std::string("  ·  ") + s.tag;
        if (on) label += "  ·  current";
        auto &b = body.add<wnk::ui::Button>(label, [this, dialog, id = std::string(s.id)](wnk::ui::Ui &u) {
            apply_source(id);
            dialog->dismiss(u);
        });
        b.set_width(wnk::ui::Dim::fill());
        b.name = std::string("sources.") + s.id;
        if (on) current = &b;
    }
    d->add_button("Close");
    ui.show_dialog(std::move(d));
    if (current != nullptr) ui.focus(current);
}

void DetailsScreen::open_cast(wnk::ui::Ui &ui) {
    if (details_.cast.empty()) {
        ui.toast("No cast information");
        return;
    }
    auto d = std::make_unique<wnk::ui::Dialog>("Cast & crew");
    wnk::ui::Dialog *dialog = d.get();
    auto &body = d->body();
    size_t count = std::min<size_t>(details_.cast.size(), 12);
    for (size_t i = 0; i < count; ++i) {
        const CastMember &c = details_.cast[i];
        const std::string line = c.person + (c.character.empty() ? "" : "  as  " + c.character);
        auto &b = body.add<wnk::ui::Button>(line, [dialog](wnk::ui::Ui &u) { dialog->dismiss(u); });
        b.set_width(wnk::ui::Dim::fill());
        b.name = "cast." + std::to_string(i);
    }
    d->add_button("Close");
    ui.show_dialog(std::move(d));
}

// TrailerModal: the YouTube trailer. The kit has no web view, so the trailer opens in the TV's
// browser through ctx.open_url (the guide's "Open a web page" row).
void DetailsScreen::open_trailer(wnk::ui::Ui &ui) {
    if (details_.trailer_key.empty()) {
        ui.toast("No trailer on TMDB");
        return;
    }
    state_.ctx.open_url("https://www.youtube.com/watch?v=" + details_.trailer_key);
}

void DetailsScreen::toggle_watchlist() {
    SavedItem s;
    s.id = item_.id;
    s.media_type = item_.media_type;
    s.title = details_.item.title.empty() ? item_.title : details_.item.title;
    s.poster = details_.item.poster.empty() ? item_.poster : details_.item.poster;
    s.date = details_.item.date.empty() ? item_.date : details_.item.date;
    s.rating = details_.item.rating > 0 ? details_.item.rating : item_.rating;
    const bool on = !watchlist_contains(state_.watchlist, s.id, s.media_type);
    watchlist_btn_->set_enabled(false);
    state_.set_watchlisted_async(s, on, [this, on](bool ok) {
        watchlist_btn_->set_enabled(true);
        watchlist_btn_->set_text(on ? "In Watchlist  ·  Remove" : "Add to Watchlist");
        state_.ctx.ui().toast(ok ? (on ? "Added to your list" : "Removed from your list")
                                 : "Could not save (no storage on this TV)");
    });
}

void DetailsScreen::toggle_watched() {
    const std::string key = progress_key(item_.id, item_.media_type, season_, 0);
    const bool on = state_.watched.find(key) == state_.watched.end();
    watched_btn_->set_enabled(false);
    state_.mark_watched_async(key, on, [this, on, key](bool ok) {
        watched_btn_->set_enabled(true);
        watched_btn_->set_text(on ? "Watched  ·  Unmark" : "Mark Watched");
        if (ok && on) {
            Progress p;
            p.pct = 100;
            p.type = item_.media_type;
            p.title = details_.item.title.empty() ? item_.title : details_.item.title;
            p.poster = details_.item.poster.empty() ? item_.poster : details_.item.poster;
            p.updated = static_cast<int64_t>(std::time(nullptr));
            p.season = season_;
            state_.record_progress_async(key, p, {});
        }
    });
}

void DetailsScreen::show_error(const std::string &message) {
    busy_->set_visible(false);
    error_->set_text(message).set_visible(true);
    retry_->set_visible(true);
}

void DetailsScreen::show_resolve_error(const std::string &message) {
    play_->set_enabled(true);
    state_.ctx.ui().toast(message);
}

// The resolve step of every Play: stream resolution runs on the pool with a cancellation token the
// screen owns (Back cancels), then the player screen opens with the URL it produced.
void DetailsScreen::play_episode(wnk::ui::Ui &ui, int episode) {
    const PlayerSource *src = find_source(source_id_);
    if (src == nullptr) src = default_source(is_anime_);
    if (src == nullptr) {
        ui.toast("No source available");
        return;
    }
    play_->set_enabled(false);
    const bool anime = is_anime_ || item_.media_type == "anime";
    // Anime: the episode number within the AniList chain entry (TVPage's adjustedEpisodeNumber).
    int anilist_id = 0, anilist_episode = episode;
    if (anime && has_anilist_ && !anilist_seasons_.empty()) {
        const int chain = std::min(anilist_season_, static_cast<int>(anilist_seasons_.size()));
        anilist_id = anilist_seasons_[static_cast<size_t>(chain) - 1].id;
        anilist_episode = episode;
    }
    const std::string title = details_.item.title.empty() ? item_.title : details_.item.title;
    const std::string tmdb_id = std::to_string(item_.id);
    const std::string imdb = details_.imdb_id;
    const int season = item_.media_type == "movie" ? 0 : (anime && has_anilist_ ? 0 : season_);
    const char *dub = state_.settings.dub_mode.c_str();
    const char *sub_lang = state_.settings.subtitle_lang.c_str();
    (void)sub_lang;

    struct Resolved {
        StreamResult result;
        int episode = 0;
    };
    wnk::async::run_then_post<Resolved>(
        state_.ctx.pool(), state_.ctx.dispatcher(), life_.weak(), cancel_.token(),
        [http = state_.media_http, src, type = item_.media_type, tmdb_id, imdb, season, episode, title, anilist_id,
         anilist_episode, dub, anime](const wnk::async::CancellationToken &t) {
            Resolved r;
            r.episode = episode;
            // Anime rides the HiAnime pipeline or the anime-capable sources' AniList routes.
            const PlayerSource &use = anime && std::string_view(src->id) != "hianime" &&
                                              std::string_view(src->tag) != std::string_view("ANIME") &&
                                              !src->supports_anime
                                          ? *default_source(true)
                                          : *src;
            r.result = resolve_stream(http, use, anime ? "anime" : type, tmdb_id, imdb, season, episode, title,
                                      anilist_id, anilist_episode, dub, /*allow_fallback=*/true, t);
            return r;
        },
        [this, episode, title](Resolved r) {
            play_->set_enabled(true);
            if (!r.result.ok || r.result.stream.url.empty()) {
                show_resolve_error(r.result.error.empty() ? "No source could play this title." : r.result.error);
                return;
            }
            WNK_LOGI(kCat, "resolved %s s%de%d via %s", title.c_str(), season_, episode,
                     r.result.stream.source_label.c_str());
            // Player opens with the stream; it owns progress recording from here.
            state_.nav->push(state_.ctx.ui(), std::make_unique<PlayerScreen>(state_, r.result.stream, title,
                                                                             item_, season_, episode));
        });
}

// The Play button: movies play straight away; episodic titles open at their first episode (the
// viewer picks a specific one from the episode list, which routes through play_episode too).
void DetailsScreen::play(wnk::ui::Ui &ui) {
    if (item_.media_type == "tv" || is_anime_) {
        play_episode(ui, 1);
        return;
    }
    play_episode(ui, 0);
}

}  // namespace streambert
