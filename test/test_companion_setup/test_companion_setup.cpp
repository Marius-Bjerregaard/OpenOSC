#include "openosc/companion/protocol.hpp"
#include "openosc/companion/awake.hpp"
#include "openosc/companion/device_info.hpp"
#include "openosc/companion/known_networks.hpp"
#include "openosc/companion/startup.hpp"
#include "openosc/companion/wifi_setup.hpp"
#include <cstring>
#include <unity.h>

using namespace openosc::companion;
using Action = Startup::Action;

void setUp() {}
void tearDown() {}

// Known networks.
void test_known_networks_keep_the_most_recent_first() {
    KnownNetworks known;
    TEST_ASSERT_TRUE(known.valid());
    TEST_ASSERT_TRUE(known.remember("home", "password1"));
    TEST_ASSERT_TRUE(known.remember("work", "password2"));
    TEST_ASSERT_EQUAL(2, known.count);
    TEST_ASSERT_EQUAL_STRING("work", known.entries[0].ssid);
    TEST_ASSERT_EQUAL_STRING("home", known.entries[1].ssid);
    TEST_ASSERT_TRUE(known.remember("home", "password3")); // Joined again: first, with its new password.
    TEST_ASSERT_EQUAL(2, known.count);
    TEST_ASSERT_EQUAL_STRING("home", known.entries[0].ssid);
    TEST_ASSERT_EQUAL_STRING("password3", known.entries[0].password);
    TEST_ASSERT_EQUAL_STRING("work", known.entries[1].ssid);
    TEST_ASSERT_TRUE(known.valid());
}
void test_known_networks_drop_the_oldest_when_full() {
    KnownNetworks known;
    const char *names[] = {"a", "b", "c", "d", "e", "f"};
    for (const char *name : names) TEST_ASSERT_TRUE(known.remember(name, ""));
    TEST_ASSERT_EQUAL(KnownNetworks::Capacity, known.count);
    TEST_ASSERT_EQUAL_STRING("f", known.entries[0].ssid);
    TEST_ASSERT_EQUAL(-1, known.find("a"));
    TEST_ASSERT_EQUAL(4, known.find("b"));
}
void test_known_networks_reject_bad_names_and_passwords() {
    KnownNetworks known;
    TEST_ASSERT_FALSE(known.remember("", "password1"));
    TEST_ASSERT_FALSE(known.remember("home", "short"));
    TEST_ASSERT_FALSE(known.remember("123456789012345678901234567890123", "password1")); // 33 bytes.
    TEST_ASSERT_TRUE(known.remember("12345678901234567890123456789012", "")); // 32 bytes, open.
    TEST_ASSERT_EQUAL(1, known.count);
    TEST_ASSERT_FALSE(known.remember("home", nullptr));
}
void test_known_networks_forget_closes_the_gap() {
    KnownNetworks known;
    known.remember("a", ""); known.remember("b", ""); known.remember("c", "");
    TEST_ASSERT_TRUE(known.forget("b"));
    TEST_ASSERT_FALSE(known.forget("b"));
    TEST_ASSERT_EQUAL(2, known.count);
    TEST_ASSERT_EQUAL_STRING("c", known.entries[0].ssid);
    TEST_ASSERT_EQUAL_STRING("a", known.entries[1].ssid);
    TEST_ASSERT_EQUAL_STRING("", known.entries[2].ssid);
    TEST_ASSERT_TRUE(known.valid());
}
void test_known_networks_refuse_a_damaged_blob() {
    KnownNetworks known;
    known.remember("home", "password1");
    KnownNetworks damaged = known;
    damaged.version = 9;
    TEST_ASSERT_FALSE(damaged.valid());
    damaged = known; damaged.count = KnownNetworks::Capacity + 1;
    TEST_ASSERT_FALSE(damaged.valid());
    damaged = known; std::memset(damaged.entries[0].ssid, 'x', sizeof damaged.entries[0].ssid); // No terminator.
    TEST_ASSERT_FALSE(damaged.valid());
    damaged = known; damaged.entries[0].ssid[0] = '\0';
    TEST_ASSERT_FALSE(damaged.valid());
}
void test_known_networks_pick_the_strongest_seen() {
    KnownNetworks known;
    known.remember("home", "password1");
    known.remember("phone", "password2");
    const char *seen[] = {"neighbour", "home", "phone", "cafe"};
    const int levels[] = {-40, -70, -55, -60};
    const auto name = [&](unsigned i) { return seen[i]; };
    const auto rssi = [&](unsigned i) { return levels[i]; };
    TEST_ASSERT_EQUAL(known.find("phone"), known.strongest(4, name, rssi));
    TEST_ASSERT_EQUAL(known.find("home"), known.strongest(2, name, rssi));
    TEST_ASSERT_EQUAL(-1, known.strongest(1, name, rssi));
    TEST_ASSERT_EQUAL(-1, known.strongest(0, name, rssi));
}

