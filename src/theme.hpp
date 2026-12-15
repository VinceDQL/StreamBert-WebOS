// SPDX-License-Identifier: GPL-3.0-or-later
//
// StreamBert's visual identity, ported from truelockmc/streambert src/styles/global.css and
// src/utils/appearance.js onto the kit's ui::Theme.
//
// StreamBert is a dark, Netflix-flavoured theme: near-black backgrounds (#0a0a0a), card surfaces
// (#111/#1a1a/#222), 8 px radii, a red accent (#e50914) and Bebas Neue display headings. The kit's
// font path is Atkinson Hyperlegible, so the display face is approximated with bold text at the
// theme's title size; the palette itself carries over exactly. Layout numbers (the 72 px icon
// sidebar, 2:3 posters, 150 px desktop cards) are scaled for the TV's 1920x1080 canvas.
#pragma once

#include "wnk/app/app.hpp"
#include "wnk/ui/ui.hpp"

namespace streambert {

// Card cell for a 2:3 poster rail: 220 px wide poster + title/year lines underneath.
constexpr float kPosterAspect = 3.0f / 2.0f;  // height / width, as Card::image_aspect wants
const wnk::Size kPosterCell{220, 372};        // 220x330 poster + two text lines
constexpr float kRailSpacing = 28;
// Grid cells (Library, Browse): same poster, slightly tighter.
const wnk::Size kGridCell{220, 372};

// Accent presets from StreamBert's ACCENT_PRESETS (appearance.js). Index into apply_accent().
struct AccentPreset {
    const char *id;
    const char *label;
    uint32_t color;   // --red
    uint32_t color2;  // --red2
};

// THEME_PRESETS from appearance.js, mapped onto the kit's Theme slots. `background`, `surface`,
// `raised` carry --bg/--surface/--surface2; raised_focused takes the accent-tinted hover surface.
struct ThemePreset {
    const char *id;
    const char *label;
    uint32_t bg, surface, surface2, border, text, text2, text3;
};

// The full preset tables, in StreamBert's order.
const std::vector<ThemePreset> &theme_presets();
const std::vector<AccentPreset> &accent_presets();

// Applies preset `theme_i` with accent `accent_i` onto `config.theme` (call before wnk::app::run,
// and again from settings when the viewer changes either). Also returns the border colour, which
// StreamBert uses for card outlines and the sidebar divider; the kit's Theme has no border slot, so
// views that need it read it from here.
void apply_theme(wnk::app::AppConfig &config, int theme_i, int accent_i, wnk::render::Color *border);

}  // namespace streambert
