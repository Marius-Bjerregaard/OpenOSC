#include "openosc/companion/link.hpp"
#include "openosc/i18n/utf8.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/companion/wifi_power.hpp"
#include "openosc/companion/wireless_glyph.hpp"
#include "openosc/ui/editors/text_keyboard.hpp"
#if defined(__arm__)
#include "openosc/application/fork_build.hpp"
#include "openosc/platform/input.hpp"
#include "openosc/ui/components/qr_code.hpp"
#include "openosc/application/controller.hpp"
#include "openosc/companion/file_storage.hpp"
#include "openosc/platform/board.hpp"
#include "openosc/usb/instrument_usb.hpp"
#include <algorithm>
#include <cstdio>
#include <iterator>
#include <new>

namespace openosc {
namespace {
using companion::Command;
using companion::Flag;
using companion::Link;
using companion::Mode;
using ui::PropertyKind;

constexpr Mode WifiModes[] = {Mode::Off, Mode::AccessPoint, Mode::Station};

void signalValue(int8_t dbm, char *out, size_t size) {
    const auto quality = companion::signalQuality(dbm);
    if (quality == companion::SignalQuality::Unavailable) {
        i18n::copy(out, size, TextId::NotAvailable);
        return;
    }
    using T = TextId;
    static constexpr T names[] = {T::Count, T::CompanionSignalGood, T::CompanionSignalFair, T::CompanionSignalWeak};
    i18n::format<T::CompanionSignalValue>(out, size, i18n::Integer(dbm), tr(names[unsigned(quality)]));
}

class CompanionRows final : public ui::PropertyList {
public:
    // Phone is the fork's QR page: not a list of rows.
    enum class Page { Main, Scan, Password, Phone };
    // Phone, Forget, Update and Awake are the fork's.
    enum Row { Power, Phone, WirelessSwd, Wifi, TxPower, WifiSignal, Networks, Forget, Tcp, Ble, BleSignal, Update, Idle, Awake,
               Sync, Zone, Utc, Local,
               Network, Address, ApPassword, Pin, Firmware, Development, MainCount }; // Firmware: the fork's.

