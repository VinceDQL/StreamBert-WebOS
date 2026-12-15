// SPDX-License-Identifier: GPL-3.0-or-later
//
// Player: full-screen playback on Example D's pattern — SubtitleView under a bottom control bar,
// PlaybackController + AutoBackend (Starfish preferred, NDL fallback), AdaptiveSource for HLS/DASH
// and FfmpegSource for direct files, the stream's Referer fed as playback headers.
//
// Keys: OK/PlayPause toggles pause; Left/Right seek 10 s; Up opens the audio/subtitle track menu;
// Down cycles subtitles; the first Back hides the controls, the second leaves and stops. Progress
// is recorded back to the library when the viewer leaves (the watched threshold honours settings).
// The screensaver is blocked while the video moves; lifecycle Suspended pauses and releases the
// decoder, Resuming plays on.
//
// No download controls anywhere: this player streams and records progress, nothing more.
#pragma once

#include "../app.hpp"
#include "../sources.hpp"
#include "wnk/media/adaptive_source.hpp"
#include "wnk/media/auto_backend.hpp"
#include "wnk/media/controller.hpp"
#include "wnk/media/device_caps.hpp"
#include "wnk/media/ffmpeg_source.hpp"
#include "wnk/media/ndl_backend.hpp"
#include "wnk/media/pacing_backend.hpp"
#include "wnk/media/starfish_backend.hpp"
#include "wnk/media/subtitle_view.hpp"
#include "wnk/ui/collection.hpp"
#include "wnk/ui/forms.hpp"
#include "wnk/ui/widgets.hpp"

namespace streambert {

class PlayerScreen : public wnk::ui::Screen {
 public:
    PlayerScreen(AppState &state, const Stream &stream, const std::string &title, const MediaItem &item,
                 int season, int episode);
    ~PlayerScreen() override;

    void on_show(wnk::ui::Ui &ui) override;
    void on_hide(wnk::ui::Ui &ui) override;
    bool on_back(wnk::ui::Ui &ui) override;

    // Lifecycle from the Delegate (Example D's pause_for_background / return_from_background).
    void pause_for_background();
    void return_from_background();
    void stop_for_shutdown();

 protected:
    bool on_action(wnk::ui::Ui &ui, const wnk::input::ActionEvent &e) override;
    void update(wnk::ui::Ui &ui, float dt) override;

 private:
    void load_subtitles(const std::string &url);
    void select_subtitles(int track);
    void next_subtitles();
    void open_tracks(wnk::ui::Ui &ui);
    void seek_by(wnk::ui::Ui &ui, int64_t delta_us);
    void show_controls();
    void save_progress();

    AppState &state_;
    Stream stream_;
    std::string title_;
    MediaItem item_;
    int season_, episode_;
    wnk::media::DeviceMediaCaps device_;

    std::unique_ptr<wnk::media::PlaybackController> controller_;
    wnk::media::AdaptiveSource *adaptive_ = nullptr;  // owned by the controller; null for files
    std::vector<wnk::media::TrackInfo> tracks_;
    int audio_track_ = -1;
    std::string backend_name_;
    wnk::app::WakeLock screen_on_;
    bool resume_on_return_ = false;
    bool opened_ = false;
    bool controls_shown_ = true;
    double last_input_ms_ = 0;
    int64_t last_saved_secs_ = -1;
    wnk::async::Lifetime life_;

    wnk::media::SubtitleView *subs_view_ = nullptr;
    wnk::ui::Column *bar_ = nullptr;
    wnk::ui::Label *status_ = nullptr, *time_ = nullptr, *detail_ = nullptr, *subs_label_ = nullptr,
                   *audio_label_ = nullptr;
    wnk::ui::ProgressBar *progress_ = nullptr;
    wnk::ui::Spinner *spinner_ = nullptr;
};

}  // namespace streambert
