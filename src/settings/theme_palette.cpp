// Fork: a colour theme (ColorThemes) over the theme in force, without a second theme in RAM.
#include "openosc/settings/theme_store.hpp"
#include "openosc/settings/color_themes.hpp"

namespace openosc {
void ThemeStore::recolor(unsigned palette, bool builtin) {
    if (!ColorThemes::valid(palette)) palette = 0;
    if (palette == palette_ && (!palette || builtin == paletteBuiltin_)) return; // The theme is as asked.
    if (palette_) {
        // The theme holds another palette or the built-in elements: the file's own theme first. The
        // built-in theme takes only the plot options from it, and a recolouring keeps those.
        if (!builtin) reload();
        else if (!palette) loadBuiltin();
        palette_ = 0; // Also after a failed load: the colours below go over what is there.
    }
    if (!palette) return;
    if (builtin) {
        const plot::Options plot = theme_.plot;
        theme_ = Theme::builtin();
        theme_.plot = plot;
    }
    ColorThemes::recolor(palette, theme_);
    palette_ = uint8_t(palette);
    paletteBuiltin_ = builtin;
    repairBeforeSave_ = true; // These colours are never written: savePlot reads theme.json first.
}
bool ThemeStore::savePlot(const plot::Options &options) {
    const unsigned palette = palette_;
    const bool builtin = paletteBuiltin_;
    const bool saved = writePlot(options);
    if (palette && !palette_) recolor(palette, builtin); // writePlot loaded the file's own theme.
    return saved;
}
} // namespace openosc
