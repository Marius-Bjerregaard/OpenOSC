#include "openosc/settings/color_themes.hpp"
#include "openosc/settings/preferences.hpp"
#include <cstring>
#include <unity.h>

using namespace openosc;

void setUp() {}
void tearDown() {}

void test_color_themes_have_unique_keys() {
    TEST_ASSERT_EQUAL(9, ColorThemes::Count);
    TEST_ASSERT_NULL(ColorThemes::name(0));
    TEST_ASSERT_NULL(ColorThemes::key(ColorThemes::Count));
    for (unsigned i = 1; i < ColorThemes::Count; ++i) {
        TEST_ASSERT_EQUAL(i, ColorThemes::byKey(ColorThemes::key(i)));
        TEST_ASSERT_TRUE(std::strlen(ColorThemes::name(i)) <= 10);
    }
    TEST_ASSERT_FALSE(ColorThemes::valid(ColorThemes::byKey("unknown")));
    TEST_ASSERT_FALSE(ColorThemes::valid(ColorThemes::byKey(nullptr)));
}
void test_color_theme_recolours_roles_and_keeps_the_layout() {
    static Theme base, themed; // 2.3 KiB each: off the stack.
    base = Theme{}; // The stock palette; the elements coloured by role, as a theme file has them.
    for (unsigned mode = 0; mode < InstrumentModeCount; ++mode) {
        base.elements[mode][unsigned(ElementId::Status)] = {6, 2, 160, 16, base.foreground, 12, true, {}};
        base.elements[mode][unsigned(ElementId::Unit)] = {252, 103, 60, 32, base.accent, 24, true, {}};
        base.elements[mode][unsigned(ElementId::Parameters)] = {2, 22, 316, 32, mode ? base.generator : base.channel1, 12, true, {}};
    }
    base.elements[0][unsigned(ElementId::Details)].color = 0x123456; // Set by hand in theme.json.
    ColorThemes::apply(ColorThemes::byKey("dagslys"), base, themed);
    TEST_ASSERT_EQUAL_HEX32(0xf4f1ea, themed.background);
    TEST_ASSERT_EQUAL_HEX32(0x1b2330, themed.foreground);
    TEST_ASSERT_EQUAL_HEX32(0xb45309, themed.channel1);
    for (unsigned mode = 0; mode < InstrumentModeCount; ++mode)
        for (unsigned i = 0; i < ElementCount; ++i) {
            const auto &was = base.elements[mode][i], &now = themed.elements[mode][i];
            TEST_ASSERT_EQUAL(was.x, now.x); TEST_ASSERT_EQUAL(was.y, now.y);
            TEST_ASSERT_EQUAL(was.width, now.width); TEST_ASSERT_EQUAL(was.height, now.height);
            TEST_ASSERT_EQUAL(was.font, now.font); TEST_ASSERT_EQUAL(was.visible, now.visible);
            if (was.color == base.foreground) TEST_ASSERT_EQUAL_HEX32(themed.foreground, now.color);
            if (was.color == base.accent) TEST_ASSERT_EQUAL_HEX32(themed.accent, now.color);
            if (was.color == base.channel1) TEST_ASSERT_EQUAL_HEX32(themed.channel1, now.color);
            if (was.color == base.generator) TEST_ASSERT_EQUAL_HEX32(themed.generator, now.color);
        }
    TEST_ASSERT_EQUAL_HEX32(0x123456, themed.elements[0][unsigned(ElementId::Details)].color);
    TEST_ASSERT_TRUE(themed.layout == base.layout);
    ColorThemes::apply(0, base, themed); // The theme's own colours.
    TEST_ASSERT_EQUAL_HEX32(base.background, themed.background);
    TEST_ASSERT_EQUAL_HEX32(base.accent, themed.accent);
}

void test_color_theme_recolours_in_place_as_the_store_does() {
    // ThemeStore::recolor works on its one theme: the same result as a copy, and the same again when a
    // rebuild asks for the palette the theme already has.
    static Theme base, copied, placed;
    base = Theme{};
    for (unsigned mode = 0; mode < InstrumentModeCount; ++mode) {
        base.elements[mode][unsigned(ElementId::Status)] = {6, 2, 160, 16, base.muted, 12, true, {}};
        base.elements[mode][unsigned(ElementId::Unit)] = {252, 103, 60, 32, base.channel2, 24, true, {}}; // The stock accent too.
        base.elements[mode][unsigned(ElementId::Parameters)] = {2, 22, 316, 32, base.channel1, 12, true, {}};
    }
    for (unsigned palette = 1; palette < ColorThemes::Count; ++palette) {
        ColorThemes::apply(palette, base, copied);
        placed = base;
        ColorThemes::recolor(palette, placed);
        ColorThemes::apply(palette, placed, placed); // Base and result the same theme.
        TEST_ASSERT_EQUAL_HEX32(copied.background, placed.background);
        TEST_ASSERT_EQUAL_HEX32(copied.cursor, placed.cursor);
        for (unsigned mode = 0; mode < InstrumentModeCount; ++mode)
            for (unsigned i = 0; i < ElementCount; ++i)
                TEST_ASSERT_EQUAL_HEX32(copied.elements[mode][i].color, placed.elements[mode][i].color);
        TEST_ASSERT_EQUAL_HEX32(placed.muted, placed.elements[0][unsigned(ElementId::Status)].color);
        TEST_ASSERT_EQUAL_HEX32(placed.accent, placed.elements[0][unsigned(ElementId::Unit)].color);
        TEST_ASSERT_EQUAL_HEX32(placed.channel1, placed.elements[0][unsigned(ElementId::Parameters)].color);
    }
    placed = base;
    ColorThemes::recolor(0, placed); // No palette: nothing changes.
    ColorThemes::recolor(ColorThemes::Count, placed);
    TEST_ASSERT_EQUAL_HEX32(base.background, placed.background);
    TEST_ASSERT_EQUAL_HEX32(base.channel1, placed.elements[0][unsigned(ElementId::Parameters)].color);
}

void test_fork_settings_share_one_byte_without_touching_each_other() {
    Preferences prefs;
    TEST_ASSERT_FALSE(prefs.wirelessPower());
    TEST_ASSERT_FALSE(prefs.wirelessUpdate()); // Firmware over Wi-Fi and Bluetooth: off as shipped.
    TEST_ASSERT_EQUAL_UINT(0, prefs.colorTheme());
    for (unsigned theme = 0; theme < ColorThemes::Count; ++theme)
        for (unsigned bits = 0; bits < 4; ++bits) {
            prefs.wirelessPower(bits & 1); prefs.wirelessUpdate(bits & 2); prefs.colorTheme(theme);
            TEST_ASSERT_EQUAL(bool(bits & 1), prefs.wirelessPower());
            TEST_ASSERT_EQUAL(bool(bits & 2), prefs.wirelessUpdate());
            TEST_ASSERT_EQUAL_UINT(theme, prefs.colorTheme());
            prefs.wirelessUpdate(!(bits & 2)); // Each alone leaves the others.
            TEST_ASSERT_EQUAL(bool(bits & 1), prefs.wirelessPower());
            TEST_ASSERT_EQUAL_UINT(theme, prefs.colorTheme());
        }
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_color_themes_have_unique_keys);
    RUN_TEST(test_color_theme_recolours_roles_and_keeps_the_layout);
    RUN_TEST(test_color_theme_recolours_in_place_as_the_store_does);
    RUN_TEST(test_fork_settings_share_one_byte_without_touching_each_other);
    return UNITY_END();
}
