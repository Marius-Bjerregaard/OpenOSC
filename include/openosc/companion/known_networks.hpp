#pragma once
#include "openosc/companion/protocol.hpp"
#include <cstdint>
#include <cstring>

namespace openosc::companion {
// The Wi-Fi networks the module has joined, most recent first (docs/ble-wifi-setup.md). The module keeps
// them as one NVS blob and joins the strongest one it sees when the instrument wakes it.
struct KnownNetworks {
    static constexpr unsigned Capacity = 5;
    static constexpr uint8_t Version = 1;
    struct Entry {
        char ssid[SsidBytes + 1];
        char password[PasswordBytes + 1];
    };
    uint8_t version = Version, count = 0;
    Entry entries[Capacity]{};

    static bool validName(const char *ssid) {
        const size_t size = ssid ? strnlen(ssid, SsidBytes + 1) : 0;
        return size && size <= SsidBytes;
    }
    static bool validPassword(const char *password) {
        const size_t size = password ? strnlen(password, PasswordBytes + 1) : PasswordBytes + 1;
        return size <= PasswordBytes && (!size || size >= 8);
    }
    // A blob read from storage: its version, count and every string within its bounds.
    bool valid() const {
        if (version != Version || count > Capacity) return false;
        for (unsigned i = 0; i < count; ++i)
            if (!validName(entries[i].ssid) || !validPassword(entries[i].password)) return false;
        return true;
    }
    int find(const char *ssid) const {
        if (!ssid) return -1;
        for (unsigned i = 0; i < count; ++i)
            if (!std::strncmp(entries[i].ssid, ssid, SsidBytes + 1)) return int(i);
        return -1;
    }
    // Puts the network first; one already known moves up with its new password, and the oldest
    // gives way when the list is full.
    bool remember(const char *ssid, const char *password) {
        if (!validName(ssid) || !validPassword(password)) return false;
        Entry entry{};
        std::strncpy(entry.ssid, ssid, SsidBytes);
        std::strncpy(entry.password, password, PasswordBytes);
        int from = find(ssid);
        if (from < 0) {
            if (count < Capacity) ++count;
            from = int(count) - 1;
        }
        for (int i = from; i > 0; --i) entries[i] = entries[i - 1];
        entries[0] = entry;
        return true;
    }
    bool forget(const char *ssid) {
        const int at = find(ssid);
        if (at < 0) return false;
        for (unsigned i = unsigned(at); i + 1 < count; ++i) entries[i] = entries[i + 1];
        entries[--count] = Entry{};
        return true;
    }
    // Of the scanned networks (name(i) and rssi(i) for i < seen), the strongest one that is known:
    // its index in entries, or -1.
    template <class Name, class Rssi> int strongest(unsigned seen, Name name, Rssi rssi) const {
        int best = -1, level = 0;
        for (unsigned i = 0; i < seen; ++i) {
            const int at = find(name(i));
            if (at < 0) continue;
            const int signal = rssi(i);
            if (best < 0 || signal > level) { best = at; level = signal; }
        }
        return best;
    }
};
} // namespace openosc::companion
