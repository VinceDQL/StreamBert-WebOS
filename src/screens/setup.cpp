// SPDX-License-Identifier: GPL-3.0-or-later
//
// Setup screen (see setup.hpp).
#include "setup.hpp"

#include "wnk/log.hpp"
#include "wnk/storage/secret.hpp"

namespace streambert {

namespace {
const char *kCat = "streambert.setup";
constexpr const char *kHelpUrl = "https://www.themoviedb.org/settings/api";
}  // namespace

SetupScreen::SetupScreen(AppState &state, wnk::storage::SecretStore *secrets,
                         std::function<void(wnk::ui::Ui &)> on_saved, std::function<void(wnk::ui::Ui &)> on_skip)
    : Screen("Setup"), state_(state), secrets_(secrets), on_saved_(std::move(on_saved)),
      on_skip_(std::move(on_skip)) {
    name = "setup";
    set_padding(wnk::ui::Insets::all(140));

    auto &col = add<wnk::ui::Column>(28);
    col.add<wnk::ui::Label>("StreamBert", wnk::ui::TextRole::Title);
    col.add<wnk::ui::Label>(
            "Paste your TMDB Read Access Token. StreamBert uses it for posters, titles and episode "
            "lists. It stays on this TV and is never sent anywhere else.")
        .set_max_lines(3)
        .set_muted(true);

    field_ = &col.add<wnk::ui::TextField>("eyJhbGciOi... (the long JWT token)");
    field_->name = "setup.token";
    field_->set_width(wnk::ui::Dim::fixed(1200)).set_align(wnk::ui::Align::Start, wnk::ui::Align::Start);
    field_->set_max_length(512);
    field_->set_on_change([this](wnk::ui::Ui &, const std::string &text) {
        save_->set_enabled(!text.empty());
    });

    auto &buttons = col.add<wnk::ui::Row>(24);
    buttons.set_padding({0, 12, 0, 0});
    save_ = &buttons.add<wnk::ui::Button>("Save", [this](wnk::ui::Ui &ui) { validate(ui); });
    save_->name = "setup.save";
    save_->set_enabled(false);
    skip_ = &buttons.add<wnk::ui::Button>("Skip for now", [this](wnk::ui::Ui &ui) {
        WNK_LOGI(kCat, "setup skipped");
        if (on_skip_) on_skip_(ui);
    });
    skip_->name = "setup.skip";

    busy_ = &col.add<wnk::ui::Row>(20);
    busy_->add<wnk::ui::Spinner>(48);
    busy_->add<wnk::ui::Label>("Checking the token with TMDB…").set_muted(true);
    busy_->set_visible(false);

    error_title_ = &col.add<wnk::ui::Label>();
    error_title_->set_color(state_.border).set_visible(false);
    error_body_ = &col.add<wnk::ui::Label>();
    error_body_->set_max_lines(4).set_muted(true).set_visible(false);
    retry_ = &col.add<wnk::ui::Button>("Try again", [this](wnk::ui::Ui &ui) { validate(ui); });
    retry_->name = "setup.retry";
    retry_->set_visible(false);
}

SetupScreen::~SetupScreen() {
    if (validating_) cancel_.cancel();
}

void SetupScreen::on_show(wnk::ui::Ui &ui) {
    Screen::on_show(ui);
    if (secrets_ != nullptr) {
        std::string saved;
        if (secrets_->get("tmdbtoken.v1", &saved) == wnk::storage::SecretStatus::Ok && !saved.empty()) {
            field_->set_text(saved);
            save_->set_enabled(true);
        }
    }
}

void SetupScreen::show_error(const std::string &title, const std::string &body) {
    busy_->set_visible(false);
    error_title_->set_text(title).set_visible(true);
    error_body_->set_text(body).set_visible(true);
    retry_->set_visible(true);
}

// StreamBert's validateToken(): two requests — reachability first, then a real content call.
void SetupScreen::validate(wnk::ui::Ui &/*ui*/) {
    if (validating_) return;
    const std::string token = field_->text();
    if (token.empty()) return;
    validating_ = true;
    busy_->set_visible(true);
    error_title_->set_visible(false);
    error_body_->set_visible(false);
    retry_->set_visible(false);
    cancel_ = wnk::async::CancellationSource();
    wnk::async::run_then_post<std::string>(
        state_.ctx.pool(), state_.ctx.dispatcher(), life_.weak(), cancel_.token(),
        [http = state_.ctx.http(), token](const wnk::async::CancellationToken &t) {
            // The two checks run against the token; only the verdict comes back. The token never
            // appears in a log: results carry a reason, not the header.
            if (!http) return std::string("unreachable");
            wnk::net::HttpRequest req;
            req.url = "https://api.themoviedb.org/3/trending/movie/week";
            req.headers.emplace_back("Accept", "application/json");
            req.headers.emplace_back("Authorization", "Bearer " + token);
            req.timeout_ms = 7000;
            const wnk::net::HttpResponse res = http->perform(req, t);
            if (res.error == wnk::net::NetError::Cancelled) return std::string("cancelled");
            if (res.error == wnk::net::NetError::Timeout) return std::string("timeout");
            if (res.error == wnk::net::NetError::Unsupported || res.error == wnk::net::NetError::Dns ||
                res.error == wnk::net::NetError::Connect || res.error == wnk::net::NetError::Tls) {
                return std::string("unreachable");
            }
            if (res.status == 401) return std::string("invalid_token");
            if (res.status == 403) return std::string("forbidden");
            if (res.status < 200 || res.status >= 300) return std::string("api_error");
            return std::string("ok");
        },
        [this](const std::string &verdict) {
            validating_ = false;
            busy_->set_visible(false);
            if (verdict == "cancelled") return;
            if (verdict == "ok") {
                // Persist in the SecretStore (on a worker: the put blocks).
                if (secrets_ != nullptr) {
                    const std::string token_copy = field_->text();
                    wnk::storage::SecretStatus st = secrets_->put("tmdbtoken.v1", token_copy);
                    WNK_LOGI(kCat, "token saved: %s", wnk::storage::secret_status_name(st));
                }
                if (on_saved_) {
                    wnk::ui::Ui &ui = state_.ctx.ui();
                    ui.toast("TMDB connected");
                    on_saved_(ui);
                }
                return;
            }
            // SetupScreen::errorMessage().
            if (verdict == "invalid_token") {
                show_error("Invalid token",
                           "TMDB rejected the token (401 Unauthorized). Make sure you copied the long "
                           "JWT Read Access Token, not the shorter API Key.");
            } else if (verdict == "forbidden") {
                show_error("Access denied",
                           "TMDB returned 403 Forbidden. Your account may be suspended or the token may "
                           "have been revoked.");
            } else if (verdict == "timeout") {
                show_error("Request timed out",
                           "TMDB took too long to respond. Check your internet connection and try again.");
            } else if (verdict == "unreachable") {
                show_error("Cannot reach TMDB",
                           "No connection to api.themoviedb.org. Check your internet connection.");
            } else {
                show_error("Something went wrong", "TMDB returned an unexpected error. Try again in a moment.");
            }
        });
}

}  // namespace streambert