// Start-up.
void test_startup_with_nothing_chosen_leaves_the_radios_off() {
    Startup startup;
    TEST_ASSERT_EQUAL(Action::None, startup.begin(Mode::Off, false, false));
    TEST_ASSERT_FALSE(startup.pending());
    TEST_ASSERT_EQUAL(Action::None, startup.begin(Mode::Station, false, false)); // Station, nothing saved.
}
void test_startup_bluetooth_alone() {
    Startup startup;
    TEST_ASSERT_EQUAL(Action::BluetoothOn, startup.begin(Mode::Off, true, true));
    TEST_ASSERT_EQUAL(Action::BluetoothOn, startup.begin(Mode::Station, true, false));
    TEST_ASSERT_FALSE(startup.pending());
}
void test_startup_access_point_keeps_bluetooth_waiting() {
    Startup startup;
    TEST_ASSERT_EQUAL(Action::StartAccessPoint, startup.begin(Mode::AccessPoint, true, true));
    TEST_ASSERT_FALSE(startup.pending());
    TEST_ASSERT_EQUAL(Action::BluetoothOn, startup.wifiFailed()); // The access point did not start.
    TEST_ASSERT_EQUAL(Action::StartAccessPoint, startup.begin(Mode::AccessPoint, false, false));
    TEST_ASSERT_EQUAL(Action::None, startup.wifiFailed());
}
void test_startup_joins_a_known_network_and_keeps_bluetooth_off() {
    Startup startup;
    TEST_ASSERT_EQUAL(Action::Scan, startup.begin(Mode::Station, true, true));
    TEST_ASSERT_TRUE(startup.scanning());
    TEST_ASSERT_EQUAL(Action::JoinSaved, startup.scanned(true, true, false, 1000));
    TEST_ASSERT_FALSE(startup.scanning());
    TEST_ASSERT_TRUE(startup.pending());
    TEST_ASSERT_EQUAL(Action::None, startup.poll(true, false, 5000));
    TEST_ASSERT_EQUAL(Action::None, startup.poll(true, true, 6000)); // Connected.
    TEST_ASSERT_FALSE(startup.pending());
    TEST_ASSERT_EQUAL(Action::None, startup.poll(true, false, 60000)); // A later drop does not start Bluetooth.
}
void test_startup_goes_to_bluetooth_at_once_when_no_known_network_is_in_range() {
    Startup startup;
    startup.begin(Mode::Station, true, true);
    TEST_ASSERT_EQUAL(Action::WifiOffBluetoothOn, startup.scanned(true, false, false, 1000));
    TEST_ASSERT_FALSE(startup.pending());
    TEST_ASSERT_EQUAL(Action::None, startup.poll(false, false, 90000));
}
void test_startup_tries_the_saved_network_when_the_scan_says_little() {
    Startup startup;
    startup.begin(Mode::Station, true, true);
    TEST_ASSERT_EQUAL(Action::JoinSaved, startup.scanned(true, false, true, 0)); // A full list may hide it.
    TEST_ASSERT_EQUAL(Action::None, startup.poll(true, false, Startup::JoinMs - 1));
    TEST_ASSERT_EQUAL(Action::WifiOffBluetoothOn, startup.poll(true, false, Startup::JoinMs));
    TEST_ASSERT_FALSE(startup.pending());
    startup.begin(Mode::Station, true, true);
    TEST_ASSERT_EQUAL(Action::JoinSaved, startup.scanned(false, false, false, 0)); // The scan did not run.
    TEST_ASSERT_TRUE(startup.pending());
}
void test_startup_without_bluetooth_keeps_trying_wifi() {
    Startup startup;
    TEST_ASSERT_EQUAL(Action::Scan, startup.begin(Mode::Station, false, true));
    TEST_ASSERT_EQUAL(Action::JoinSaved, startup.scanned(true, false, false, 0));
    TEST_ASSERT_FALSE(startup.pending());
    TEST_ASSERT_EQUAL(Action::None, startup.poll(true, false, 10 * Startup::JoinMs));
    TEST_ASSERT_EQUAL(Action::None, startup.wifiFailed());
}
void test_startup_ends_when_the_user_chooses() {
    Startup startup;
    startup.begin(Mode::Station, true, true);
    startup.userChose();
    TEST_ASSERT_EQUAL(Action::None, startup.scanned(true, false, false, 0));
    startup.begin(Mode::Station, true, true);
    startup.scanned(true, true, false, 0);
    startup.userChose();
    TEST_ASSERT_EQUAL(Action::None, startup.poll(true, false, 10 * Startup::JoinMs));
    startup.begin(Mode::Station, true, true);
    startup.scanned(true, true, false, 0);
    TEST_ASSERT_EQUAL(Action::None, startup.poll(false, false, 100)); // Wi-Fi was turned off meanwhile.
    TEST_ASSERT_FALSE(startup.pending());
}
void test_startup_join_deadline_survives_the_tick_wrap() {
    Startup startup;
    startup.begin(Mode::Station, true, true);
    const uint32_t start = 0xFFFFF000u;
    startup.scanned(true, true, false, start);
    TEST_ASSERT_EQUAL(Action::None, startup.poll(true, false, start + Startup::JoinMs - 1));
    TEST_ASSERT_EQUAL(Action::WifiOffBluetoothOn, startup.poll(true, false, start + Startup::JoinMs));
}

