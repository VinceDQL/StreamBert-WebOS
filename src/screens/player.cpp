// SPDX-License-Identifier: GPL-3.0-or-later
//
// Player screen (see player.hpp).
#include "player.hpp"

#include "wnk/log.hpp"
#include "wnk/media/playback_headers.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>

namespace streambert {

namespace {
const char *kCat = "streambert.player";

std::string clock_text(int64_t us) {
    if (us == wnk::media::kNoTime || us < 0) return "--:--";
    const int64_t s = us / 1000000;
    char buf[16];
    std::snprintf(buf, sizeof buf, "%lld:%02lld", static_cast<long long>(s / 60), static_cast<long long>(s % 60));
    return buf;
}

// Example D's make_backend: Starfish preferred, NDL fallback, both as the TV reports its codecs.
std::unique_ptr<wnk::media::MediaBackend> make_backend(const wnk::media::DeviceMediaCaps &device) {
    if (!wnk::platform::kIsWebOS) return std::make_unique<wnk::media::PacingBackend>();
    std::string why_sf, why_ndl;
    const bool starfish = wnk::media::StarfishBackend::available(&why_sf);
    const bool ndl = wnk::media::NdlBackend::available(&why_ndl);
    wnk::media::StarfishOptions so;
    so.dolby_vision = device.dolby_vision == true;
    so.atmos = device.dolby_atmos == true;
    if (starfish && ndl) {
        return std::make_unique<wnk::media::AutoBackend>(std::make_unique<wnk::media::StarfishBackend>(so),
                                                         std::make_unique<wnk::media::NdlBackend>());
    }
    if (starfish) return std::make_unique<wnk::media::StarfishBackend>(so);
    if (ndl) return std::make_unique<wnk::media::NdlBackend>();
    WNK_LOGW(kCat, "no media backend (Starfish: %s; NDL: %s)", why_sf.c_str(), why_ndl.c_str());
    return std::make_unique<wnk::media::PacingBackend>();
}

// AdaptiveSource for .m3u8/.mpd, FfmpegSource for everything else, with the resolver's Referer as
// a playback header (Example D's make_source plus the kit's PlaybackLink headers).
std::unique_ptr<wnk::media::MediaSource> make_source(const Stream &stream,
                                                     std::shared_ptr<wnk::net::HttpTransport> http,
                                                     const wnk::media::DeviceMediaCaps &device,
                                                     wnk::media::AdaptiveSource **adaptive) {
    wnk::net::Headers headers;
    if (!stream.referer.empty()) {
        wnk::media::header_set(&headers, "Referer", stream.referer);
        const size_t se = stream.referer.find("://");
        const size_t he = stream.referer.find('/', se == std::string::npos ? 0 : se + 3);
        if (he != std::string::npos) wnk::media::header_set(&headers, "Origin", stream.referer.substr(0, he));
    }
    wnk::media::normalize_playback_headers(&headers, wnk::media::kIptvUserAgent);

    if (wnk::media::AdaptiveSource::handles(stream.url)) {
        wnk::media::AdaptiveSourceOptions o;
        o.http = http;
        o.headers = headers;
        if (device.hevc == false) o.video_codecs = {wnk::media::CodecId::H264};
        if (device.uhd_panel != true) o.max_height = 1080;
        o.dolby_vision = device.dolby_vision == true;
        auto src = std::make_unique<wnk::media::AdaptiveSource>(o);
        if (adaptive != nullptr) *adaptive = src.get();
        return src;
    }
    wnk::media::FfmpegSourceOptions o;
    o.http = http;
    o.http_stream.headers = headers;
    return std::make_unique<wnk::media::FfmpegSource>(std::move(o));
}

std::string track_name(const wnk::media::TrackInfo &t) {
    std::string name = !t.title.empty() ? t.title : !t.language.empty() ? t.language : "track " + std::to_string(t.index);
    name += " (" + t.codec_label;
    if (t.type == wnk::media::TrackType::Audio && t.channels > 0) name += ", " + std::to_string(t.channels) + " ch";
    return name + ")";
}
}  // namespace

PlayerScreen::PlayerScreen(AppState &state, const Stream &stream, const std::string &title, const MediaItem &item,
                           int season, int episode)
    : Screen(title), state_(state), stream_(stream), title_(title), item_(item), season_(season), episode_(episode) {
    name = "player";
    device_ = wnk::platform::kIsWebOS ? wnk::media::DeviceMediaCaps::detect() : wnk::media::DeviceMediaCaps{};

    // Subtitles over the whole picture, under the control bar (Example D's layout).
    subs_view_ = &add<wnk::media::SubtitleView>();
    subs_view_->set_width(wnk::ui::Dim::fill()).set_height(wnk::ui::Dim::fill());
    subs_view_->set_provider([this] {
        return controller_ != nullptr ? controller_->subtitles_now() : wnk::media::SubtitleView::Cues{};
    });
    subs_view_->set_clock([this] {
        return controller_ != nullptr ? controller_->snapshot().position_us : wnk::media::kNoTime;
    });

    bar_ = &add<wnk::ui::Column>(14);
    bar_->set_align(wnk::ui::Align::Stretch, wnk::ui::Align::End);
    bar_->set_padding({80, 40, 80, 60});
    bar_->set_background(wnk::render::Color::hex(0x000000B0));
    auto &top = bar_->add<wnk::ui::Row>(24);
    top.add<wnk::ui::Label>(title_, wnk::ui::TextRole::Title).set_width(wnk::ui::Dim::fill());
    status_ = &top.add<wnk::ui::Label>("Opening…");
    status_->set_muted(true).set_align(wnk::ui::Align::Start, wnk::ui::Align::End);
    progress_ = &bar_->add<wnk::ui::ProgressBar>();
    auto &bottom = bar_->add<wnk::ui::Row>(24);
    time_ = &bottom.add<wnk::ui::Label>("--:-- / --:--");
    time_->set_width(wnk::ui::Dim::fill());
    audio_label_ = &bottom.add<wnk::ui::Label>("", wnk::ui::TextRole::Small);
    subs_label_ = &bottom.add<wnk::ui::Label>("", wnk::ui::TextRole::Small);
    bottom.add<wnk::ui::Label>("OK pause  ·  Left/Right seek  ·  Up tracks  ·  Back leaves", wnk::ui::TextRole::Small)
        .set_muted(true);
    detail_ = &bar_->add<wnk::ui::Label>("", wnk::ui::TextRole::Small);
    detail_->set_muted(true);
    spinner_ = &add<wnk::ui::Spinner>(96);

    auto backend = make_backend(device_);
    backend_name_ = backend->name();
    wnk::media::PlaybackOptions po;
    controller_ = std::make_unique<wnk::media::PlaybackController>(
        make_source(stream_, state_.media_http, device_, &adaptive_), std::move(backend), state_.ctx.dispatcher(), po);
    controller_->set_state_callback([this](wnk::media::PlayState from, wnk::media::PlayState to,
                                           const wnk::media::PlaybackSnapshot &snap) {
        WNK_LOGI(kCat, "state %s -> %s%s%s", wnk::media::play_state_name(from), wnk::media::play_state_name(to),
                 snap.error.empty() ? "" : ": ", snap.error.c_str());
        if (to == wnk::media::PlayState::Ready) {
            controller_->set_video_area({0, 0, 1920, 1080});
            tracks_ = snap.info.tracks;
            detail_->set_text(std::string(snap.info.container) + "  ·  " + backend_name_);
            for (const wnk::media::TrackInfo &t : tracks_) {
                if (t.type == wnk::media::TrackType::Subtitle && t.subtitle != wnk::media::SubtitleKind::None &&
                    t.is_default) {
                    select_subtitles(t.index);
                    break;
                }
            }
            if (controller_->subtitle_track() < 0) select_subtitles(-1);
        }
        show_controls();
    });
}

PlayerScreen::~PlayerScreen() { save_progress(); }

void PlayerScreen::on_show(wnk::ui::Ui &ui) {
    ui.set_clear_color(wnk::render::kTransparent);  // the video plane sits under the UI
    if (controller_ != nullptr) controller_->set_video_area({0, 0, 1920, 1080});
    if (!opened_) {
        opened_ = true;
        WNK_LOGI(kCat, "opening %s with %s", stream_.url.c_str(), backend_name_.c_str());
        controller_->open(stream_.url);
        if (!stream_.subtitle.empty()) load_subtitles(stream_.subtitle);
    }
}

void PlayerScreen::on_hide(wnk::ui::Ui &ui) {
    ui.set_clear_color(std::nullopt);
    save_progress();
}

bool PlayerScreen::on_back(wnk::ui::Ui &/*ui*/) {
    // First Back hides the controls; the second leaves (the spec's player mapping).
    if (controls_shown_) {
        controls_shown_ = false;
        bar_->set_opacity(0.0f);
        return true;
    }
    if (controller_ != nullptr) {
        save_progress();
        controller_->stop();
    }
    return false;  // let the navigator pop
}

void PlayerScreen::show_controls() {
    last_input_ms_ = state_.ctx.ui().now_ms();
    controls_shown_ = true;
    bar_->set_opacity(1.0f);
}

bool PlayerScreen::on_action(wnk::ui::Ui &ui, const wnk::input::ActionEvent &e) {
    if (e.phase == wnk::input::Phase::Release) return false;
    show_controls();
    using wnk::input::Action;
    switch (e.action) {
        case Action::Confirm:
        case Action::PlayPause:
            if (e.phase == wnk::input::Phase::Press && controller_ != nullptr) controller_->toggle_pause();
            return true;
        case Action::Play:
            if (controller_ != nullptr) controller_->play();
            return true;
        case Action::Pause:
            if (controller_ != nullptr) controller_->pause();
            return true;
        case Action::Left:
        case Action::Rewind:
            seek_by(ui, -10000000);
            return true;
        case Action::Right:
        case Action::FastForward:
            seek_by(ui, 10000000);
            return true;
        case Action::Down:
            if (e.phase == wnk::input::Phase::Press) next_subtitles();
            return true;
        case Action::Up:
            if (e.phase == wnk::input::Phase::Press) open_tracks(ui);
            return true;
        case Action::Stop: {
            wnk::input::ActionEvent back;
            back.action = Action::Back;
            return ui.handle(back);
        }
        default:
            return false;
    }
}

void PlayerScreen::seek_by(wnk::ui::Ui &/*ui*/, int64_t delta_us) {
    if (controller_ == nullptr) return;
    controller_->seek_relative(delta_us);
}

// The track menu: every audio track, then Off and the subtitle tracks (Example D's open_tracks).
void PlayerScreen::open_tracks(wnk::ui::Ui &ui) {
    if (tracks_.empty()) return;
    auto d = std::make_unique<wnk::ui::Dialog>("Audio and subtitles");
    wnk::ui::Dialog *dialog = d.get();
    wnk::ui::Button *current = nullptr;
    auto &body = d->body();
    const wnk::media::PlaybackSnapshot s = controller_->snapshot();
    body.add<wnk::ui::Label>("Audio", wnk::ui::TextRole::Small).set_muted(true);
    auto &audio = body.add<wnk::ui::Grid>(2, 16);
    for (const wnk::media::TrackInfo &t : tracks_) {
        if (t.type != wnk::media::TrackType::Audio) continue;
        const bool on = t.index == s.audio_track;
        auto &b = audio.add<wnk::ui::Button>(track_name(t) + (on ? "  ·  playing" : ""),
                                             [this, dialog, index = t.index](wnk::ui::Ui &u) {
                                                 controller_->set_audio_track(index);
                                                 dialog->dismiss(u);
                                             });
        b.set_width(wnk::ui::Dim::fill());
        if (on) current = &b;
    }
    body.add<wnk::ui::Label>("Subtitles", wnk::ui::TextRole::Small).set_muted(true);
    auto &subs = body.add<wnk::ui::Grid>(2, 16);
    auto add_sub = [&](int index, const std::string &text) {
        const bool on = index == controller_->subtitle_track();
        auto &b = subs.add<wnk::ui::Button>(text + (on ? "  ·  on" : ""),
                                            [this, dialog, index](wnk::ui::Ui &u) {
                                                select_subtitles(index);
                                                dialog->dismiss(u);
                                            });
        b.set_width(wnk::ui::Dim::fill());
    };
    add_sub(-1, "Off");
    for (const wnk::media::TrackInfo &t : tracks_) {
        if (t.type == wnk::media::TrackType::Subtitle && t.subtitle != wnk::media::SubtitleKind::None) {
            add_sub(t.index, track_name(t));
        }
    }
    d->add_button("Close");
    ui.show_dialog(std::move(d));
    if (current != nullptr) ui.focus(current);
}

void PlayerScreen::select_subtitles(int track) {
    controller_->set_subtitle_track(track);
    subs_label_->set_text(track < 0 ? "Subtitles off" : "Subtitles on");
}

void PlayerScreen::next_subtitles() {
    std::vector<int> order{-1};
    for (const wnk::media::TrackInfo &t : tracks_) {
        if (t.type == wnk::media::TrackType::Subtitle && t.subtitle != wnk::media::SubtitleKind::None) {
            order.push_back(t.index);
        }
    }
    const auto cur = std::find(order.begin(), order.end(), controller_->subtitle_track());
    select_subtitles(cur == order.end() || cur + 1 == order.end() ? order.front() : *(cur + 1));
}

// The provider's subtitle URL (the HiAnime resolver hands one over): read whole on a worker, added
// as a track. No subtitle downloader, nothing saved to disk.
void PlayerScreen::load_subtitles(const std::string &url) {
    struct Loaded {
        bool ok = false;
        wnk::media::SubtitleFile file;
        std::string error;
    };
    wnk::async::run_then_post<Loaded>(
        state_.ctx.pool(), state_.ctx.dispatcher(), life_.weak(), {},
        [url, http = state_.media_http](const wnk::async::CancellationToken &cancel) {
            Loaded l;
            wnk::media::FfmpegSourceOptions o;
            o.http = http;
            l.ok = wnk::media::load_subtitle_file(url, wnk::media::kExternalSubtitleTrack, o, &l.file, &l.error,
                                                  [&cancel] { return cancel.cancelled(); });
            return l;
        },
        [this](Loaded l) {
            if (!l.ok) {
                WNK_LOGW(kCat, "provider subtitles: %s", l.error.c_str());
                return;
            }
            const int index = l.file.info.index;
            controller_->add_subtitle_track(l.file.info, std::move(l.file.cues));
            tracks_.push_back(l.file.info);
            if (controller_->subtitle_track() < 0) select_subtitles(index);
        });
}

// Watch progress: written when the viewer leaves the player (on_back / on_hide / shutdown), with
// the watched threshold turning it into a watched mark.
void PlayerScreen::save_progress() {
    if (controller_ == nullptr || !opened_) return;
    const wnk::media::PlaybackSnapshot s = controller_->snapshot();
    if (s.state == wnk::media::PlayState::Error || s.duration_us == wnk::media::kNoTime ||
        s.position_us == wnk::media::kNoTime || s.duration_us <= 0) {
        return;
    }
    const int64_t secs = s.position_us / 1000000;
    if (secs == last_saved_secs_) return;
    last_saved_secs_ = secs;
    const float pct = std::clamp(static_cast<float>(s.position_us) / static_cast<float>(s.duration_us) * 100.0f,
                                 0.0f, 100.0f);
    Progress p;
    p.pct = pct;
    p.secs = secs;
    p.total = s.duration_us / 1000000;
    p.season = season_;
    p.episode = episode_;
    p.type = item_.media_type;
    p.title = title_;
    p.poster = item_.poster;
    p.updated = static_cast<int64_t>(std::time(nullptr));
    state_.record_progress_async(progress_key(item_.id, item_.media_type, season_, episode_), p, {});
    if (pct >= static_cast<float>(state_.settings.watched_threshold)) {
        state_.mark_watched_async(progress_key(item_.id, item_.media_type, season_, episode_), true, {});
    }
}

// Leaving the app: pause and give the decoder back (Example D).
void PlayerScreen::pause_for_background() {
    if (controller_ == nullptr) return;
    const wnk::media::PlayState st = controller_->state();
    resume_on_return_ = st == wnk::media::PlayState::Playing || st == wnk::media::PlayState::Seeking;
    save_progress();
    controller_->pause_and_release();
}

void PlayerScreen::return_from_background() {
    if (controller_ == nullptr || !resume_on_return_) return;
    resume_on_return_ = false;
    controller_->play();
}

void PlayerScreen::stop_for_shutdown() {
    if (controller_ != nullptr) {
        save_progress();
        controller_->stop();
    }
}

void PlayerScreen::update(wnk::ui::Ui &ui, float) {
    if (controller_ == nullptr) return;
    const wnk::media::PlaybackSnapshot s = controller_->snapshot();
    const bool busy = s.state == wnk::media::PlayState::Opening || s.state == wnk::media::PlayState::Seeking ||
                      s.buffering;
    // The screensaver may start when paused, ended or failed, never while the video moves.
    if (busy || s.state == wnk::media::PlayState::Playing) {
        if (!screen_on_.held()) screen_on_ = state_.ctx.keep_screen_on("video playing");
    } else if (screen_on_.held()) {
        screen_on_.release();
    }
    spinner_->set_visible(busy);
    status_->set_text(s.state == wnk::media::PlayState::Error
                          ? "Error"
                          : s.buffering ? "Buffering" : wnk::media::play_state_name(s.state));
    const bool live = s.duration_us == wnk::media::kNoTime &&
                      (s.info.container == "dash" || s.info.container == "hls");
    time_->set_text(clock_text(s.position_us) + " / " + (live ? std::string("LIVE") : clock_text(s.duration_us)));
    if (s.duration_us > 0 && s.position_us != wnk::media::kNoTime) {
        progress_->set_value(static_cast<float>(s.position_us) / static_cast<float>(s.duration_us));
    }
    if (s.state == wnk::media::PlayState::Error) detail_->set_text(s.error);
    if (s.audio_track != audio_track_) {
        audio_track_ = s.audio_track;
        const wnk::media::TrackInfo *t = s.info.track(audio_track_);
        audio_label_->set_text(t != nullptr ? "Audio: " + track_name(*t) : "");
    }
    // Controls hide during playback; paused, ended or failed keeps them up.
    const bool keep = s.state != wnk::media::PlayState::Playing;
    const bool visible = keep || ui.now_ms() - last_input_ms_ < 4000;
    bar_->set_opacity(visible ? 1.0f : 0.0f);
    subs_view_->set_bottom_margin(visible ? 0.30f : 0.07f);
    controls_shown_ = visible;
}

}  // namespace streambert
