// SPDX-License-Identifier: GPL-3.0-or-later
//
// Library screen (see library.hpp).
#include "library.hpp"

#include "wnk/log.hpp"

#include <algorithm>
#include <ctime>
#include <cstdlib>

namespace streambert {

namespace {
const char *kCat = "streambert.library";

MediaItem from_progress(const std::string &key, const Progress &p) {
    MediaItem m;
    const size_t us = key.find('_');
    if (us != std::string::npos) {
        const size_t end = key.find('_', us + 1);
        m.id = std::atoi(key.substr(us + 1, end == std::string::npos ? std::string::npos : end - us - 1).c_str());
    }
    m.media_type = p.type;
    m.title = p.title;
    m.poster = p.poster;
    return m;
}

MediaItem from_saved(const SavedItem &s) {
    MediaItem m;
    m.id = s.id;
    m.media_type = s.media_type;
    m.title = s.title;
    m.poster = s.poster;
    m.date = s.date;
    m.rating = s.rating;
    return m;
}

MediaItem from_history(const HistoryItem &h) {
    MediaItem m;
    m.id = h.id;
    m.media_type = h.media_type;
    m.title = h.title;
    m.poster = h.poster;
    m.date = h.date;
    return m;
}
}  // namespace

LibraryScreen::LibraryScreen(AppState &state, wnk::ui::Navigator &nav)
    : Screen("Library & History"), state_(state), nav_(nav) {
    name = "library";
    auto &scroll = add<wnk::ui::ScrollView>();
    scroll.set_width(wnk::ui::Dim::fill()).set_height(wnk::ui::Dim::fill());
    scroll.margin = 90;
    auto &col = scroll.add<wnk::ui::Column>(28);
    col.set_padding({40, 60, 100, 40});

    col.add<wnk::ui::Label>("Library & History", wnk::ui::TextRole::Title);
    col.add<wnk::ui::Label>("Continue watching, your list and what you played — kept on this TV.")
        .set_muted(true);

    continue_box_ = &col.add<wnk::ui::Column>(12);
    continue_box_->add<wnk::ui::Label>("Continue Watching").set_bold(true).set_font_size(38);
    continue_grid_ = &continue_box_->add<wnk::ui::CollectionView>(wnk::ui::Axis::Vertical, 6, kGridCell, 28);
    continue_grid_->set_width(wnk::ui::Dim::fill()).set_height(wnk::ui::Dim::fixed(1200));
    continue_grid_->name = "library.continue";

    watchlist_box_ = &col.add<wnk::ui::Column>(12);
    watchlist_box_->add<wnk::ui::Label>("Watchlist").set_bold(true).set_font_size(38);
    watchlist_grid_ = &watchlist_box_->add<wnk::ui::CollectionView>(wnk::ui::Axis::Vertical, 6, kGridCell, 28);
    watchlist_grid_->set_width(wnk::ui::Dim::fill()).set_height(wnk::ui::Dim::fixed(1200));
    watchlist_grid_->name = "library.watchlist";

    history_box_ = &col.add<wnk::ui::Column>(12);
    auto &history_head = history_box_->add<wnk::ui::Row>(24);
    history_head.add<wnk::ui::Label>("History").set_bold(true).set_font_size(38);
    history_head.add<wnk::ui::Button>("Clear history", [this](wnk::ui::Ui &ui) { confirm_clear_history(ui); })
        .name = "library.clear";
    history_grid_ = &history_box_->add<wnk::ui::CollectionView>(wnk::ui::Axis::Vertical, 6, kGridCell, 28);
    history_grid_->set_width(wnk::ui::Dim::fill()).set_height(wnk::ui::Dim::fixed(1200));
    history_grid_->name = "library.history";

    empty_ = &col.add<wnk::ui::Label>("Nothing here yet. Play something, or add it to your list from its details page.");
    empty_->set_muted(true);
}

void LibraryScreen::on_show(wnk::ui::Ui &ui) {
    Screen::on_show(ui);
    // The in-memory copy may be stale after edits elsewhere; reload from DB8, then rebuild.
    state_.reload_library_async([this] { rebuild(); });
}

void LibraryScreen::rebuild() {
    // Continue Watching: progress entries, newest first, excluding finished ones.
    std::vector<const std::pair<const std::string, Progress> *> ordered;
    for (const auto &kv : state_.progress) ordered.push_back(&kv);
    std::sort(ordered.begin(), ordered.end(),
              [](const auto *a, const auto *b) { return a->second.updated > b->second.updated; });
    std::vector<MediaItem> continue_items;
    for (const auto *kv : ordered) {
        if (kv->second.pct <= 0 || kv->second.pct >= 99) continue;
        continue_items.push_back(from_progress(kv->first, kv->second));
    }
    continue_grid_->set_items(continue_items.size(), [&items = continue_items, this](wnk::ui::Ui &, size_t i) {
        auto card = std::make_unique<wnk::ui::Card>(items[i].title, items[i].poster);
        card->image_aspect = kPosterAspect;
        card->name = "lib.c." + std::to_string(items[i].id);
        return card;
    });
    continue_grid_->on_activate = [this, items = continue_items](wnk::ui::Ui &ui, size_t i) mutable {
        // The lambda copies the vector once; rebuild() replaces the handler with a fresh copy.
        (void)this;
        if (i < items.size() && state_.open_details) state_.open_details(ui, items[i]);
    };
    continue_box_->set_visible(!continue_items.empty());

    // Watchlist: the saved list in its stored order.
    std::vector<MediaItem> saved_items;
    for (const SavedItem &s : state_.watchlist) saved_items.push_back(from_saved(s));
    watchlist_grid_->set_items(saved_items.size(), [&items = saved_items](wnk::ui::Ui &, size_t i) {
        auto card = std::make_unique<wnk::ui::Card>(items[i].title, items[i].poster);
        card->image_aspect = kPosterAspect;
        card->name = "lib.w." + std::to_string(items[i].id);
        return card;
    });
    watchlist_grid_->on_activate = [this, items = saved_items](wnk::ui::Ui &ui, size_t i) {
        if (i < items.size() && state_.open_details) state_.open_details(ui, items[i]);
    };
    watchlist_box_->set_visible(!saved_items.empty());

    // History: newest first.
    std::vector<MediaItem> history_items;
    for (const HistoryItem &h : state_.history) history_items.push_back(from_history(h));
    history_grid_->set_items(history_items.size(), [&items = history_items](wnk::ui::Ui &, size_t i) {
        auto card = std::make_unique<wnk::ui::Card>(items[i].title, items[i].poster);
        card->image_aspect = kPosterAspect;
        card->name = "lib.h." + std::to_string(items[i].id);
        return card;
    });
    history_grid_->on_activate = [this, items = history_items](wnk::ui::Ui &ui, size_t i) {
        if (i < items.size() && state_.open_details) state_.open_details(ui, items[i]);
    };
    history_box_->set_visible(!history_items.empty());

    empty_->set_visible(continue_items.empty() && saved_items.empty() && history_items.empty());
}

void LibraryScreen::confirm_clear_history(wnk::ui::Ui &ui) {
    auto d = std::make_unique<wnk::ui::Dialog>("Clear watch history?",
                                               "Progress, watched marks and the history list are removed from "
                                               "this TV. Your watchlist stays.");
    wnk::ui::Dialog *dialog = d.get();
    d->add_button("Cancel");
    d->add_button("Clear", [this, dialog, &ui](wnk::ui::Ui &u) {
        dialog->dismiss(u);
        Library *lib = state_.library.get();
        state_.ctx.pool().submit([this_state = &state_, lib](const wnk::async::CancellationToken &) {
            lib->save_progress({});
            lib->save_watched({});
            lib->save_history({});
            (void)this_state;
        });
        state_.progress.clear();
        state_.watched.clear();
        state_.history.clear();
        rebuild();
        ui.toast("History cleared");
    });
    ui.show_dialog(std::move(d));
}

}  // namespace streambert
