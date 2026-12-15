// SPDX-License-Identifier: GPL-3.0-or-later
//
// Home screen (see home.hpp).
#include "home.hpp"

#include "wnk/log.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <cstdlib>

namespace streambert {

namespace {
const char *kCat = "streambert.home";
constexpr int64_t kStaleSeconds = 15 * 60;
constexpr size_t kRailLength = 20;
}  // namespace

HomeScreen::HomeScreen(AppState &state, wnk::ui::Navigator &nav) : Screen("home"), state_(state), nav_(nav) {
    name = "home";
    auto &scroll = add<wnk::ui::ScrollView>();
    scroll.set_width(wnk::ui::Dim::fill()).set_height(wnk::ui::Dim::fill());
    scroll.margin = 100;
    auto &col = scroll.add<wnk::ui::Column>(32);
    col.set_padding({40, 50, 100, 40});

    // ── Hero (StreamBert .hero, 500 px tall on the desktop's ~900 px viewport; scaled up here).
    hero_ = &col.add<wnk::ui::Column>(10);
    hero_->set_visible(false);
    hero_backdrop_ = &hero_->add<wnk::ui::ImageView>();
    hero_backdrop_->set_width(wnk::ui::Dim::fill()).set_height(wnk::ui::Dim::fixed(480));
    hero_backdrop_->set_fit(wnk::ui::ImageFit::Cover);
    auto &info = hero_->add<wnk::ui::Column>(8);
    info.set_padding({10, 24, 0, 0});
    hero_type_ = &info.add<wnk::ui::Label>("", wnk::ui::TextRole::Small);
    hero_type_->set_bold(true);
    hero_title_ = &info.add<wnk::ui::Label>("", wnk::ui::TextRole::Title);
    hero_title_->set_max_lines(1);
    hero_meta_ = &info.add<wnk::ui::Label>("", wnk::ui::TextRole::Small);
    hero_meta_->set_muted(true);
    hero_overview_ = &info.add<wnk::ui::Label>("", wnk::ui::TextRole::Small);
    hero_overview_->set_max_lines(2).set_muted(true);

    // ── Rails in StreamBert's row order.
    rails_box_ = &col.add<wnk::ui::Column>(28);
    const char *titles[kRailCount] = {"Continue Watching", "Trending Movies", "Trending TV", "Recommended",
                                      "Top Rated"};
    for (int r = 0; r < kRailCount; ++r) {
        rails_[r].title = titles[r];
        rails_[r].box = &rails_box_->add<wnk::ui::Column>(12);
        rails_[r].box->add<wnk::ui::Label>(titles[r]).set_bold(true).set_font_size(38);
        wnk::ui::CollectionView &view =
            rails_[r].box->add<wnk::ui::CollectionView>(wnk::ui::Axis::Horizontal, 1, kPosterCell, kRailSpacing);
        view.set_width(wnk::ui::Dim::fill());
        view.name = std::string("rail.") + titles[r];
        rails_[r].view = &view;
        rails_[r].box->set_visible(false);
    }

    // ── Loading and error states, as Example C's home builds them.
    loading_ = &col.add<wnk::ui::Row>(24);
    loading_->set_padding({12, 60, 0, 0});
    loading_->add<wnk::ui::Spinner>(64);
    loading_->add<wnk::ui::Label>("Loading trending…").set_muted(true);

    error_ = &col.add<wnk::ui::Column>(24);
    error_->set_padding({12, 60, 0, 0});
    error_->add<wnk::ui::Label>("Cannot load TMDB", wnk::ui::TextRole::Title);
    error_text_ = &error_->add<wnk::ui::Label>();
    error_text_->set_max_lines(3);
    retry_ = &error_->add<wnk::ui::Button>("Try again", [this](wnk::ui::Ui &) { refresh(); });
    retry_->set_align(wnk::ui::Align::Start, wnk::ui::Align::Start);
    retry_->name = "home.retry";
    error_->set_visible(false);
}

void HomeScreen::on_show(wnk::ui::Ui &ui) {
    Screen::on_show(ui);
    if (!requested_) {
        requested_ = true;
        refresh();
    }
}

void HomeScreen::on_resumed() {
    if (shown_at_ != 0 && static_cast<int64_t>(std::time(nullptr)) - shown_at_ > kStaleSeconds) refresh();
}

void HomeScreen::refresh() {
    refresh_.cancel();
    refresh_ = wnk::async::CancellationSource();
    if (!state_.tmdb || !state_.ctx.http()) {
        show_error("This TV has no usable HTTP stack for TMDB.");
        return;
    }
    const bool have_content = hero_->visible();
    if (!have_content) {
        loading_->set_visible(true);
        error_->set_visible(false);
        rails_box_->set_visible(false);
    }

    Tmdb *tmdb = state_.tmdb.get();
    const wnk::async::CancellationToken token = refresh_.token();
    struct All {
        Outcome outcome;
        Page movies, tv, popular;
    };
    wnk::async::run_then_post<All>(
        state_.ctx.pool(), state_.ctx.dispatcher(), life_.weak(), token,
        [tmdb](const wnk::async::CancellationToken &t) {
            All a;
            a.outcome = tmdb->trending("movie", t, &a.movies);
            if (!a.outcome.ok) return a;
            a.outcome = tmdb->trending("tv", t, &a.tv);
            if (!a.outcome.ok) return a;
            a.outcome = tmdb->list("/movie/popular", t, &a.popular);
            return a;
        },
        [this](All a) {
            if (!a.outcome.ok) {
                WNK_LOGW(kCat, "home refresh failed: %s", a.outcome.summary().c_str());
                if (!hero_->visible()) show_error(a.outcome.message());
                else state_.ctx.ui().toast(a.outcome.message());
                return;
            }
            shown_at_ = static_cast<int64_t>(std::time(nullptr));
            apply_trending(a.movies, a.tv, a.popular);
            fill_continue();

            // Top rated, one more request; the rail shows popular until it lands.
            Tmdb *t2 = state_.tmdb.get();
            wnk::async::run_then_post<Page>(
                state_.ctx.pool(), state_.ctx.dispatcher(), life_.weak(), refresh_.token(),
                [t2](const wnk::async::CancellationToken &t) {
                    Page p;
                    t2->list("/movie/top_rated", t, &p);
                    return p;
                },
                [this](Page p) { fill(TopRated, p.items); });

            // Recommendations from recent history (HomePage's fetch): up to 5 sources, interleaved.
            if (!state_.history.empty()) {
                Tmdb *t3 = state_.tmdb.get();
                const std::vector<HistoryItem> history = state_.history;
                wnk::async::run_then_post<std::vector<MediaItem>>(
                    state_.ctx.pool(), state_.ctx.dispatcher(), life_.weak(), refresh_.token(),
                    [t3, history](const wnk::async::CancellationToken &t) {
                        std::vector<std::vector<MediaItem>> per_source;
                        int used = 0;
                        for (const HistoryItem &h : history) {
                            if (used >= 5) break;
                            const std::string path =
                                (h.media_type == "tv" ? "/tv/" : "/movie/") + std::to_string(h.id) +
                                "/recommendations";
                            Page p;
                            if (t3->list(path.c_str(), t, &p).ok && !p.items.empty()) {
                                per_source.push_back(p.items);
                                ++used;
                            }
                        }
                        std::vector<MediaItem> merged;
                        size_t max_len = 0;
                        for (const auto &v : per_source) max_len = std::max(max_len, v.size());
                        for (size_t i = 0; i < max_len && merged.size() < kRailLength; ++i) {
                            for (const auto &v : per_source) {
                                if (i < v.size() && merged.size() < kRailLength) merged.push_back(v[i]);
                            }
                        }
                        return merged;
                    },
                    [this](std::vector<MediaItem> items) { fill(Recommended, std::move(items)); });
            }
        });
}

void HomeScreen::show_hero(const MediaItem &hero) {
    hero_backdrop_->set_url(hero.backdrop.empty() ? hero.poster : hero.backdrop);
    hero_type_->set_text("MOVIE");
    hero_title_->set_text(hero.title);
    char rating[24];
    std::snprintf(rating, sizeof rating, "%.1f", static_cast<double>(hero.rating));
    hero_meta_->set_text(std::string(hero.date.size() >= 4 ? hero.date.substr(0, 4) : "") +
                         (hero.rating > 0 ? "  ·  " + std::string(rating) : ""));
    hero_overview_->set_text(hero.overview);
    hero_->set_visible(true);
}

void HomeScreen::fill(size_t rail, std::vector<MediaItem> items) {
    if (rail >= kRailCount) return;
    Rail &r = rails_[rail];
    if (items.size() > kRailLength) items.resize(kRailLength);
    r.items = std::move(items);
    r.view->set_items(r.items.size(), [&rail_data = r.items](wnk::ui::Ui &, size_t i) {
        const MediaItem &m = rail_data[i];
        auto card = std::make_unique<wnk::ui::Card>(
            m.title, m.poster, m.date.size() >= 4 ? m.date.substr(0, 4) : std::string());
        card->image_aspect = kPosterAspect;
        card->name = "card." + std::to_string(m.id);
        return card;
    });
    r.view->on_activate = [this, index = rail](wnk::ui::Ui &ui, size_t i) {
        if (i < rails_[index].items.size() && state_.open_details) {
            state_.open_details(ui, rails_[index].items[i]);
        }
    };
    r.box->set_visible(!r.items.empty());
}

// Continue Watching: in-progress entries from the library, newest first (HomePage's Continue row).
void HomeScreen::fill_continue() {
    std::vector<MediaItem> items;
    std::vector<const std::pair<const std::string, Progress> *> ordered;
    for (const auto &kv : state_.progress) ordered.push_back(&kv);
    std::sort(ordered.begin(), ordered.end(),
              [](const auto *a, const auto *b) { return a->second.updated > b->second.updated; });
    for (const auto *kv : ordered) {
        if (items.size() >= kRailLength) break;
        const Progress &p = kv->second;
        if (p.pct <= 0 || p.pct >= 99) continue;
        MediaItem m;
        const size_t us = kv->first.find('_');
        if (us == std::string::npos) continue;
        const size_t end = kv->first.find('_', us + 1);
        m.id = std::atoi(
            kv->first.substr(us + 1, end == std::string::npos ? std::string::npos : end - us - 1).c_str());
        if (m.id == 0) continue;
        m.media_type = p.type;
        m.title = p.title;
        m.poster = p.poster;
        items.push_back(std::move(m));
    }
    fill(Continue, std::move(items));
}

void HomeScreen::apply_trending(Page movies, Page tv, Page popular) {
    if (!movies.items.empty()) show_hero(movies.items.front());
    fill(TrendingMovies, movies.items);
    fill(TrendingTV, tv.items);
    if (rails_[Recommended].items.empty()) fill(TopRated, popular.items);  // Top Rated keeps popular until its own fetch lands
    rails_box_->set_visible(true);
    loading_->set_visible(false);
    error_->set_visible(false);
}

void HomeScreen::show_error(const std::string &message) {
    loading_->set_visible(false);
    error_text_->set_text(message);
    error_->set_visible(true);
    retry_->set_visible(true);
    // One OK to retry when the viewer is waiting on the hero area.
    if (!hero_->visible() && state_.ctx.ui().focused() != nullptr &&
        !state_.ctx.ui().is_focused(retry_)) {
        // Leave focus wherever it is; the sidebar is the natural place.
    }
}

}  // namespace streambert
