#include "bluetooth.hpp"
#include "buzzer.hpp"
#include "instrument_wake.hpp"
#include "network.hpp"
#include "network_identity.hpp"
#include "portal.hpp"
#include "signal_snapshot.hpp"
#include "target.hpp"
#include "openosc/companion/device_info.hpp"
#include "openosc/companion/protocol.hpp"
#include "openosc/companion/startup.hpp"
#include "openosc/companion/wifi_setup.hpp"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_sleep.h"
#include "esp_timer.h"
#include "esp_rom_sys.h"
#include "nvs_flash.h"
#include "esp_system.h"
#include "ota/boot.hpp"
#include "ota/web_network.hpp"
#include "sleep_timer.hpp"
#include "watchdog.hpp"
#include "swd/pins.h"
#include "swd/swd_service.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include "freertos/task.h"

namespace openosc::companion {
namespace {
constexpr gpio_num_t Receive = gpio_num_t(COMPANION_SWCLK), Transmit = gpio_num_t(COMPANION_SWDIO);
constexpr gpio_num_t Recovery = gpio_num_t(COMPANION_RECOVERY);
constexpr InstrumentWake Wake{Receive};
constexpr uart_port_t Uart = UART_NUM_1;
// Keep the web admin reachable after a handoff while the STM32 reconnects.
constexpr uint32_t ReconnectGraceMs = 120000;
constexpr uint32_t DevelopmentAccessMs = 12000;
constexpr uint32_t WebSwdQuietMs = 1000;
// A join requested over Bluetooth: how long to wait for an address before reporting failure.
constexpr uint32_t BleJoinWaitMs = 25000;
uint32_t milliseconds() { return esp_timer_get_time() / 1000; }
[[noreturn]] void sleep() {
    gpio_reset_pin(Transmit);
    gpio_set_direction(Transmit, GPIO_MODE_INPUT);
    gpio_reset_pin(Receive);
    gpio_set_direction(Receive, GPIO_MODE_INPUT);
    gpio_set_pull_mode(Receive, GPIO_PULLDOWN_ONLY);
    for (unsigned i = 0; i < 25 && gpio_get_level(Receive); ++i) vTaskDelay(1);
    if (gpio_get_level(Receive)) {
        // Avoid repeatedly waking on a held-high SWCLK.
        ESP_ERROR_CHECK(esp_sleep_enable_timer_wakeup(2000000));
    } else {
        ESP_ERROR_CHECK(Wake.arm());
    }
    esp_deep_sleep_start();
}

bool recoveryRequested() {
    gpio_set_direction(Recovery, GPIO_MODE_INPUT);
    gpio_set_pull_mode(Recovery, GPIO_PULLUP_ONLY);
    // Physically pull GPIO5 low during an ESP reset to enable a standalone probe.
    vTaskDelay(10);
    return !gpio_get_level(Recovery);
}

// The Speeds[] the UART's clock divides to within 1% (read back from its divider): a bit each.
unsigned speedMask = 1;
// The RX FIFO (SOC_UART_FIFO_LEN, 128 bytes) is drained from this level: room for the interrupt's
// latency at the fastest speed (96 bytes, 264 us at 4 Mbaud).
constexpr int RxFullThreshold = 32;
void startUart() {
    uart_config_t config{};
    config.baud_rate = Baud;
    config.data_bits = UART_DATA_8_BITS;
    config.parity = UART_PARITY_DISABLE;
    config.stop_bits = UART_STOP_BITS_2;
    config.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    config.source_clk = UART_SCLK_DEFAULT;
    ESP_ERROR_CHECK(uart_param_config(Uart, &config));
    ESP_ERROR_CHECK(uart_set_pin(Uart, UART_PIN_NO_CHANGE, Receive, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    ESP_ERROR_CHECK(uart_set_line_inverse(Uart, UART_SIGNAL_RXD_INV));
    gpio_set_pull_mode(Receive, GPIO_PULLDOWN_ONLY);
    // Room for long frames (Stream) arriving while the loop serves the network.
    ESP_ERROR_CHECK(uart_driver_install(Uart, 4096, 0, 0, nullptr, 0));
    ESP_ERROR_CHECK(uart_set_rx_timeout(Uart, 2));
    ESP_ERROR_CHECK(uart_set_rx_full_threshold(Uart, RxFullThreshold));
    speedMask = 1;
    for (unsigned i = 1; i < SpeedCount; ++i) {
        uint32_t actual = 0;
        if (uart_set_baudrate(Uart, Speeds[i]) == ESP_OK && uart_get_baudrate(Uart, &actual) == ESP_OK &&
            actual >= Speeds[i] - Speeds[i] / 100 && actual <= Speeds[i] + Speeds[i] / 100) speedMask |= 1u << i;
    }
    ESP_ERROR_CHECK(uart_set_baudrate(Uart, Baud));
}

class Controller {
public:
    Controller() { trustedScpiHosts_.load(); }
    [[noreturn]] void standalone() {
        if (!network_.initialize()) sleep();
        const bool wifi = network_.mode(Mode::AccessPoint, milliseconds());
        const bool ble = bluetooth_.enable(true, network_.name(), network_.passkey());
        if (!wifi && !ble) sleep();
        std::printf("Wireless SWD recovery mode\nAP: %s  Wi-Fi password: %s\nBLE PIN: %06lu\n",
                    network_.name(), network_.apPassword(), (unsigned long)network_.passkey());
        std::fflush(stdout);
        probe();
        bluetooth_.shutdown();
        network_.shutdown();
        sleep();
    }
    [[noreturn]] void run(Mode resume, bool developmentBoot) {
        remote_.initialize();
        const auto boot = milliseconds();
        uint32_t reconnectAt = boot;
        uint32_t lastInputAt = boot;
        uint32_t bridgeActivity = bridge_.activity();
        SleepTimer sleepTimer(boot);
        bool initialized = resume != Mode::Off || developmentBoot;
        bool linked = false;
        if (initialized) {
            if (!network_.initialize()) sleep();
            network_.mode(resume == Mode::Off ? network_.startupMode() : resume, boot);
        }
        for (;;) {
            Watchdog::feed();
            uint8_t input[512];
            int count = uart_read_bytes(Uart, input, 1, 1);
            if (count == 1) {
                const int available = uart_read_bytes(Uart, input + 1, sizeof input - 1, 0);
                if (available > 0) count += available;
            }
            auto now = milliseconds();
            if (count > 0) lastInputAt = now;
            if (portal_.updating()) buzzer_.stop();
            else buzzer_.poll(now);
            if (initialized) {
                if (network_.developmentAllowed() && now - developmentStatusAt_ >= DevelopmentAccessMs)
                    network_.clearDevelopmentAccess();
                const auto activity = bridge_.activity();
                if (activity != bridgeActivity) {
                    bridgeActivity = activity;
                    sleepTimer.activity(now);
                }
                if (network_.developmentEnabled()) sleepTimer.stayAwake(now);
                else sleepTimer.poll(now, network_.idle(), network_.apHasClients() || bluetooth_.connected() ||
                                     portal_.hasClients() || portal_.updating() || files_.active() || bridge_.session() || buzzer_.playing() ||
                                     (linked && network_.mode() == Mode::Station && remote_.enabled()));
                if (!sleepTimer.pending() && reply_.data[0] == uint8_t(Result::Sleeping)) haveReply_ = false;
            }
            // The agreed speed with no valid frame for a while: back to Baud, where the instrument
            // returns after a failed transfer.
            if (speed_ && now - lastFrame_ >= SpeedRevertMs) setSpeed(0, now);
            bool sleepConfirmed = false;
            for (int i = 0; i < count; ++i) {
                Frame frame;
                const auto kind = wire_.feed(input[i], frame, long_);
                if (kind == Receiver::Kind::None) continue;
                lastFrame_ = now;
                if (kind == Receiver::Kind::Long) {
                    if (linked) stream(sleepTimer);
                    continue;
                }
                if (frame.command == Command::FetchReply) {
                    if (frame.size) continue;
                    if (!haveReply_ || frame.sequence != reply_.sequence) { // Not held: the request never came.
                        if (linked) sendReply({frame.sequence, Command::FetchReply, 1, {uint8_t(Result::Invalid)}});
                        continue;
                    }
                    sendReply(reply_);
                    repeatedFetch(frame.sequence, now);
                    if (reply_.command == Command::Link && switchTo_ < SpeedCount) { // After its Ok has gone out.
                        uart_wait_tx_done(Uart, pdMS_TO_TICKS(10) + 1);
                        setSpeed(switchTo_, now);
                        switchTo_ = SpeedCount;
                    }
                    if (reply_.command == Command::ReleaseLink && reply_.data[0] == uint8_t(Result::Ok)) {
                        uart_wait_tx_done(Uart, pdMS_TO_TICKS(60) + 1);
                        gpio_reset_pin(Transmit);
                        network_.clearDevelopmentAccess();
                        bridge_.close();
                        buzzer_.stop();
                        linked = haveReply_ = false;
                        reconnectAt = now;
                        if (speed_) setSpeed(0, now); // The instrument comes back at Baud.
                    }
                    if (sleepTimer.pending() && reply_.data[0] == uint8_t(Result::Sleeping)) {
                        sleepConfirmed = true;
                        break;
                    }
                    continue;
                }
                if (frame.command == Command::Hello && (frame.size != 4 || std::memcmp(frame.data, "OSC1", 4))) continue;
                if (!linked) {
                    if (frame.command == Command::Buzzer || frame.command == Command::BuzzerHold) continue;
                    if ((!initialized || developmentBoot) && frame.command != Command::Hello) continue;
                    const bool fresh = !initialized;
                    if ((!initialized && !network_.initialize()) ||
                        uart_set_pin(Uart, Transmit, Receive, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK)
                        sleep();
                    linked = initialized = true;
                    if (fresh) restore(now);
                    sleepTimer.activity(now);
                }
                if (frame.command == Command::EnterSwd) {
                    if (!sleepTimer.pending() && !portal_.updating() && !frame.size && haveReply_ && reply_.command == Command::PrepareSwd &&
                        frame.sequence == uint8_t(reply_.sequence + 1u) && prepared_ && int32_t(now - prepared_) < 0) {
                        switchToProbe(false);
                        linked = false;
                        reconnectAt = now = milliseconds();
                        sleepTimer.activity(now);
                        break;
                    }
                    continue;
                }
                if (!haveReply_ || reply_.sequence != frame.sequence || reply_.command != frame.command) {
                    reply_ = {frame.sequence, frame.command, 1, {uint8_t(Result::Ok)}};
                    const bool user = frame.command == Command::Status ? (frame.size == 1 && (frame.data[0] & UserActivity))
                                                                      : frame.command != Command::Exchange &&
                                                                        frame.command != Command::DeviceInfo &&
                                                                        frame.command != Command::Pairing &&
                                                                        frame.command != Command::Awake &&
                                                                        frame.command != Command::ModuleVersion;
                    if (frame.command == Command::Sleep && !frame.size && !network_.developmentEnabled()) sleepTimer.request(now);
                    else if (user) sleepTimer.activity(now);
                    if (sleepTimer.pending()) reply_.data[0] = uint8_t(Result::Sleeping);
                    else handle(frame, now);
                    haveReply_ = true;
                }
            }
            if (!initialized) {
                if (uint32_t(now - boot) >= 2500) break;
                continue;
            }
            if (!linked && now - reconnectAt >= ReconnectGraceMs && !network_.developmentEnabled() && !portal_.updating()) break;
            // Give the instrument time to fetch the sleep status. A continuous capture can defer
            // replies indefinitely, so the ESP still sleeps when the grace period expires.
            if (sleepConfirmed || sleepTimer.due(now)) break;
            const auto swdReady = [&] {
                // A connected instrument may hold SWCLK as a UART output while waiting for a trigger.
                return network_.developmentEnabled() && !linked && now - reconnectAt >= WebSwdQuietMs &&
                       now - lastInputAt >= WebSwdQuietMs && !portal_.updating() && !files_.active();
            };
            PortalRequest change;
            if (network_.receive(change)) {
                if (change.action == PortalRequest::Action::StartSwd) {
                    if (swdReady()) {
                        portal_.swdResult(switchToProbe(true));
                        reconnectAt = now = milliseconds();
                    }
                } else apply(change, now);
                sleepTimer.activity(now);
            }
            network_.poll(now);
            serviceStartup(now);
            if (serviceWifiSetup(now)) sleepTimer.activity(now);
            const auto ip = network_.ipv4();
            remote_.poll(linked && remote_.enabled() && network_.mode() == Mode::Station &&
                         ip && !portal_.updating() && Network::utc());
            sampleSignal(now);
            portal_.poll(ip != 0, swdReady());
            bluetooth_.poll(now);
        }
        buzzer_.stop();
        remote_.poll(false);
        uart_wait_tx_done(Uart, pdMS_TO_TICKS(60) + 1);
        portal_.stop(); bluetooth_.shutdown(); network_.shutdown();
        uart_driver_delete(Uart);
        sleep();
    }

private:
    bool switchToProbe(bool checkReadoutProtection) {
        buzzer_.stop();
        uart_wait_tx_done(Uart, pdMS_TO_TICKS(10) + 1);
        uart_driver_delete(Uart);
        gpio_reset_pin(Transmit);
        gpio_reset_pin(Receive);
        network_.clearDevelopmentAccess();
        vTaskDelay(pdMS_TO_TICKS(25) + 1); // Let the STM32 finish handing off its pins.
        const bool started = probe(checkReadoutProtection);
        startUart();
        wire_.reset();
        speed_ = fetches_ = 0;
        switchTo_ = SpeedCount;
        haveReply_ = false;
        prepared_ = 0;
        return started;
    }

    bool probe(bool checkReadoutProtection = false) {
        {
            SwdService service(bridge_, milliseconds());
            if (checkReadoutProtection && !service.readoutUnprotected()) return false;
            const uint32_t timeout = (network_.idle() ? network_.idle() : 5u) * 60000u;
            remote_.poll(false);
            portal_.stop();
            bluetooth_.disconnect();
            network_.useDebugPort(true);
            bridge_.close();
            for (;;) {
                Watchdog::feed();
                const auto now = milliseconds();
                network_.poll(now);
                bluetooth_.poll(now);
                if (!service.poll(now, timeout)) break;
                vTaskDelay(1);
            }
        }
        bluetooth_.disconnect();
        network_.useDebugPort(false);
        bridge_.close();
        return true;
    }

    // About once a second, and at once when a link the reading belongs to comes or goes.
    SignalSnapshot::Reading sampleSignal(uint32_t now) {
        const auto mode = network_.mode();
        const bool ble = bluetooth_.enabled();
        const auto context = SignalSnapshot::context(mode, network_.ipv4(), network_.apHasClients(), ble, bluetooth_.connected());
        const bool sampleWifi = signal_.takeSample(now, context);
        auto reading = signal_.load();
        const auto rssi = bluetooth_.rssi();
        if (sampleWifi) reading = {network_.signalLevels(), mode, ble};
        else if (rssi == reading.levels.ble) return reading;
        reading.levels.ble = rssi;
        signal_.store(reading);
        return reading;
    }
    void status(uint8_t requestFlags) {
        reply_.data[1] = uint8_t(network_.mode());
        if (requestFlags & IncludeBuzzer)
            reply_.data[1] |= BuzzerAvailable | (buzzer_.playing() ? BuzzerPlaying : 0);
        if (requestFlags & IncludeBuzzerHold) reply_.data[1] |= BuzzerHoldAvailable;
        reply_.data[2] = network_.flags() | Flag::WifiSettings | (files_.active() ? Flag::FileRequest : 0) |
                         (bluetooth_.enabled() ? Flag::Ble : 0);
        reply_.data[3] = network_.idle();
        reply_.data[4] = network_.count();
        if ((requestFlags & IncludeScpiSession) && bridge_.session()) reply_.data[4] |= ScpiSession;
        if ((requestFlags & IncludeDevelopment) && network_.developmentAllowed()) {
            reply_.data[4] |= DevelopmentAvailable;
            if (network_.developmentEnabled()) reply_.data[4] |= DevelopmentEnabled;
        }
        put32(reply_.data + 5, network_.ipv4());
        put32(reply_.data + 9, network_.passkey());
        if (network_.mode() == Mode::AccessPoint)
            std::strncpy(reinterpret_cast<char *>(reply_.data + LegacyApPasswordOffset), network_.apPassword(),
                         LegacyApPasswordBytes);
        const char *network = network_.mode() == Mode::Station ? network_.ssid() : network_.name();
        unsigned offset = NetworkNameOffset;
        if (requestFlags & IncludeWifiSettings) {
            reply_.data[offset++] = network_.wifiPower();
            if (network_.mode() == Mode::AccessPoint) {
                const auto size = std::strlen(network_.apPassword());
                reply_.data[offset++] = size;
                std::memcpy(reply_.data + offset, network_.apPassword(), size);
                offset += size;
            }
        }
        if (requestFlags & IncludeSignalLevels) writeStatusSignals(reply_, offset, sampleSignal(milliseconds()).levels);
        const auto size = std::strlen(network);
        std::memcpy(reply_.data + offset, network, size);
        reply_.size = offset + size;
    }
    // The instrument's output in a long frame: answered like any request (its reply cached by sequence).
    void stream(SleepTimer &sleepTimer) {
        if (haveReply_ && reply_.sequence == long_.sequence && reply_.command == long_.command) return;
        reply_ = {long_.sequence, long_.command, 1, {uint8_t(Result::Ok)}};
        if (sleepTimer.pending()) reply_.data[0] = uint8_t(Result::Sleeping);
        else if (long_.command == Command::Stream) bridge_.stream(long_, reply_);
        else reply_.data[0] = uint8_t(Result::Invalid);
        haveReply_ = true;
    }
    void sendReply(const Frame &frame) {
        uint8_t encoded[Wire::Bytes];
        const size_t size = Wire::encode(frame, encoded);
        // A FIFO interrupt can deliver the grant while the instrument is still turning its DMA
        // around from transmit to receive. Give its receive timer time to start at the faster rates.
        if (speed_) esp_rom_delay_us(50);
        uart_write_bytes(Uart, encoded, size);
    }
    // Baud when the agreed speed cannot be set.
    void setSpeed(unsigned index, uint32_t now) {
        if (uart_set_baudrate(Uart, Speeds[index]) != ESP_OK) index = 0;
        if (!index) uart_set_baudrate(Uart, Baud);
        speed_ = index;
        lastFrame_ = now;
        fetches_ = 0;
    }
    // The same reply asked for again and again at an agreed speed (not one backlog read at once):
    // it does not reach the instrument, which looks for it at Baud too.
    void repeatedFetch(uint8_t sequence, uint32_t now) {
        if (sequence != fetched_) { fetched_ = sequence; fetches_ = 0; fetchAt_ = now; return; }
        if (!speed_ || now - fetchAt_ < FetchSpacingMs) return;
        fetchAt_ = now;
        if (++fetches_ >= RepeatedFetches) {
            uart_wait_tx_done(Uart, pdMS_TO_TICKS(10) + 1);
            setSpeed(0, now);
        }
    }
    void apply(const PortalRequest &request, uint32_t now) {
        switch (request.action) {
        case PortalRequest::Action::Join:
            if (network_.join(request.ssid, request.password, now)) wifiChosen(Mode::Station, now);
            break;
        case PortalRequest::Action::Mode:
            if (network_.mode(Mode(request.mode), now)) wifiChosen(Mode(request.mode), now);
            break;
        case PortalRequest::Action::Services:
            if (request.ble != UINT8_MAX && bluetooth_.enable(request.ble, network_.name(), network_.passkey()))
                network_.saveBlePreference(request.ble);
            if (request.tcp != UINT8_MAX) network_.setTcp(request.tcp);
            if (request.idle != UINT8_MAX) network_.setIdle(request.idle);
            break;
        case PortalRequest::Action::Time: Network::setUtc(request.epoch); break;
        case PortalRequest::Action::WifiPower: network_.setWifiPower(request.power); break;
        case PortalRequest::Action::ApPassword: network_.setApPassword(request.password, now); break;
        case PortalRequest::Action::Development: network_.setDevelopment(request.mode, now); break;
        case PortalRequest::Action::StartSwd: break; // Handled in the main loop with the GPIO link state.
        }
    }
    void handle(const Frame &r, uint32_t now) {
        bool ok = true;
        switch (r.command) {
        case Command::Hello:
            bridge_.close();
            buzzer_.stop();
            network_.clearDevelopmentAccess();
            status(0);
            break;
        case Command::Status: {
            const uint8_t flags = r.size == 1 ? r.data[0] : 0;
            if (flags & IncludeDevelopment) {
                network_.confirmDevelopmentAccess(bool(flags & ReadoutUnprotected));
                developmentStatusAt_ = now;
            }
            status(flags);
            break;
        }
        case Command::DevelopmentMode:
            ok = !portal_.updating() && r.size == 1 && r.data[0] < 2 && network_.setDevelopment(r.data[0], now);
            break;
        case Command::Sleep:
            if (!r.size && network_.developmentEnabled()) {
                reply_.data[0] = uint8_t(Result::DevelopmentActive);
                return;
            }
            ok = false;
            break;
        case Command::ReleaseLink:
            ok = !r.size && network_.developmentEnabled();
            break;
        case Command::Mode:
            if (portal_.updating()) { ok = false; break; }
            if (r.size == 1 && r.data[0] == uint8_t(Mode::Station) && !*network_.ssid()) {
                reply_.data[0] = uint8_t(Result::NoSavedNetwork);
                return;
            }
            ok = r.size == 1 && network_.mode(Mode(r.data[0]), now);
            if (ok) wifiChosen(Mode(r.data[0]), now);
            break;
        case Command::Scan: ok = r.size == 0 && network_.scan(); break;
        case Command::Network: {
            const auto *ap = r.size == 1 ? network_.network(r.data[0]) : nullptr;
            if (!ap) { ok = false; break; }
            const auto bytes = strnlen(reinterpret_cast<const char *>(ap->ssid), SsidBytes);
            reply_.data[1] = r.data[0];
            reply_.data[2] = ap->authmode != WIFI_AUTH_OPEN;
            reply_.data[3] = uint8_t(ap->rssi);
            std::memcpy(reply_.data + 4, ap->ssid, bytes);
            reply_.size = 4 + bytes;
            break;
        }
        case Command::Join: {
            const unsigned bytes = r.size ? r.data[0] : 0;
            if (!bytes || bytes > SsidBytes || bytes + 1 > r.size || r.size - bytes - 1 > PasswordBytes ||
                std::memchr(r.data + 1, 0, r.size - 1)) { ok = false; break; }
            char ssid[SsidBytes + 1]{}, password[PasswordBytes + 1]{};
            std::memcpy(ssid, r.data + 1, bytes);
            std::memcpy(password, r.data + 1 + bytes, r.size - bytes - 1);
            ok = !portal_.updating() && network_.join(ssid, password, now);
            if (ok) wifiChosen(Mode::Station, now);
            break;
        }
        case Command::Bluetooth:
            // Only turning Bluetooth on from the instrument authorizes replacing a bond.
            ok = r.size == 1 && r.data[0] < 2 && bluetooth_.enable(r.data[0], network_.name(), network_.passkey(), true);
            if (ok) network_.saveBlePreference(r.data[0]);
            break;
        case Command::DeviceInfo: {
            DeviceInfo info;
            ok = DeviceInfo::decode(r.data, r.size, info);
            if (ok) bluetooth_.deviceInfo(info);
            break;
        }
        case Command::Pairing: // The instrument shows the PIN while a central waits for it.
            ok = r.size == 0;
            if (ok) { reply_.data[1] = bluetooth_.pairing() ? 1 : 0; reply_.size = 2; }
            break;
        case Command::ModuleVersion: { // For the instrument's Wireless Module menu.
            constexpr char version[] = OPENOSC_MODULE_VERSION;
            const size_t size = std::min(sizeof version - 1, sizeof reply_.data - 1);
            ok = r.size == 0;
            if (ok) { std::memcpy(reply_.data + 1, version, size); reply_.size = uint8_t(1 + size); }
            break;
        }
        case Command::Awake: // The instrument's setting, after each wake.
            ok = r.size == 1 && awakeValid(r.data[0]);
            if (ok) network_.awakeMinutes(r.data[0]);
            break;
        case Command::Known: { // The saved networks, one a request, for the instrument's menu.
            const auto &known = network_.known();
            ok = r.size == 1;
            if (!ok) break;
            reply_.data[1] = known.count;
            reply_.size = 2;
            if (r.data[0] < known.count) {
                const auto &entry = known.entries[r.data[0]];
                const size_t size = strnlen(entry.ssid, SsidBytes);
                reply_.data[2] = r.data[0];
                reply_.data[3] = network_.mode() == Mode::Station && !std::strcmp(entry.ssid, network_.ssid());
                std::memcpy(reply_.data + 4, entry.ssid, size);
                reply_.size = uint8_t(4 + size);
            }
            break;
        }
        case Command::JoinKnown: { // A saved network, with its saved password.
            ok = r.size && r.size <= SsidBytes && !std::memchr(r.data, 0, r.size);
            if (!ok) break;
            char ssid[SsidBytes + 1]{};
            std::memcpy(ssid, r.data, r.size);
            const int at = network_.known().find(ssid);
            if (at < 0 || portal_.updating()) { ok = false; break; }
            KnownNetworks::Entry entry = network_.known().entries[at]; // join() reorders the list.
            ok = network_.join(entry.ssid, entry.password, now);
            std::memset(entry.password, 0, sizeof entry.password);
            if (ok) wifiChosen(Mode::Station, now);
            break;
        }
        case Command::Forget: // From the instrument's menu: Bluetooth takes over at once when it was chosen.
            ok = r.size == 0 && !portal_.updating() && forgetNetwork(nullptr, now);
            if (ok && network_.mode() == Mode::Off && network_.preference().ble) enableBluetooth();
            break;
        case Command::Tcp: ok = r.size == 1 && r.data[0] < 2 && network_.setTcp(r.data[0]); break;
        case Command::Idle: ok = r.size == 1 && network_.setIdle(r.data[0]); break;
        case Command::WifiPower: ok = r.size == 1 && network_.setWifiPower(r.data[0]); break;
        case Command::Buzzer: ok = !portal_.updating() && buzzer_.play(r.data, r.size, now); break;
        case Command::BuzzerHold: ok = !portal_.updating() && buzzer_.hold(r.data, r.size, now); break;
        case Command::Clock:
            put32(reply_.data + 1, Network::utc()); reply_.size = 5; break;
        case Command::FileExchange: files_.exchange(r, reply_); break;
        case Command::Exchange: bridge_.exchange(r, reply_); break;
        case Command::Link: // The speed takes effect once this reply is fetched.
            ok = r.size == 2 && r.data[0] == LinkVersion && r.data[1] < SpeedCount && (speedMask & (1u << r.data[1]));
            if (ok) { reply_.data[1] = LinkVersion; reply_.data[2] = r.data[1]; reply_.size = 3; switchTo_ = r.data[1]; }
            break;
        case Command::PrepareSwd:
            ok = !portal_.updating() && r.size == 0 && (network_.ipv4() || bluetooth_.enabled());
            if (ok) prepared_ = now + 5000;
            break;
        default: ok = false; break;
        }
        if (!ok) reply_.data[0] = uint8_t(Result::Failed);
    }
    // The instrument woke the module: the Wi-Fi mode and Bluetooth state chosen last come back (Startup).
    void restore(uint32_t now) {
        const auto saved = network_.preference();
        act(startup_.begin(saved.wifi, saved.ble, network_.hasKnown()), now);
    }
    void act(Startup::Action action, uint32_t now) {
        using Action = Startup::Action;
        switch (action) {
        case Action::None: break;
        case Action::Scan:
            if (!network_.scan()) act(startup_.scanned(false, false, false, now), now);
            break;
        case Action::JoinSaved:
            if (!network_.mode(Mode::Station, now)) act(startup_.wifiFailed(), now);
            break;
        case Action::StartAccessPoint:
            if (!network_.mode(Mode::AccessPoint, now)) act(startup_.wifiFailed(), now);
            break;
        case Action::WifiOffBluetoothOn:
            network_.mode(Mode::Off, now); // Not saved: the next wake looks for the saved networks again.
            enableBluetooth();
            break;
        case Action::BluetoothOn: enableBluetooth(); break;
        }
    }
    void serviceStartup(uint32_t now) {
        if (!startup_.pending()) return;
        if (startup_.scanning()) {
            if (!network_.scanning())
                act(startup_.scanned(true, network_.selectKnown(), network_.scanListFull(), now), now);
            return;
        }
        act(startup_.poll(network_.mode() == Mode::Station, network_.ipv4() != 0, now), now);
    }
    // A Wi-Fi mode the user chose (instrument menu, web admin or Bluetooth setup).
    void wifiChosen(Mode mode, uint32_t) {
        startup_.userChose();
        network_.saveWifiPreference(mode);
        if (mode == Mode::Off && network_.preference().ble) enableBluetooth();
    }
    void enableBluetooth() { bluetooth_.enable(true, network_.name(), network_.passkey()); }
    // Forgets the network in use (no name) or a saved one. Wi-Fi is off when it was the one in use: other
    // saved networks stay for the next wake; with none left, Wi-Fi is off for good.
    bool forgetNetwork(const char *ssid, uint32_t now) {
        const bool wasStation = network_.mode() == Mode::Station;
        if (!network_.forget(ssid, now)) return false;
        if (wasStation && network_.mode() != Mode::Station) {
            wifiJoinPending_ = false;
            if (!network_.hasKnown()) wifiChosen(Mode::Off, now);
            else startup_.userChose();
        }
        return true;
    }

    // Wi-Fi setup over Bluetooth (docs/ble-wifi-setup.md). True when a request arrived (user activity).
    bool serviceWifiSetup(uint32_t now) {
        Bluetooth::WifiRequest request;
        const bool received = bluetooth_.takeWifiRequest(request);
        if (received) {
            using Kind = Bluetooth::WifiRequest::Kind;
            switch (request.kind) {
            case Kind::Scan:
                if (wifiScanPending_ || wifiScanSending_ >= 0) break;
                if (!startup_.scanning() && network_.scan()) wifiScanPending_ = true;
                else sendWifiError(startup_.scanning() || network_.joining() ? wifisetup::ErrorBusy : wifisetup::ErrorScanFailed);
                break;
            case Kind::Join:
                if (!portal_.updating() && network_.join(request.ssid, request.password, now)) {
                    wifiChosen(Mode::Station, now);
                    wifiJoinPending_ = true;
                    wifiJoinUntil_ = now + BleJoinWaitMs;
                    sendWifiStatus();
                } else sendWifiError(wifisetup::ErrorJoinFailed);
                break;
            case Kind::Status: sendWifiStatus(); break;
            case Kind::Saved: wifiSavedSending_ = 0; break;
            case Kind::Forget:
                if (forgetNetwork(request.ssid, now)) sendWifiStatus();
                else sendWifiError(wifisetup::ErrorForgetFailed);
                break;
            case Kind::None: break;
            }
            std::memset(request.password, 0, sizeof request.password);
        }
        if (wifiScanPending_ && !network_.scanning()) {
            wifiScanPending_ = false;
            wifiScanSending_ = 0;
        }
        // One notification a pass, sent again when the host has no buffer free.
        uint8_t event[wifisetup::EventBytes];
        if (!bluetooth_.wifiSubscribed()) wifiScanSending_ = wifiSavedSending_ = -1;
        else if (wifiScanSending_ >= 0) {
            const unsigned count = network_.count();
            if (unsigned(wifiScanSending_) < count) {
                const auto *ap = network_.network(wifiScanSending_);
                const size_t size = wifisetup::network(event, uint8_t(wifiScanSending_), ap->rssi, ap->authmode != WIFI_AUTH_OPEN,
                                                       reinterpret_cast<const char *>(ap->ssid));
                if (bluetooth_.notifyWifi(event, size)) ++wifiScanSending_;
            } else {
                event[0] = wifisetup::EventScanDone; event[1] = uint8_t(count);
                if (bluetooth_.notifyWifi(event, 2)) wifiScanSending_ = -1;
            }
        } else if (wifiSavedSending_ >= 0) {
            const auto &known = network_.known();
            if (unsigned(wifiSavedSending_) < known.count) {
                const char *name = known.entries[wifiSavedSending_].ssid;
                const size_t size = wifisetup::saved(event, uint8_t(wifiSavedSending_), !std::strcmp(name, network_.ssid()), name);
                if (bluetooth_.notifyWifi(event, size)) ++wifiSavedSending_;
            } else {
                event[0] = wifisetup::EventSavedDone; event[1] = known.count;
                if (bluetooth_.notifyWifi(event, 2)) wifiSavedSending_ = -1;
            }
        }
        if (wifiJoinPending_ && (network_.ipv4() || int32_t(now - wifiJoinUntil_) >= 0)) {
            wifiJoinPending_ = false;
            sendWifiStatus();
        }
        return received;
    }
    void sendWifiStatus() {
        const auto mode = network_.mode();
        const uint32_t ip = network_.ipv4();
        uint8_t event[wifisetup::EventBytes];
        const size_t size = wifisetup::status(event, mode, wifisetup::state(mode, ip != 0, network_.joining() || wifiJoinPending_),
                                              ip, network_.ssid());
        bluetooth_.notifyWifi(event, size);
    }
    void sendWifiError(uint8_t code) {
        const uint8_t event[] = {wifisetup::EventError, code};
        bluetooth_.notifyWifi(event, sizeof event);
    }
    Startup startup_;
    uint32_t wifiJoinUntil_ = 0;
    int wifiScanSending_ = -1, wifiSavedSending_ = -1;
    bool wifiScanPending_ = false, wifiJoinPending_ = false;

    Bridge bridge_;
    ScpiTrustedHosts trustedScpiHosts_;
    Network network_{bridge_, trustedScpiHosts_};
    RemoteScpi remote_{bridge_};
    FileMailbox files_;
    Buzzer buzzer_;
    SignalSnapshot signal_;
    Portal portal_{network_, files_, remote_, signal_, trustedScpiHosts_};
    Bluetooth bluetooth_{bridge_};
    Receiver wire_;
    LongFrame long_{};
    Frame reply_{};
    unsigned speed_ = 0, switchTo_ = SpeedCount, fetches_ = 0; // Speeds[] indices (SpeedCount: none); repeated fetches.
    uint32_t lastFrame_ = 0, fetchAt_ = 0;
    uint8_t fetched_ = 0;
    bool haveReply_ = false;
    uint32_t prepared_ = 0, developmentStatusAt_ = 0;
};
}
}

extern "C" void app_main() {
    using namespace openosc::companion;
    Watchdog watchdog;
    if (!watchdog.registered() || nvs_flash_init() != ESP_OK || !ota::validApplication()) {
        ota::selectRecovery();
        esp_restart();
    }
    const auto wake = esp_sleep_get_wakeup_cause();
    const bool instrumentWake = Wake.caused(wake);
    Wake.release();
    const bool standalone = wake == ESP_SLEEP_WAKEUP_UNDEFINED && recoveryRequested();
    const auto resume = ota::loadWebNetwork();
    if (resume.mode != Mode::Off) ota::clearWebNetwork();
    // A timer wake on a held-high SWCLK leaves the radio off until a power-up or an instrument wake.
    const bool developmentBoot = (wake == ESP_SLEEP_WAKEUP_UNDEFINED || instrumentWake) && savedDevelopment();
    if (!standalone && !developmentBoot && resume.mode == Mode::Off && !instrumentWake) sleep();
    static Controller controller;
    if (standalone) controller.standalone();
    startUart();
    controller.run(resume.mode, developmentBoot);
}
