#pragma once
#include "openosc/i18n/text.hpp"
#include "openosc/settings/theme.hpp"
#include "openosc/storage/filesystem.hpp"

namespace openosc {
class ThemeStore {
public:
    explicit ThemeStore(Filesystem& fs) : fs_(fs) {}
    bool reload() { return load(true, true); }
    // Built-in appearance still uses the saved plot settings. Read the theme without touching files
    // or its visual resources. Repair, if needed, before the next explicit plot save.
    void loadBuiltin() { load(false, false); }
    bool savePlot(const plot::Options& options);
    // Fork (Settings > Display > Appearance > Colour theme): the theme in a ColorThemes palette, in place,
    // as RAM has no room for a second theme (0: its own colours). `builtin`: the built-in theme's elements
    // with the saved plot options. theme.json keeps its own colours: savePlot() reads it again before it
    // writes, then recolours.
    void recolor(unsigned palette, bool builtin);
    const Theme& theme() const { return theme_; }
    // The last failure in the language in force when it is read (nullptr: none): a message kept on
    // screen follows a language switch.
    const char* error() const { return error_ == TextId::Count ? nullptr : tr(error_); }
    bool repaired() const { return repaired_; } // An invalid theme file was archived.
    bool restored() const { return restored_; } // The theme came from theme.previous.json.
private:
    enum class ResourceState { Valid, Invalid, StorageError };
    ResourceState resources(const Theme& theme);
    Filesystem& fs_;
    Theme theme_ = Theme::defaults();
    TextId error_ = TextId::Count;
    bool repaired_ = false, restored_ = false;
    bool repairBeforeSave_ = false;
    uint8_t palette_ = 0;         // The palette theme_ is in (recolor); a load ends it.
    bool paletteBuiltin_ = false; // theme_ holds the built-in theme's elements.
    bool writePlot(const plot::Options& options); // savePlot without the recolouring.
    bool load(bool visualResources, bool repair);
    bool write(const Theme& theme); // theme.json through JsonFiles::write.
};
}
