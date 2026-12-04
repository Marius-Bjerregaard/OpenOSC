#pragma once
#include "openosc/companion/protocol.hpp"
#include <cstddef>
#include <cstdint>
#include <cstring>

// The wire format of the module's Bluetooth Wi-Fi setup service (docs/ble-wifi-setup.md): what a
// central writes to Control and what the module notifies on Events.
namespace openosc::companion::wifisetup {
enum Opcode : uint8_t { OpScan = 1, OpJoin = 2, OpStatus = 3, OpForget = 4, OpSaved = 5 };
enum Event : uint8_t {
    EventNetwork = 0x81, EventScanDone = 0x82, EventStatus = 0x83, EventError = 0x84,
    EventSaved = 0x85, EventSavedDone = 0x86,
};
enum Error : uint8_t { ErrorBusy = 1, ErrorScanFailed = 2, ErrorJoinFailed = 3, ErrorForgetFailed = 4 };
enum State : uint8_t { StateOff = 0, StateJoining = 1, StateConnected = 2, StateNotConnected = 3, StateAccessPoint = 4 };

inline constexpr size_t ControlBytes = 2 + SsidBytes + PasswordBytes; // The longest write: a join.
inline constexpr size_t EventBytes = 7 + SsidBytes;                   // The longest notification: a status.

struct Request {
    enum class Kind : uint8_t { None, Scan, Join, Status, Forget, Saved } kind = Kind::None;
    char ssid[SsidBytes + 1]{};         // Join; Forget: empty means the network in use.
    char password[PasswordBytes + 1]{}; // Join: empty for an open network.
};
enum class Parsed : uint8_t { Ok, BadLength, Unsupported };

namespace detail {
// [length][name], optionally followed by more: the name without NUL bytes, 1..SsidBytes long.
inline bool name(const uint8_t *bytes, size_t count, char *ssid, size_t &used) {
    const size_t size = count ? bytes[0] : 0;
    if (!size || size > SsidBytes || size + 1 > count || std::memchr(bytes + 1, 0, size)) return false;
    std::memcpy(ssid, bytes + 1, size);
    ssid[size] = '\0';
    used = size + 1;
    return true;
}
} // namespace detail

inline Parsed parse(const uint8_t *bytes, size_t count, Request &request) {
    request = {};
    if (!bytes || !count || count > ControlBytes) return Parsed::BadLength;
    switch (bytes[0]) {
    case OpScan: if (count != 1) return Parsed::BadLength; request.kind = Request::Kind::Scan; return Parsed::Ok;
    case OpStatus: if (count != 1) return Parsed::BadLength; request.kind = Request::Kind::Status; return Parsed::Ok;
    case OpSaved: if (count != 1) return Parsed::BadLength; request.kind = Request::Kind::Saved; return Parsed::Ok;
    case OpForget: {
        size_t used = 0;
        if (count > 1 && (!detail::name(bytes + 1, count - 1, request.ssid, used) || used != count - 1)) return Parsed::BadLength;
        request.kind = Request::Kind::Forget;
        return Parsed::Ok;
    }
    case OpJoin: {
        // [2][SSID length][SSID][password]: the password runs to the end (none: an open network).
        size_t used = 0;
        if (!detail::name(bytes + 1, count - 1, request.ssid, used)) return Parsed::BadLength;
        const uint8_t *secret = bytes + 1 + used;
        const size_t size = count - 1 - used;
        if (size > PasswordBytes || (size && size < 8) || (size && std::memchr(secret, 0, size))) {
            request = {};
            return Parsed::BadLength;
        }
        if (size) std::memcpy(request.password, secret, size);
        request.kind = Request::Kind::Join;
        return Parsed::Ok;
    }
    default: return Parsed::Unsupported;
    }
}

// The notifications. Each writes at most EventBytes to `out` and returns its size.
inline size_t named(uint8_t *out, size_t head, const char *ssid) {
    const size_t size = ssid ? strnlen(ssid, SsidBytes) : 0;
    if (size) std::memcpy(out + head, ssid, size);
    return head + size;
}
inline size_t network(uint8_t *out, uint8_t index, int8_t rssi, bool secure, const char *ssid) {
    out[0] = EventNetwork; out[1] = index; out[2] = uint8_t(rssi); out[3] = secure;
    return named(out, 4, ssid);
}
inline size_t saved(uint8_t *out, uint8_t index, bool inUse, const char *ssid) {
    out[0] = EventSaved; out[1] = index; out[2] = inUse;
    return named(out, 3, ssid);
}
inline size_t status(uint8_t *out, Mode mode, State state, uint32_t ipv4, const char *ssid) {
    out[0] = EventStatus; out[1] = uint8_t(mode); out[2] = state;
    out[3] = uint8_t(ipv4 >> 24); out[4] = uint8_t(ipv4 >> 16); out[5] = uint8_t(ipv4 >> 8); out[6] = uint8_t(ipv4);
    return named(out, 7, ssid);
}
inline State state(Mode mode, bool connected, bool joining) {
    if (mode == Mode::AccessPoint) return StateAccessPoint;
    if (mode != Mode::Station) return StateOff;
    return connected ? StateConnected : joining ? StateJoining : StateNotConnected;
}
} // namespace openosc::companion::wifisetup
