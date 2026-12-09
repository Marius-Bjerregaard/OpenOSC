#pragma once
#include <cstdint>

namespace openosc::companion {
class LocalName {
public:
    static constexpr char Host[] = "openosc";
    static bool matchesHttpOrigin(const char *origin, uint32_t ipv4);
    // instance: the name shown when browsing (the module's network name); null: the default.
    // scpiPort: the raw SCPI port to advertise (_scpi-raw._tcp); 0: not served.
    void start(const char *instance = nullptr, uint16_t scpiPort = 0);
    // Wi-Fi SCPI turned on (its port) or off (0) while running.
    void scpi(uint16_t port);
    bool stop(); // True when it was running: the goodbyes for its names are on their way.

private:
    bool running_ = false;
    uint16_t scpiPort_ = 0;
};
}
