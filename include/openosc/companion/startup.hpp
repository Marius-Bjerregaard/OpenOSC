#pragma once
#include "openosc/companion/protocol.hpp"
#include <cstdint>

namespace openosc::companion {
// What the module does with its radios when the instrument wakes it: the Wi-Fi mode and Bluetooth
// state the user chose last come back, Wi-Fi first.
//
// Station with a saved network: the module scans. A known network in range is joined; with Bluetooth
// chosen too, Bluetooth stays off while Wi-Fi connects and starts only if no known network is in range
// or the join gets no address within JoinMs. Without Bluetooth the join is retried as before.
// Access point: Bluetooth waits until the user turns Wi-Fi off. Wi-Fi off: Bluetooth as chosen.
class Startup {
public:
    enum class Action : uint8_t { None, Scan, JoinSaved, StartAccessPoint, WifiOffBluetoothOn, BluetoothOn };
    static constexpr uint32_t JoinMs = 20000;

    Action begin(Mode wifi, bool bluetooth, bool knownNetwork) {
        bluetooth_ = bluetooth;
        state_ = State::Done;
        if (wifi == Mode::Station && knownNetwork) { state_ = State::Scanning; return Action::Scan; }
        if (wifi == Mode::AccessPoint) return Action::StartAccessPoint;
        return bluetooth ? Action::BluetoothOn : Action::None;
    }
    // The start-up scan ended. ran: it ran at all. found: a known network was seen. listFull: the scan
    // list was full, so a weaker known network may have been cut off.
    Action scanned(bool ran, bool found, bool listFull, uint32_t now) {
        if (state_ != State::Scanning) return Action::None;
        if (bluetooth_ && ran && !found && !listFull) { state_ = State::Done; return Action::WifiOffBluetoothOn; }
        state_ = bluetooth_ ? State::Joining : State::Done;
        deadline_ = now + JoinMs;
        return Action::JoinSaved;
    }
    // Wi-Fi could not start (Station or Access point).
    Action wifiFailed() {
        state_ = State::Done;
        return bluetooth_ ? Action::BluetoothOn : Action::None;
    }
    // Every pass while joining. station: still in Station mode. connected: it has an address.
    Action poll(bool station, bool connected, uint32_t now) {
        if (state_ != State::Joining) return Action::None;
        if (!station || connected) { state_ = State::Done; return Action::None; }
        if (int32_t(now - deadline_) < 0) return Action::None;
        state_ = State::Done;
        return Action::WifiOffBluetoothOn;
    }
    // The user chose a Wi-Fi mode or a network: the start-up sequence ends there.
    void userChose() { state_ = State::Done; }
    bool scanning() const { return state_ == State::Scanning; }
    bool pending() const { return state_ != State::Done; }

private:
    enum class State : uint8_t { Done, Scanning, Joining };
    State state_ = State::Done;
    bool bluetooth_ = false;
    uint32_t deadline_ = 0;
};
} // namespace openosc::companion