    const char *title() const override {
        return page == Page::Main ? tr(TextId::MsgWirelessModule) : page == Page::Scan ? tr(TextId::MsgWiFiNetworks) : tr(TextId::MsgWiFiPassword);
    }
    const char *notice() const override {
        if (page == Page::Scan) return link().scanning() ? tr(TextId::MsgScanning) : tr(TextId::MsgSelectANetwork);
        if (link().notice()) return link().notice();
        return link().state() == Link::State::On ? nullptr : tr(TextId::MsgDisconnectSwdDebuggerBeforeEnabling);
    }
    unsigned count() const override {
        if (page == Page::Main) return unsigned(MainCount) - (showDevelopment_ ? 0U : 2U);
        return page == Page::Scan ? scanRows() : 0U; // The password: the keyboard (ApplicationView::keyboard).
    }
    Row mainRow(unsigned index) const {
        return Row(index + unsigned(!showDevelopment_ && index >= WirelessSwd));
    }
    unsigned mainIndex(Row row) const {
        return unsigned(row) - unsigned(!showDevelopment_ && row > WirelessSwd);
    }
    // A row of the scan page (1 on): the saved networks first, in the module's order (most recent first),
    // with their scan entry when in range; then the other networks found, in scan order (fork).
    struct ScanRow { const Link::KnownNetwork *saved = nullptr; const Link::Network *network = nullptr; unsigned index = 0; };
    ScanRow scanRow(unsigned row) const {
        ScanRow found;
        if (!row) return found;
        unsigned at = row - 1;
        if (at < link().knownCount()) {
            found.saved = link().knownNetwork(at);
            for (unsigned i = 0; found.saved && i < link().networkCount(); ++i)
                if (const auto *n = link().network(i); n && !std::strcmp(n->ssid, found.saved->ssid)) {
                    found.network = n;
                    found.index = i;
                    break;
                }
            return found;
        }
        at -= link().knownCount();
        for (unsigned i = 0; i < link().networkCount(); ++i) {
            const auto *n = link().network(i);
            if (!n || link().isKnown(n->ssid) || at--) continue;
            found.network = n;
            found.index = i;
            break;
        }
        return found;
    }
    unsigned scanRows() const {
        unsigned others = 0;
        for (unsigned i = 0; i < link().networkCount(); ++i)
            if (const auto *n = link().network(i); n && !link().isKnown(n->ssid)) ++others;
        return 1 + link().knownCount() + others;
    }
    PropertyKind kind(unsigned row) const override {
        if (page == Page::Scan) return PropertyKind::Action;
        const auto item = mainRow(row);
        if (item == Power) return PropertyKind::Action;
        if (link().state() != Link::State::On && item != Utc && item != Zone && item != Local && item != Awake) return PropertyKind::Info;
        if (item == Phone) return PropertyKind::Action;
        switch (item) {
        case Wifi: case Idle: case Zone: case Awake: return PropertyKind::Choice;
        case TxPower: return link().status().wifiPower ? PropertyKind::Choice : PropertyKind::Info;
        case Development: return link().status().developmentAvailable ? PropertyKind::Toggle : PropertyKind::Info;
        case Tcp: case Ble: case Update: return PropertyKind::Toggle;
        case WirelessSwd: case Networks: case Forget: case Sync: return PropertyKind::Action;
        default: return PropertyKind::Info;
        }
    }
    TextId nameId(unsigned row) const override {
        using T = TextId;
        static constexpr T names[] = {T::CompanionPower, T::ForkConnectPhone, T::CompanionWirelessSwd, T::CompanionWifiMode, T::CompanionTxPower,
            T::CompanionWifiSignal, T::CompanionFindNetworks, T::ForkForgetNetwork, T::CompanionWifiScpi,
            T::CompanionBluetooth, T::CompanionBleSignal, T::ForkWirelessUpdate, T::CompanionSleepIdle, T::ForkWifiAwake,
            T::CompanionSyncTime, T::CompanionTimeZone,
            T::CompanionUtc, T::CompanionLocalTime, T::CompanionNetwork, T::CompanionAddress, T::CompanionApPassword, T::CompanionBlePin, T::ForkModuleFirmware, T::CompanionDevelopment};
        if (page == Page::Main) {
            if (row >= count()) return T::Count;
            const auto item = mainRow(row);
            return item == WifiSignal && link().status().mode == Mode::AccessPoint ? T::CompanionApSignal : names[item];
        }
        return page == Page::Scan && !row ? T::MsgScanAgain : T::Count; // A network's own name: name().
    }
    void name(unsigned row, char *out, size_t size) const override {
        const auto found = page == Page::Scan ? scanRow(row) : ScanRow{};
        if (found.saved) utf8::copy(out, size, found.saved->ssid);
        else if (found.network) utf8::copy(out, size, found.network->ssid);
        else PropertyList::name(row, out, size);
    }
    void value(unsigned row, char *out, size_t size) const override {
        if (size) out[0] = '\0';
        if (page == Page::Scan) {
            const auto found = scanRow(row);
            const auto &status = link().status();
            if (found.saved && found.saved->inUse && status.mode == Mode::Station && status.ip &&
                !std::strcmp(status.ssid, found.saved->ssid))
                i18n::copy(out, size, TextId::ForkInUse);
            else if (found.network)
                i18n::format<TextId::CompanionNetworkSignal>(out, size,
                    tr(found.saved ? TextId::ForkSaved : found.network->secure ? TextId::CompanionSecured : TextId::CompanionOpen),
                    i18n::Integer(found.network->signal));
            else if (found.saved) i18n::copy(out, size, TextId::ForkSaved); // Saved, not in range now.
            return;
        }
        const auto &status = link().status();
        const auto item = mainRow(row);
        if (item == Power) {
            static constexpr TextId states[] = {TextId::Off, TextId::CompanionStarting, TextId::On, TextId::CompanionStopping,
                                                TextId::CompanionNoReply, TextId::CompanionSwd};
            i18n::copy(out, size, link().waitingForCapture() ? TextId::CompanionWaitingCapture : states[unsigned(link().state()) % 6]);
        } else if (item == Zone) {
            companion::TimeZone::format(link().zone(), out, size);
        } else if (item == Utc || item == Local) {
            const uint32_t seconds = item == Utc ? link().time(now) : link().localTime(now);
            if (seconds) std::snprintf(out, size, "%02lu:%02lu:%02lu", (unsigned long)(seconds / 3600 % 24),
                                      (unsigned long)(seconds / 60 % 60), (unsigned long)(seconds % 60));
            else i18n::copy(out, size, TextId::CompanionUnsynced);
        } else if (item == WifiSignal || item == BleSignal) {
            const auto signals = link().signals();
            signalValue(item == WifiSignal ? signals.wifi : signals.ble, out, size);
        } else if (link().state() == Link::State::On || link().state() == Link::State::Debug) {
            switch (item) {
            case Network: std::snprintf(out, size, "%s", status.ssid); break;
            case Address:
                if (status.ip) std::snprintf(out, size, "%u.%u.%u.%u", unsigned(status.ip >> 24),
                    unsigned(status.ip >> 16 & 255), unsigned(status.ip >> 8 & 255), unsigned(status.ip & 255));
                else i18n::copy(out, size, status.flags & Flag::Joining ? TextId::CompanionConnecting : TextId::CompanionOffline);
                break;
            case ApPassword: std::snprintf(out, size, "%s", status.apPassword); break;
            case TxPower:
                if (!(status.flags & Flag::WifiSettings)) i18n::copy(out, size, TextId::CompanionUpdateEsp);
                else PropertyList::value(row, out, size);
                break;
            case Development:
                if (!status.developmentAvailable) i18n::copy(out, size, TextId::CompanionUpdateEsp);
                else PropertyList::value(row, out, size);
                break;
            case Firmware:
                if (link().moduleVersionRefused()) i18n::copy(out, size, TextId::CompanionUpdateEsp);
                else std::snprintf(out, size, "%s", link().moduleVersion());
                break;
            case Pin:
                if (status.flags & Flag::Ble) std::snprintf(out, size, "%06lu", (unsigned long)status.pin);
                break;
            default: PropertyList::value(row, out, size); break;
            }
        }
    }
    unsigned options(unsigned row) const override {
        if (page != Page::Main) return 0;
        const auto item = mainRow(row);
        if (item == Zone) return companion::TimeZone::Count; // A setting of the instrument: also with the module off.
        if (item == Awake) return companion::AwakeCount; // The instrument's setting, sent after each wake.
        if (link().state() != Link::State::On) return 0;
        if (item == TxPower) return link().status().wifiPower ? companion::WifiPowerCount : 0;
        if (item == Development) return link().status().developmentAvailable ? 2 : 0;
        return item == Wifi ? std::size(WifiModes) : item == Idle ? std::size(companion::IdleMinutes) : item == Tcp || item == Ble || item == Update ? 2 : 0;
    }
    unsigned option(unsigned row) const override {
        const auto &status = link().status();
        const auto item = mainRow(row);
        if (item == Zone) { const unsigned zone = companion::TimeZone::index(link().zone()); return zone < companion::TimeZone::Count ? zone : companion::TimeZone::Utc; }
        if (item == Wifi) return unsigned(std::find(std::begin(WifiModes), std::end(WifiModes), status.mode) - std::begin(WifiModes));
        if (item == TxPower) return companion::wifiPowerIndex(status.wifiPower);
        if (item == Ble) return bool(status.flags & Flag::Ble);
        if (item == Tcp) return bool(status.flags & Flag::Tcp);
        if (item == Update) return wirelessUpdate;
        if (item == Awake) return companion::awakeIndex(awake);
        if (item == Development) return status.developmentEnabled;
        if (item == Idle) for (unsigned i = 0; i < options(row); ++i) if (companion::IdleMinutes[i] == status.idle) return i;
        return 0;
    }
    void optionName(unsigned row, unsigned index, char *out, size_t size) const override {
        const auto item = mainRow(row);
        if (item == Awake) {
            const uint8_t minutes = index < companion::AwakeCount ? companion::AwakeMinutes[index] : 0;
            if (!minutes) i18n::copy(out, size, TextId::Off);
            else if (minutes == companion::AwakeAlways) i18n::copy(out, size, TextId::ForkAlways);
            else std::snprintf(out, size, "%u min", unsigned(minutes));
        } else if (item == Zone) {
            if (index < companion::TimeZone::Count) companion::TimeZone::format(companion::TimeZone::Offsets[index], out, size);
            else if (size) out[0] = '\0';
        } else if (item == Wifi) {
            static constexpr TextId modes[] = {TextId::Off, TextId::CompanionStation, TextId::CompanionAccessPoint};
            i18n::copy(out, size, index < std::size(WifiModes) ? modes[unsigned(WifiModes[index]) % 3] : TextId::Count);
        } else if (item == TxPower && index < companion::WifiPowerCount) {
            std::snprintf(out, size, "%s dBm", companion::WifiPowerLevels[index].dbm);
        } else if (item == Idle && index < options(row)) {
            if (!index) i18n::copy(out, size, TextId::CompanionNever);
            else std::snprintf(out, size, "%u min", unsigned(companion::IdleMinutes[index]));
        } else i18n::copy(out, size, index ? TextId::On : TextId::Off);
    }
    bool choose(unsigned row, unsigned index) override {
        if (index >= options(row)) return false;
        switch (mainRow(row)) {
        case Zone: link().zone(companion::TimeZone::Offsets[index]); return true; // Saved by companionKeys().
        case Wifi: return link().set(Command::Mode, uint8_t(WifiModes[index]));
        case Idle: return link().set(Command::Idle, companion::IdleMinutes[index]);
        case TxPower: return link().set(Command::WifiPower, companion::WifiPowerLevels[index].quarters);
        case Tcp: return link().set(Command::Tcp, index);
        case Ble: return link().set(Command::Bluetooth, index);
        case Awake: awake = companion::AwakeMinutes[index]; return true; // Saved by companionKeys().
        case Update: wirelessUpdate = index; return true; // The instrument's own setting: companionKeys saves it.
        case Development: return showDevelopment_ && link().set(Command::DevelopmentMode, index);
        default: return false;
        }
    }
    void clearPassword() { keyboard.begin(companion::PasswordBytes); }
    bool wirelessUpdate = false; // Wi-Fi and Bluetooth sessions may install firmware (Preferences::wirelessUpdate).
    uint8_t awake = companion::DefaultAwakeMinutes; // Preferences::wirelessAwake.
    static Link &link() { return companion::link(); }
    uint32_t now = 0;
    Page page = Page::Main;
    unsigned chosenNetwork = 0;
    unsigned rendered = 0;
    ui::TextKeyboard keyboard;

private:
    const bool showDevelopment_ = companion::Uart::debugAllowed();
};
CompanionRows &rows() {
    alignas(CompanionRows) static uint8_t storage[sizeof(CompanionRows)];
    static auto *menu = new (storage) CompanionRows;
    return *menu;
}
void show(ApplicationView &view, CompanionRows &menu, const ui::PropertyNavigator &navigator) {
    if (menu.page == CompanionRows::Page::Phone) {
        // Access point: the code joins the module's own network. Station with an address: it opens the
        // web admin on a phone in the same network.
        const auto &status = companion::link().status();
        const bool on = companion::link().state() == Link::State::On;
        char code[192] = "", address[24] = "";
        if (on && status.ip)
            std::snprintf(address, sizeof address, "%u.%u.%u.%u", unsigned(status.ip >> 24), unsigned(status.ip >> 16 & 255),
                          unsigned(status.ip >> 8 & 255), unsigned(status.ip & 255));
        const bool accessPoint = on && status.mode == Mode::AccessPoint;
        if (accessPoint) ui::QrCode::wifi(code, sizeof code, status.ssid, status.apPassword);
        else if (on && status.mode == Mode::Station && status.ip) std::snprintf(code, sizeof code, "http://%s/", address);
        view.connectPhone(code, on ? status.ssid : "", accessPoint ? status.apPassword : nullptr, address);
        return;
    }
    if (menu.page != CompanionRows::Page::Password) { view.properties(menu, navigator); return; }
    const auto *network = companion::link().network(menu.chosenNetwork);
    view.keyboard(TextId::MsgWiFiPassword, network ? network->ssid : "", menu.keyboard);
}
}

void ApplicationController::openCompanion() {
    auto &menu = rows();
    menu.page = CompanionRows::Page::Main;
    menu.clearPassword();
    menu.wirelessUpdate = prefs_.wirelessUpdate();
    menu.awake = prefs_.wirelessAwake;
    menu.now = Board::milliseconds();
    menu.rendered = companion::link().revision();
    state_.settingsOpen = false;
    openPanel(Panel::Companion, menu);
}
void ApplicationController::companionKeys(uint32_t keys, uint32_t now) {
    using Menu = CompanionRows;
    using Page = Menu::Page;
    using Outcome = ui::PropertyNavigator::Outcome;
    if (!keys) return;
    auto &link = companion::link();
    link.activity();
    auto &menu = rows();
    if (menu.page == Page::Password) {
        using Typed = ui::TextKeyboard::Outcome;
        const auto typed = menu.keyboard.keys(keys);
        if (typed == Typed::Back) {
            menu.clearPassword();
            menu.page = Page::Scan;
            navigator_.reset(menu.chosenNetwork + 1);
        } else if (typed == Typed::Done) {
            if (menu.keyboard.length() < 8) {
                view_.notify(Tooltip::Unavailable, tr(TextId::MsgUseAtLeast8Characters), now);
                return;
            }
            if (!link.join(menu.chosenNetwork, menu.keyboard.text())) {
                view_.notify(Tooltip::Unavailable, tr(TextId::MsgCompanionCommandUnavailable), now);
                return;
            }
            companionRestoreMode_ = 0xFF;
            menu.clearPassword();
            menu.page = Page::Main;
            navigator_.reset(menu.mainIndex(Menu::Networks));
        } else if (typed == Typed::None) return;
        show(view_, menu, navigator_);
        return;
    }
    if (menu.page == Page::Phone) { // Any of the menu's own keys leaves it.
        if (!(keys & (Keypad::F4 | Keypad::Left | Keypad::Menu))) return;
        menu.page = Page::Main;
        navigator_.reset(menu.mainIndex(Menu::Phone));
        show(view_, menu, navigator_);
        return;
    }
    menu.wirelessUpdate = prefs_.wirelessUpdate();
    menu.awake = prefs_.wirelessAwake;
    const auto result = navigator_.keys(keys, menu);
    if (menu.wirelessUpdate != prefs_.wirelessUpdate()) {
        prefs_.wirelessUpdate(menu.wirelessUpdate);
        changed(now);
    }
    if (menu.awake != prefs_.wirelessAwake) {
        prefs_.wirelessAwake = menu.awake;
        link.awake(menu.awake);
        changed(now);
    }
    if (result == Outcome::Changed && prefs_.utcOffsetQuarters != link.zone()) { // Time zone: kept with the settings.
        prefs_.utcOffsetQuarters = link.zone();
        changed(now);
    }
    if (result == Outcome::Changed && menu.page == Page::Main && menu.mainRow(navigator_.row()) == Menu::Wifi)
        companionRestoreMode_ = 0xFF;
    if (result == Outcome::Back) {
        menu.clearPassword();
        if (menu.page == Page::Main) {
            panel_ = Panel::None;
            state_.settingsOpen = true;
            navigator_.reset(settingsMenu_.selected());
            showSettings();
            return;
        }
        menu.page = Page::Main;
        navigator_.reset(menu.mainIndex(Menu::Networks));
    } else if (result == Outcome::Activate) {
        const unsigned row = navigator_.row();
        bool accepted = true;
        if (menu.page == Page::Main) {
            const auto item = menu.mainRow(row);
            if (item == Menu::Power) {
                if (link.active() && link.status().developmentEnabled) {
                    view_.notify(Tooltip::Unavailable, tr(TextId::MsgDevelopmentModeKeepsPowerOn), now);
                    return;
                }
                const bool wantOn = !link.active();
                accepted = wantOn ? link.start() : link.stop();
                if (accepted) {
                    companionRestoreMode_ = wantOn ? prefs_.companionWifiMode() : 0xFF;
                    rememberCompanionPowerOn_ = wantOn;
                    if (!wantOn && prefs_.companionPower()) { prefs_.setCompanionPower(false); changed(now); }
                }
            }
            if (item == Menu::Phone) menu.page = Page::Phone;
            if (item == Menu::WirelessSwd) accepted = link.request(Command::PrepareSwd);
            if (item == Menu::Networks) {
                link.loadKnown(); // The saved ones go first in the list (fork); none: as upstream.
                accepted = link.request(Command::Scan);
                if (accepted) { menu.page = Page::Scan; navigator_.reset(); }
            }
            if (item == Menu::Forget) accepted = link.request(Command::Forget); // The network in use; Wi-Fi turns off.
            if (item == Menu::Sync) accepted = link.request(Command::Clock);
        } else if (menu.page == Page::Scan) {
            if (!row) accepted = link.request(Command::Scan);
            else if (const auto found = menu.scanRow(row); found.saved || found.network) {
                const auto *network = found.network;
                menu.chosenNetwork = found.index;
                if (found.saved) { // Saved (fork): its saved password, in range or not.
                    accepted = link.joinKnown(found.saved->ssid);
                    if (accepted) {
                        companionRestoreMode_ = 0xFF;
                        menu.page = Page::Main;
                        navigator_.reset(menu.mainIndex(Menu::Networks));
                    }
                } else if (network->secure) {
                    menu.clearPassword(); menu.page = Page::Password; navigator_.reset();
                } else {
                    accepted = link.join(menu.chosenNetwork, "");
                    if (accepted) {
                        companionRestoreMode_ = 0xFF;
                        menu.page = Page::Main;
                        navigator_.reset(menu.mainIndex(Menu::Networks));
                    }
                }
            }
        }
        if (!accepted) view_.notify(Tooltip::Unavailable, tr(TextId::MsgCompanionCommandUnavailable), now);
    } else if (result == Outcome::Refused) view_.notify(Tooltip::Unavailable, tr(TextId::MsgCompanionCommandUnavailable), now);
    show(view_, menu, navigator_);
}
// The keyboard's keys: F1 shift, F2 symbols, F3 delete, F4 back.
bool ApplicationController::companionSoftKeys(ui::SoftKeys &keys) const {
    const auto &menu = rows();
    if (menu.page != CompanionRows::Page::Password) return false;
    using Layer = ui::TextKeyboard::Layer;
    keys.keys[0] = {menu.keyboard.layer() == Layer::Upper ? "abc" : "ABC", "", true};
    keys.keys[1] = {menu.keyboard.layer() == Layer::Symbols ? "abc" : "#+=", "", true};
    keys.keys[2] = {TextId::CompanionDeleteLast, "", menu.keyboard.length() != 0};
    keys.keys[3] = {TextId::Back, "", true};
    return true;
}
namespace {
// One notice after the module comes up (the network and address, or Bluetooth and its PIN), so the
// user sees how the instrument can be reached without opening the menu (fork).
struct WirelessAnnouncement {
    bool armed = false, wasOn = false, pairingShown = false;
    uint32_t until = 0, pairingAt = 0;
} announcement;
}
void ApplicationController::serviceCompanion(uint32_t now, scpi::Engine &engine) {
    auto &link = companion::link();
    if (companionRestore_) { // Boot restore: raise the Wireless Module back to the power it was left at.
        companionRestore_ = false;
        if (shutdown_ != Shutdown::None || recoveryPending_ || link.state() != Link::State::Off || !link.start())
            companionRestoreMode_ = 0xFF;
    }
    // The status bar's glyph: Wi-Fi's state, once a module is known to be fitted. The fork shows the
    // Bluetooth glyph instead while Bluetooth is the module's only radio: in the accent once a central is linked.
    {
        using Bluetooth = ApplicationView::Bluetooth;
        const auto glyph = companion::wirelessGlyph(prefs_.companionInstalled(), link.state(), link.status());
        const auto &status = link.status();
        const bool bleAlone = glyph != companion::Wireless::Hidden && link.state() == Link::State::On &&
                              status.mode == Mode::Off && (status.flags & Flag::Ble);
        view_.wireless(glyph, !bleAlone ? Bluetooth::None :
                              companion::signalValid(link.signals().ble) ? Bluetooth::Linked : Bluetooth::Waiting);
    }
    if (uiReady_) { // The fork's notice after the module comes up: how the instrument can be reached.
        const bool on = link.state() == Link::State::On;
        const auto &status = link.status();
        const bool wifi = on && status.mode != Mode::Off, ble = on && !wifi && (status.flags & Flag::Ble);
        const bool linked = wifi ? status.ip != 0 : ble && companion::signalValid(link.signals().ble);
        if (on && !announcement.wasOn) { announcement.armed = true; announcement.until = now + 45000; }
        announcement.wasOn = on;
        if (!on || int32_t(now - announcement.until) >= 0) announcement.armed = false;
        if (announcement.armed && panel_ != Panel::Companion && (ble || linked)) {
            char text[96];
            if (wifi)
                std::snprintf(text, sizeof text, "Wi-Fi  %s  %u.%u.%u.%u", status.ssid, unsigned(status.ip >> 24),
                              unsigned(status.ip >> 16 & 255), unsigned(status.ip >> 8 & 255), unsigned(status.ip & 255));
            else std::snprintf(text, sizeof text, "Bluetooth  PIN %06lu", (unsigned long)status.pin);
            view_.notify(Tooltip::Done, text, now);
            announcement.armed = false;
        }
        // The PIN while a phone pairs (fork): renewed before the notice times out, gone once it is done.
        if (link.pairing()) {
            if (!announcement.pairingShown || int32_t(now - announcement.pairingAt) >= 2000) {
                char text[128];
                std::snprintf(text, sizeof text, "%s\nPIN %06lu", tr(TextId::ForkBluetoothPairing), (unsigned long)status.pin);
                view_.notify(Tooltip::Critical, text, now, ApplicationView::Notice::Pairing);
                announcement.pairingShown = true;
                announcement.pairingAt = now;
                announcement.armed = false; // The PIN is on screen already.
            }
        } else if (announcement.pairingShown) {
            view_.dismissNotice(ApplicationView::Notice::Pairing);
            announcement.pairingShown = false;
        }
    }
    if (panel_ != Panel::Companion && !link.needsService(now)) return;
    const bool storageReady = uiReady_ && fs_.mounted() && shutdown_ == Shutdown::None && !recoveryPending_;
    companion::serviceFileStorage(now, storageReady, storageReady && !shots_.busy() &&
        !data_.scopeRecording() && !data_.meterLogger().active() && !data_.meterSession().active() &&
        !imageReader_.busy() && panel_ != Panel::Images && !capturesBrowsing() && !sessionsBrowsing() && !awgFiles_ &&
        !upload_.open()); // An SCPI firmware upload owns its .TMP and the name it replaces in /openosc/UPDATE.
    if (shutdown_ != Shutdown::None || recoveryPending_) link.stop(true);
    now = Board::milliseconds(); // Storage work can precede the first wire poll of a reserved window.
    link.awake(prefs_.wirelessAwake); // Sent after each wake and when it changes (fork).
    if (link.engaged()) { // For the module's Bluetooth Device Information and Battery services (fork).
        companion::DeviceInfo info;
        const auto battery = battery_.state();
        if (battery.measured && battery.percent <= 100) info.battery = battery.percent;
        info.externalPower = battery.external;
        info.model = OPENOSC_BOARD;
        std::snprintf(info.firmware, sizeof info.firmware, "%s", ForkBuild::Version);
        link.deviceInfo(info);
    }
    auto &menu = rows();
    const auto previous = link.time(menu.now);
    link.poll(now, link.engaged() && data_.companionWindow(link.state() == companion::Link::State::Stopping,
                                                         link.captureWaitStarved(now)), *usb_, engine);
    const auto state = link.state();
    const bool manualWakeFailed = rememberCompanionPowerOn_ && state == Link::State::Unavailable;
    if (rememberCompanionPowerOn_ && state != Link::State::Starting) {
        rememberCompanionPowerOn_ = false;
        if (state == Link::State::On && !prefs_.companionPower()) { prefs_.setCompanionPower(true); changed(now); }
    }
    Mode confirmed;
    if (link.takeConfirmedWifiMode(confirmed) && prefs_.companionWifiMode() != uint8_t(confirmed)) {
        prefs_.setCompanionWifiMode(uint8_t(confirmed));
        changed(now);
    }
    if (state == Link::State::Unavailable || state == Link::State::Off) companionRestoreMode_ = 0xFF;
    { // A background wake can miss a module while it is updating or running the SWD probe.
        if (state == companion::Link::State::On) companionAnswered_ = true;
        const bool fitted = companionAnswered_ || (!manualWakeFailed && prefs_.companionInstalled());
        if (fitted != prefs_.companionInstalled()) { prefs_.setCompanionInstalled(fitted); changed(now); }
    }
    if (companionRestoreMode_ != 0xFF && state == Link::State::On && link.status().reported) {
        // An already awake module (for example after a wireless SWD install) keeps its active network.
        if (link.status().developmentEnabled || link.status().mode != Mode::Off ||
            companionRestoreMode_ == uint8_t(Mode::Off) || link.set(Command::Mode, companionRestoreMode_))
            companionRestoreMode_ = 0xFF; // If the request slot is busy, try again on the next pass.
    }
    const auto utc = link.time(now);
    const bool nextSecond = utc ? utc != previous :
        link.state() == companion::Link::State::On && now / 1000 != menu.now / 1000;
    menu.now = now;
    if (panel_ != Panel::Companion && menu.keyboard.length()) menu.clearPassword();
    if (panel_ == Panel::Companion && (menu.rendered != link.revision() ||
        (nextSecond && menu.page == CompanionRows::Page::Main && navigator_.mode() == ui::PropertyNavigator::Mode::Browse))) {
        if (navigator_.row() >= menu.count()) navigator_.reset();
        menu.rendered = link.revision();
        menu.wirelessUpdate = prefs_.wirelessUpdate();
        menu.awake = prefs_.wirelessAwake;
        show(view_, menu, navigator_);
    }
}
}
#endif