// The Bluetooth Wi-Fi setup wire format.
using wifisetup::Parsed;
using wifisetup::Request;
void test_wifi_setup_parses_the_simple_requests() {
    Request request;
    const uint8_t scan[] = {1}, status[] = {3}, saved[] = {5}, forget[] = {4};
    TEST_ASSERT_TRUE(wifisetup::parse(scan, 1, request) == Parsed::Ok && request.kind == Request::Kind::Scan);
    TEST_ASSERT_TRUE(wifisetup::parse(status, 1, request) == Parsed::Ok && request.kind == Request::Kind::Status);
    TEST_ASSERT_TRUE(wifisetup::parse(saved, 1, request) == Parsed::Ok && request.kind == Request::Kind::Saved);
    TEST_ASSERT_TRUE(wifisetup::parse(forget, 1, request) == Parsed::Ok && request.kind == Request::Kind::Forget);
    TEST_ASSERT_EQUAL_STRING("", request.ssid);
    const uint8_t extra[] = {1, 0}, unknown[] = {9};
    TEST_ASSERT_TRUE(wifisetup::parse(extra, 2, request) == Parsed::BadLength);
    TEST_ASSERT_TRUE(wifisetup::parse(unknown, 1, request) == Parsed::Unsupported);
    TEST_ASSERT_TRUE(wifisetup::parse(scan, 0, request) == Parsed::BadLength);
    TEST_ASSERT_TRUE(wifisetup::parse(nullptr, 1, request) == Parsed::BadLength);
    TEST_ASSERT_TRUE(request.kind == Request::Kind::None);
}
void test_wifi_setup_parses_a_join() {
    Request request;
    const uint8_t join[] = {2, 4, 'h', 'o', 'm', 'e', 'p', 'a', 's', 's', 'w', 'o', 'r', 'd'};
    TEST_ASSERT_TRUE(wifisetup::parse(join, sizeof join, request) == Parsed::Ok);
    TEST_ASSERT_TRUE(request.kind == Request::Kind::Join);
    TEST_ASSERT_EQUAL_STRING("home", request.ssid);
    TEST_ASSERT_EQUAL_STRING("password", request.password);
    TEST_ASSERT_TRUE(wifisetup::parse(join, 6, request) == Parsed::Ok); // Open network.
    TEST_ASSERT_EQUAL_STRING("", request.password);
    TEST_ASSERT_TRUE(wifisetup::parse(join, 13, request) == Parsed::BadLength); // 7-byte password.
    TEST_ASSERT_TRUE(request.kind == Request::Kind::None);
    TEST_ASSERT_EQUAL_STRING("", request.ssid);
    TEST_ASSERT_TRUE(wifisetup::parse(join, 5, request) == Parsed::BadLength); // Name cut short.
    const uint8_t empty[] = {2, 0}, nul[] = {2, 2, 'a', 0, '1', '2', '3', '4', '5', '6', '7', '8'};
    TEST_ASSERT_TRUE(wifisetup::parse(empty, sizeof empty, request) == Parsed::BadLength);
    TEST_ASSERT_TRUE(wifisetup::parse(nul, sizeof nul, request) == Parsed::BadLength);
}
void test_wifi_setup_takes_the_longest_join_and_no_more() {
    uint8_t join[wifisetup::ControlBytes + 1]{};
    join[0] = 2; join[1] = SsidBytes;
    std::memset(join + 2, 'n', SsidBytes);
    std::memset(join + 2 + SsidBytes, 'p', PasswordBytes + 1);
    Request request;
    TEST_ASSERT_TRUE(wifisetup::parse(join, wifisetup::ControlBytes, request) == Parsed::Ok);
    TEST_ASSERT_EQUAL(SsidBytes, std::strlen(request.ssid));
    TEST_ASSERT_EQUAL(PasswordBytes, std::strlen(request.password));
    TEST_ASSERT_TRUE(wifisetup::parse(join, wifisetup::ControlBytes + 1, request) == Parsed::BadLength);
}
void test_wifi_setup_parses_forget_by_name() {
    Request request;
    const uint8_t forget[] = {4, 4, 'w', 'o', 'r', 'k'};
    TEST_ASSERT_TRUE(wifisetup::parse(forget, sizeof forget, request) == Parsed::Ok);
    TEST_ASSERT_EQUAL_STRING("work", request.ssid);
    const uint8_t trailing[] = {4, 2, 'w', 'o', 'r', 'k'};
    TEST_ASSERT_TRUE(wifisetup::parse(trailing, sizeof trailing, request) == Parsed::BadLength);
}
void test_wifi_setup_encodes_its_notifications() {
    uint8_t out[wifisetup::EventBytes];
    size_t size = wifisetup::network(out, 2, -61, true, "home");
    const uint8_t network[] = {0x81, 2, uint8_t(-61), 1, 'h', 'o', 'm', 'e'};
    TEST_ASSERT_EQUAL(sizeof network, size);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(network, out, size);
    size = wifisetup::saved(out, 1, false, "work");
    const uint8_t saved[] = {0x85, 1, 0, 'w', 'o', 'r', 'k'};
    TEST_ASSERT_EQUAL(sizeof saved, size);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(saved, out, size);
    size = wifisetup::status(out, Mode::Station, wifisetup::StateConnected, 0xC0A8012Au, "home");
    const uint8_t status[] = {0x83, 1, 2, 192, 168, 1, 42, 'h', 'o', 'm', 'e'};
    TEST_ASSERT_EQUAL(sizeof status, size);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(status, out, size);
    char longest[SsidBytes + 1];
    std::memset(longest, 'n', SsidBytes); longest[SsidBytes] = '\0';
    TEST_ASSERT_EQUAL(wifisetup::EventBytes, wifisetup::status(out, Mode::Off, wifisetup::StateOff, 0, longest));
    TEST_ASSERT_EQUAL(7, wifisetup::status(out, Mode::Off, wifisetup::StateOff, 0, nullptr));
}
void test_wifi_setup_state_follows_the_mode() {
    TEST_ASSERT_EQUAL(wifisetup::StateOff, wifisetup::state(Mode::Off, true, true));
    TEST_ASSERT_EQUAL(wifisetup::StateAccessPoint, wifisetup::state(Mode::AccessPoint, false, false));
    TEST_ASSERT_EQUAL(wifisetup::StateConnected, wifisetup::state(Mode::Station, true, true));
    TEST_ASSERT_EQUAL(wifisetup::StateJoining, wifisetup::state(Mode::Station, false, true));
    TEST_ASSERT_EQUAL(wifisetup::StateNotConnected, wifisetup::state(Mode::Station, false, false));
}

