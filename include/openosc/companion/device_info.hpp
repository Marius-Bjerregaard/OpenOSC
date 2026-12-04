#pragma once
#include "openosc/companion/protocol.hpp"
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace openosc::companion {
// What the instrument tells the module about itself (Command::DeviceInfo), for the module's Bluetooth
// Device Information and Battery services: [battery %][flags][model low][model high][firmware text].
struct DeviceInfo {
    static constexpr uint8_t UnknownBattery = 255;
    static constexpr unsigned FirmwareBytes = 31, Head = 4;
    enum Flag : uint8_t { ExternalPower = 1 };
    uint8_t battery = UnknownBattery; // 0..100, or UnknownBattery.
    bool externalPower = false;
    uint16_t model = 0;               // 703 or 706.
    char firmware[FirmwareBytes + 1]{};

    size_t encode(uint8_t *out) const {
        out[0] = battery; out[1] = externalPower ? ExternalPower : 0;
        out[2] = uint8_t(model); out[3] = uint8_t(model >> 8);
        const size_t size = strnlen(firmware, FirmwareBytes);
        std::memcpy(out + Head, firmware, size);
        return Head + size;
    }
    static bool decode(const uint8_t *bytes, size_t count, DeviceInfo &info) {
        if (!bytes || count < Head || count > Head + FirmwareBytes) return false;
        if (bytes[0] > 100 && bytes[0] != UnknownBattery) return false;
        if (std::memchr(bytes + Head, 0, count - Head)) return false;
        info = {};
        info.battery = bytes[0];
        info.externalPower = bytes[1] & ExternalPower;
        info.model = uint16_t(bytes[2] | bytes[3] << 8);
        std::memcpy(info.firmware, bytes + Head, count - Head);
        return true;
    }
    bool operator==(const DeviceInfo &o) const {
        return battery == o.battery && externalPower == o.externalPower && model == o.model &&
               !std::strncmp(firmware, o.firmware, sizeof firmware);
    }
    bool operator!=(const DeviceInfo &o) const { return !(*this == o); }
};
static_assert(DeviceInfo::Head + DeviceInfo::FirmwareBytes <= Payload);
} // namespace openosc::companion
