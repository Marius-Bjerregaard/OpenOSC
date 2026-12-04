#pragma once
#include "openosc/companion/protocol.hpp"
#include "nvs.h"

namespace openosc::companion {
inline constexpr char SettingsNamespace[] = "companion";
inline constexpr char ApPasswordKey[] = "ap_password";
inline constexpr char DevelopmentKey[] = "development";
// The last Wi-Fi mode (Mode) and Bluetooth state the user chose, restored at wake.
inline constexpr char WifiModeKey[] = "wifi_mode";
inline constexpr char BleKey[] = "ble";
// The networks joined so far (KnownNetworks), most recent first. "ssid" and "password" hold the one in use.
inline constexpr char KnownKey[] = "networks";
bool networkName(char (&name)[ApNameBytes + 1]);
bool validApPassword(const char *password);
void loadApPassword(nvs_handle_t nvs, char (&password)[PasswordBytes + 1]);
bool savedStation(nvs_handle_t nvs, char (&ssid)[SsidBytes + 1], char (&password)[PasswordBytes + 1]);
bool savedDevelopment(nvs_handle_t nvs);
bool savedDevelopment();
}