// Device information.
void test_device_info_round_trip() {
    DeviceInfo info;
    info.battery = 87; info.externalPower = true; info.model = 703;
    std::strcpy(info.firmware, "0.23.11 m12");
    uint8_t wire[Payload];
    const size_t size = info.encode(wire);
    TEST_ASSERT_EQUAL(DeviceInfo::Head + 11, size);
    DeviceInfo decoded;
    TEST_ASSERT_TRUE(DeviceInfo::decode(wire, size, decoded));
    TEST_ASSERT_TRUE(decoded == info);
    info.battery = 86;
    TEST_ASSERT_TRUE(decoded != info);
}
void test_device_info_refuses_bad_frames() {
    DeviceInfo info;
    uint8_t wire[Payload]{};
    TEST_ASSERT_FALSE(DeviceInfo::decode(wire, DeviceInfo::Head - 1, info));
    wire[0] = 101;
    TEST_ASSERT_FALSE(DeviceInfo::decode(wire, DeviceInfo::Head, info));
    wire[0] = DeviceInfo::UnknownBattery;
    TEST_ASSERT_TRUE(DeviceInfo::decode(wire, DeviceInfo::Head, info));
    TEST_ASSERT_EQUAL(DeviceInfo::UnknownBattery, info.battery);
    TEST_ASSERT_EQUAL_STRING("", info.firmware);
    TEST_ASSERT_FALSE(DeviceInfo::decode(wire, DeviceInfo::Head + 2, info)); // NUL bytes in the text.
    TEST_ASSERT_FALSE(DeviceInfo::decode(wire, DeviceInfo::Head + DeviceInfo::FirmwareBytes + 1, info));
}

