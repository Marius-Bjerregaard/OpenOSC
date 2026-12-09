#include "local_name.hpp"
#include "esp_log.h"
#include "lwip/sockets.h"
#include "mdns.h"
#include <cstdio>
#include <strings.h>

namespace openosc::companion {
bool LocalName::matchesHttpOrigin(const char *origin, uint32_t ipv4) {
    char expected[sizeof "http://" + INET_ADDRSTRLEN];
    std::snprintf(expected, sizeof expected, "http://%s.local", Host);
    if (!strcasecmp(origin, expected)) return true;
    if (!ipv4) return false;
    const in_addr ip{htonl(ipv4)};
    char address[INET_ADDRSTRLEN];
    if (!inet_ntop(AF_INET, &ip, address, sizeof address)) return false;
    std::snprintf(expected, sizeof expected, "http://%s", address);
    return !strcasecmp(origin, expected);
}

void LocalName::start(const char *instance, uint16_t scpiPort) {
    if (running_) return;
    const auto result = mdns_init();
    if (result != ESP_OK) {
        ESP_LOGW("local_name", "mDNS startup failed: %s", esp_err_to_name(result));
        return;
    }
    running_ = true;
    const auto named = mdns_hostname_set(Host);
    if (named != ESP_OK) {
        ESP_LOGW("local_name", "Cannot advertise %s.local: %s", Host, esp_err_to_name(named));
        stop();
        return;
    }
    // DNS-SD (Bonjour): clients find the web admin and the SCPI port by browsing, without a name or address.
    if (instance && *instance) mdns_instance_name_set(instance);
    mdns_txt_item_t page[] = {{"path", "/"}};
    if (mdns_service_add(nullptr, "_http", "_tcp", 80, page, 1) != ESP_OK)
        ESP_LOGW("local_name", "Cannot advertise the web admin");
    scpi(scpiPort);
}

void LocalName::scpi(uint16_t port) {
    if (!running_ || port == scpiPort_) return;
    if (scpiPort_) mdns_service_remove("_scpi-raw", "_tcp");
    scpiPort_ = 0;
    if (!port) return;
    mdns_txt_item_t text[] = {{"txtvers", "1"}, {"product", "OpenOSC"}};
    if (mdns_service_add(nullptr, "_scpi-raw", "_tcp", port, text, 2) == ESP_OK) scpiPort_ = port;
    else ESP_LOGW("local_name", "Cannot advertise SCPI");
}

bool LocalName::stop() {
    if (!running_) return false;
    mdns_free(); // Sends the goodbyes for the services and the host name.
    running_ = false;
    scpiPort_ = 0;
    return true;
}
}
