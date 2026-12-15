// SPDX-License-Identifier: GPL-3.0-or-later
//
// StreamBert palette presets (see theme.hpp).
#include "theme.hpp"

#include "wnk/app/app.hpp"

namespace streambert {

const std::vector<ThemePreset> &theme_presets() {
    static const std::vector<ThemePreset> kPresets = {
        {"dark", "Dark", 0x0A0A0AFF, 0x111111FF, 0x1A1A1AFF, 0x2A2A2AFF, 0xF0F0F0FF, 0xC0C0C0FF, 0x909090FF},
        {"amoled", "AMOLED", 0x000000FF, 0x080808FF, 0x111111FF, 0x1F1F1FFF, 0xFFFFFFFF, 0xCCCCCCFF, 0x888888FF},
        {"mocha", "Mocha", 0x0E0B09FF, 0x1A1410FF, 0x231C16FF, 0x3A2E24FF, 0xF0E8DFFF, 0xC4B09AFF, 0x8A7060FF},
        {"slate", "Slate", 0x0D1117FF, 0x161B22FF, 0x1F2937FF, 0x30363DFF, 0xE6EDF3FF, 0x8B949EFF, 0x6E7681FF},
        {"light", "Light", 0xEBEBEDFF, 0xF8F8FAFF, 0xEEEEF0FF, 0xC8C8CCFF, 0x111113FF, 0x3A3A40FF, 0x6B6B74FF},
    };
    return kPresets;
}

const std::vector<AccentPreset> &accent_presets() {
    static const std::vector<AccentPreset> kPresets = {
        {"red", "Red", 0xE50914FF, 0xFF1A24FF},
        {"blue", "Blue", 0x2563EBFF, 0x3B82F6FF},
        {"purple", "Purple", 0x7C3AEDFF, 0x8B5CF6FF},
        {"green", "Green", 0x059669FF, 0x10B981FF},
    };
    return kPresets;
}

void apply_theme(wnk::app::AppConfig &config, int theme_i, int accent_i, wnk::render::Color *border) {
    const auto &themes = theme_presets();
    const auto &accents = accent_presets();
    const ThemePreset &t = themes[static_cast<size_t>(theme_i >= 0 && theme_i < static_cast<int>(themes.size())
                                                     ? theme_i : 0)];
    const AccentPreset &a = accents[static_cast<size_t>(accent_i >= 0 && accent_i < static_cast<int>(accents.size())
                                                          ? accent_i : 0)];
    wnk::ui::Theme &th = config.theme;
    th.background = wnk::render::Color::hex(t.bg);
    th.surface = wnk::render::Color::hex(t.surface);
    th.raised = wnk::render::Color::hex(t.surface2);
    // StreamBert's hover surface is the card with a red outline and glow; the kit draws focus with
    // the ring and a raised fill, so raised_focused takes the accent at its hover weight.
    th.raised_focused = wnk::render::Color::hex(a.color);
    th.text = wnk::render::Color::hex(t.text);
    th.text_muted = wnk::render::Color::hex(t.text2);
    th.text_disabled = wnk::render::Color::hex(t.text3);
    th.accent = wnk::render::Color::hex(a.color);
    // The kit's gold focus ring stays: it reads well on every one of these backgrounds and matches
    // StreamBert's --gold (#c8a84b).
    th.focus_ring = wnk::render::Color::hex(0xC8A84BFF);
    th.scrim = wnk::render::Color::hex(0x000000B8);
    th.radius = 8;  // --radius: 8px
    if (border != nullptr) *border = wnk::render::Color::hex(t.border);
}

}  // namespace streambert