void test_fork_commands_keep_clear_of_upstreams_numbers() {
    // On the wire between instrument and module: upstream appends its commands after Stream, the fork's
    // start at 0xE0. These numbers are in installed modules.
    TEST_ASSERT_EQUAL_HEX8(0xE0, uint8_t(openosc::companion::Command::DeviceInfo));
    TEST_ASSERT_EQUAL_HEX8(0xE1, uint8_t(openosc::companion::Command::Forget));
    TEST_ASSERT_EQUAL_HEX8(0xE2, uint8_t(openosc::companion::Command::Pairing));
    TEST_ASSERT_EQUAL_HEX8(0xE3, uint8_t(openosc::companion::Command::Awake));
    TEST_ASSERT_EQUAL_HEX8(0xE4, uint8_t(openosc::companion::Command::Known));
    TEST_ASSERT_EQUAL_HEX8(0xE5, uint8_t(openosc::companion::Command::JoinKnown));
    TEST_ASSERT_EQUAL_HEX8(0xE6, uint8_t(openosc::companion::Command::ModuleVersion));
    TEST_ASSERT_TRUE(uint8_t(openosc::companion::Command::Stream) < 0xE0);
}
void test_awake_time_after_joining() {
    using namespace openosc::companion;
    TEST_ASSERT_TRUE(awakeValid(DefaultAwakeMinutes));
    TEST_ASSERT_FALSE(awakeValid(2));
    TEST_ASSERT_FALSE(awakeAfter(0, 0));                 // Off: power save at once.
    TEST_ASSERT_TRUE(awakeAfter(1, 59999));
    TEST_ASSERT_FALSE(awakeAfter(1, 60000));
    TEST_ASSERT_TRUE(awakeAfter(60, 3599999));
    TEST_ASSERT_TRUE(awakeAfter(AwakeAlways, 0xFFFFFFFFu));
    for (unsigned i = 0; i < AwakeCount; ++i) TEST_ASSERT_EQUAL_UINT(i, awakeIndex(AwakeMinutes[i]));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_known_networks_keep_the_most_recent_first);
    RUN_TEST(test_known_networks_drop_the_oldest_when_full);
    RUN_TEST(test_known_networks_reject_bad_names_and_passwords);
    RUN_TEST(test_known_networks_forget_closes_the_gap);
    RUN_TEST(test_known_networks_refuse_a_damaged_blob);
    RUN_TEST(test_known_networks_pick_the_strongest_seen);
    RUN_TEST(test_startup_with_nothing_chosen_leaves_the_radios_off);
    RUN_TEST(test_startup_bluetooth_alone);
    RUN_TEST(test_startup_access_point_keeps_bluetooth_waiting);
    RUN_TEST(test_startup_joins_a_known_network_and_keeps_bluetooth_off);
    RUN_TEST(test_startup_goes_to_bluetooth_at_once_when_no_known_network_is_in_range);
    RUN_TEST(test_startup_tries_the_saved_network_when_the_scan_says_little);
    RUN_TEST(test_startup_without_bluetooth_keeps_trying_wifi);
    RUN_TEST(test_startup_ends_when_the_user_chooses);
    RUN_TEST(test_startup_join_deadline_survives_the_tick_wrap);
    RUN_TEST(test_wifi_setup_parses_the_simple_requests);
    RUN_TEST(test_wifi_setup_parses_a_join);
    RUN_TEST(test_wifi_setup_takes_the_longest_join_and_no_more);
    RUN_TEST(test_wifi_setup_parses_forget_by_name);
    RUN_TEST(test_wifi_setup_encodes_its_notifications);
    RUN_TEST(test_wifi_setup_state_follows_the_mode);
    RUN_TEST(test_device_info_round_trip);
    RUN_TEST(test_device_info_refuses_bad_frames);
    RUN_TEST(test_fork_commands_keep_clear_of_upstreams_numbers);
    RUN_TEST(test_awake_time_after_joining);
    return UNITY_END();
}
