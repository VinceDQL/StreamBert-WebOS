// SPDX-License-Identifier: GPL-3.0-or-later
//
// Search screen (see search.hpp).
#include "search.hpp"

#include "wnk/log.hpp"

namespace streambert {

namespace {
const char *kCat = "streambert.search";
constexpr double kDebounceMs = 380;  // SearchModal's 380 ms debounce
}  // namespace

SearchScreen::SearchScreen(AppState &state, wnk::ui::Navigator &nav) : Screen("Search"), state_(state), nav_(nav) {
    name = "search";
    auto &col = add<wnk::ui::Column>(20);
    col.set_padding({70, 60, 100, 40});

    col.add<wnk::ui::Label>("Search", wnk::ui::TextRole::Title);
    field_ = &col.add<wnk::ui::TextField>("Movies, shows, anime…");
    field_->name = "search.field";
    field_->set_width(wnk::ui::Dim::fixed(1000)).set_align(wnk::ui::Align::Start, wnk::ui::Align::Start);
    field_->set_max_length(80);
    field_->set_on_change([this](wnk::ui::Ui &ui, const std::string &text) {
        pending_query_ = text;
        last_edit_ms_ = ui.now_ms();
    });
    field_->set_on_submit([this](wnk::ui::Ui &, const std::string &text) { run_query(text); });

    busy_ = &col.add<wnk::ui::Row>(16);
    busy_->add<wnk::ui::Spinner>(36);
    busy_->add<wnk::ui::Label>("Searching…", wnk::ui::TextRole::Small).set_muted(true);
    busy_->set_visible(false);

    status_ = &col.add<wnk::ui::Label>();
    status_->set_muted(true).set_visible(false);

    grid_ = &col.add<wnk::ui::CollectionView>(wnk::ui::Axis::Vertical, 6, kGridCell, 28);
    grid_->set_width(wnk::ui::Dim::fill()).set_height(wnk::ui::Dim::fill());
    grid_->name = "search.grid";
    grid_->on_activate = [this](wnk::ui::Ui &ui, size_t i) {
        if (i < results_.size() && state_.open_details) state_.open_details(ui, results_[i]);
    };
}

// The debounced query (SearchModal's 380 ms timer, driven from the frame clock).
void SearchScreen::update(wnk::ui::Ui &ui, float) {
    if (pending_query_.empty() || last_edit_ms_ <= 0) return;
    if (ui.now_ms() - last_edit_ms_ < kDebounceMs) return;
    last_edit_ms_ = 0;
    run_query(pending_query_);
}

void SearchScreen::run_query(const std::string &query) {    if (query.size() < 2) {
        grid_->set_items(0, [](wnk::ui::Ui &, size_t) { return nullptr; });
        results_.clear();
        status_->set_visible(false);
        return;
    }
    busy_->set_visible(true);
    status_->set_visible(false);
    cancel_.cancel();
    cancel_ = wnk::async::CancellationSource();
    Tmdb *tmdb = state_.tmdb.get();
    wnk::async::run_then_post<std::vector<MediaItem>>(
        state_.ctx.pool(), state_.ctx.dispatcher(), life_.weak(), cancel_.token(),
        [tmdb, query](const wnk::async::CancellationToken &t) {
            Page p;
            if (tmdb != nullptr) tmdb->search(query, 1, t, &p);
            return p.items;
        },
        [this](std::vector<MediaItem> items) {
            busy_->set_visible(false);
            results_ = std::move(items);
            grid_->set_items(results_.size(), [this](wnk::ui::Ui &, size_t i) {
                const MediaItem &m = results_[i];
                const std::string label =
                    m.media_type == "tv" ? "TV" : m.media_type == "anime" ? "Anime" : "Movie";
                auto card = std::make_unique<wnk::ui::Card>(
                    m.title, m.poster, (m.date.size() >= 4 ? m.date.substr(0, 4) + "  ·  " : "") + label);
                card->image_aspect = kPosterAspect;
                card->name = "search." + std::to_string(m.id);
                return card;
            });
            status_->set_text(results_.empty() ? "No results." : "");
            status_->set_visible(results_.empty());
            WNK_LOGI(kCat, "search: %zu results", results_.size());
        });
}

}  // namespace streambert
