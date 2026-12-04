#pragma once
#include "openosc/settings/theme.hpp"
#include <cstdint>
#include <cstring>

namespace openosc {
// Settings > Display > Appearance > Colour theme (fork): ready-made palettes over the theme in use.
// 0 keeps the theme's own colours (theme.json or the built-in theme); the others replace its twelve
// colours and give every element the colour of the role it had. Layout, fonts, icons and plot options
// stay the theme's. The choice is settings.json's display.color_theme; theme.json is never rewritten
// with a palette's colours.
struct ColorTheme {
    const char *key;  // settings.json.
    const char *name; // As the menu shows it (a proper name, the same in every language).
    // background, foreground, accent, grid, channel1, channel2, panel, muted, generator, math, reference, cursor.
    uint32_t colors[12];
};
class ColorThemes {
public:
    static constexpr ColorTheme Palettes[] = {
    {"nordlys", "Nordlys", {0x07131c, 0xdcefea, 0x5eead4, 0x16303a, 0x7cf29c, 0xf0abfc, 0x0e2430, 0x7fa3a8, 0xfdba74, 0x67e8f9, 0xfde68a, 0xdcefea}},
    {"fosfor", "Fosfor", {0x020a05, 0xb6f7c1, 0x39ff88, 0x0f3a22, 0x39ff88, 0xf5e663, 0x071a0e, 0x4c9e68, 0xa3e635, 0x86efac, 0xfde047, 0xb6f7c1}},
    {"rav", "Rav", {0x120b04, 0xffe2b0, 0xffb020, 0x3a2710, 0xffb020, 0xff6b4a, 0x1f1408, 0xb08a5a, 0xffd166, 0xf4a261, 0xe9c46a, 0xffe2b0}},
    {"midnat", "Midnat", {0x000000, 0xffffff, 0x00d1ff, 0x2b2b2b, 0xffe600, 0x00d1ff, 0x141414, 0x9a9a9a, 0xff8a00, 0xff4fd8, 0x3dff7a, 0xffffff}},
    {"dagslys", "Dagslys", {0xf4f1ea, 0x1b2330, 0x0b63ce, 0xc9c4b8, 0xb45309, 0x0b63ce, 0xe4dfd3, 0x5f6876, 0xc2410c, 0x15803d, 0x7e22ce, 0x1b2330}},
    {"kobber", "Kobber", {0x14100e, 0xf1e4d8, 0xe08a5b, 0x35271f, 0xe08a5b, 0x7fd1c4, 0x221a16, 0xa58e7f, 0xf2c078, 0xc4b5fd, 0xf9a8d4, 0xf1e4d8}},
    {"neon", "Neon", {0x120a24, 0xf3e8ff, 0xff4fd8, 0x2e1d52, 0xff4fd8, 0x22d3ee, 0x1d1238, 0xa493c9, 0xfde047, 0xa3e635, 0xfb923c, 0xf3e8ff}},
    {"skifer", "Skifer", {0x1b1f24, 0xe6e9ed, 0x8ab4f8, 0x353c45, 0xf6c177, 0x8ab4f8, 0x262c33, 0x98a2ae, 0xea9a97, 0x9ccfd8, 0xc4a7e7, 0xe6e9ed}},
    };
    static constexpr unsigned Count = 1 + sizeof Palettes / sizeof *Palettes; // With "the theme's own".
    static constexpr bool valid(unsigned index) { return index < Count; }
    // The menu name of a palette (index 1..Count-1); null for 0, which the caller names itself.
    static const char *name(unsigned index) { return index && index < Count ? Palettes[index - 1].name : nullptr; }
    static const char *key(unsigned index) { return index && index < Count ? Palettes[index - 1].key : nullptr; }
    static unsigned byKey(const char *key) {
        if (key)
            for (unsigned i = 1; i < Count; ++i)
                if (!std::strcmp(key, Palettes[i - 1].key)) return i;
        return Count; // Unknown.
    }
    // `out` becomes `base` in palette `index` (1..Count-1). An element whose colour is one of the base's
    // palette colours takes that role's new colour; any other colour (set by hand in theme.json) stays.
    static void apply(unsigned index, const Theme &base, Theme &out) {
        out = base;
        if (!index || index >= Count) return;
        const uint32_t *c = Palettes[index - 1].colors;
        out.background = c[0]; out.foreground = c[1]; out.accent = c[2]; out.grid = c[3];
        out.channel1 = c[4]; out.channel2 = c[5]; out.panel = c[6]; out.muted = c[7];
        out.generator = c[8]; out.math = c[9]; out.reference = c[10]; out.cursor = c[11];
        for (auto &screen : out.elements)
            for (auto &element : screen) {
                const uint32_t was = element.color;
                element.color = was == base.accent ? out.accent
                              : was == base.channel1 ? out.channel1
                              : was == base.generator ? out.generator
                              : was == base.foreground ? out.foreground
                              : was == base.muted ? out.muted
                              : was == base.channel2 ? out.channel2 : was;
            }
    }
};
} // namespace openosc
