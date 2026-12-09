#pragma once
#include <cstdint>

namespace openosc::companion {
// The fork's Wi-Fi awake time (Command::Awake): how long the module's radio stays fully awake after it
// joins a network, so that phones and computers find it by name (openosc.local, Bonjour). Power save
// sleeps between beacons, and many access points then deliver the multicast queries late or not at all.
// 0: power save at once (upstream's behaviour); AwakeAlways: never power save while joined.
inline constexpr uint8_t AwakeAlways = 255;
inline constexpr uint8_t AwakeMinutes[] = {0, 1, 5, 15, 60, AwakeAlways};
inline constexpr unsigned AwakeCount = sizeof AwakeMinutes;
inline constexpr uint8_t DefaultAwakeMinutes = 1;
constexpr bool awakeValid(uint8_t minutes) {
    for (auto value : AwakeMinutes) if (value == minutes) return true;
    return false;
}
constexpr unsigned awakeIndex(uint8_t minutes) {
    for (unsigned i = 0; i < AwakeCount; ++i) if (AwakeMinutes[i] == minutes) return i;
    return 1;
}
// Whether the radio is still in its awake time, `joinedFor` ms after the network came up.
constexpr bool awakeAfter(uint8_t minutes, uint32_t joinedFor) {
    return minutes == AwakeAlways || joinedFor < uint32_t(minutes) * 60000u;
}
} // namespace openosc::companion
