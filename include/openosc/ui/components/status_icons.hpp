#pragma once
#include "lvgl.h"

namespace openosc::ui {
// The status bar's USB and generator icons: 9x12 alpha maps (scripts/build_status_icons.py) the
// theme colour tints, in the room the words "USB" and "GEN" would take twice over.
class StatusIcons {
public:
    static constexpr int Width = 9, Height = 12;
    static lv_obj_t *usb(lv_obj_t *parent, int x, int y, uint32_t color);
    static lv_obj_t *generator(lv_obj_t *parent, int x, int y, uint32_t color);
    // The Wireless Module's radio in use, in the USB icon's place while no USB host is connected
    // (scripts/build_wireless_icons.py).
    static lv_obj_t *wifi(lv_obj_t *parent, int x, int y, uint32_t color);
    static lv_obj_t *bluetooth(lv_obj_t *parent, int x, int y, uint32_t color);
};
} // namespace openosc::ui
