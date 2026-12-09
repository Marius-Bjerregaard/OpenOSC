#pragma once
#include "esp_app_format.h"
#include "sdkconfig.h"

// The Wireless Module target. Each target accepts only its own application and Recovery images.
#if CONFIG_IDF_TARGET_ESP32C3
#define OPENOSC_COMPANION_CHIP "ESP32-C3"
#elif CONFIG_IDF_TARGET_ESP32S3
#define OPENOSC_COMPANION_CHIP "ESP32-S3"
#else
#error "The OpenOSC Wireless Module supports ESP32-C3 and ESP32-S3."
#endif

// The module's version with the fork's build number (main/CMakeLists.txt), as the instrument shows it.
#if __has_include("openosc_module_version.h")
#include "openosc_module_version.h"
#endif
#ifndef OPENOSC_MODULE_VERSION
#define OPENOSC_MODULE_VERSION "unknown"
#endif

namespace openosc::companion {
inline constexpr esp_chip_id_t ChipId = static_cast<esp_chip_id_t>(CONFIG_IDF_FIRMWARE_CHIP_ID);
}
