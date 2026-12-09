# App interface of the Wireless Module (fork)

What an app needs to find, set up and use an instrument with this fork's ESP32-C3 Wireless Module:
Bluetooth services, Wi-Fi setup over Bluetooth, discovery on the network, and firmware updates.
Everything here is on top of upstream OpenOSC; SCPI itself is in [SCPI_DESKTOP.md](SCPI_DESKTOP.md).

## Start-up behaviour

- The instrument remembers whether the Wireless Module was powered (Settings > Wireless Module > Power)
  and wakes it at start-up when it was left on.
- The module remembers the Wi-Fi mode (Off, Access point, Station) and the Bluetooth state chosen last,
  from the instrument menu, the web admin or the setup service below.
- The module keeps up to 5 Wi-Fi networks. Joining a network saves it; the newest replaces the oldest.
  Forget network in the instrument's Wireless Module menu forgets the one in use, as opcode `0x04` does.
- At wake, Wi-Fi comes first. In Station mode the module scans for a few seconds and joins the
  strongest saved network in range.
  - With Bluetooth chosen too: Bluetooth stays off while Wi-Fi connects. If no saved network is in range,
    or the join has no address after 20 s, Wi-Fi turns off and Bluetooth starts. To try Wi-Fi again,
    restart the instrument. Bluetooth also starts when the user later turns Wi-Fi off.
  - A hidden network is not seen by the scan, so with Bluetooth chosen the module goes to Bluetooth.
  - Without Bluetooth: the module keeps trying the saved network.
- With Access point chosen, Bluetooth waits until Wi-Fi is turned off.
- The module no longer sleeps when idle unless the user sets a time (Sleep when idle, default Never).
- The instrument shows one notice when the module is up: the network and address, or Bluetooth and its
  PIN. The status bar shows a Wi-Fi or Bluetooth icon, dimmed until a host is connected.

## Bluetooth

The module advertises as `OpenOSC-XXXXXX` with four services besides GAP/GATT:

| Service | UUID | Use |
| --- | --- | --- |
| Nordic UART | `6e400001-b5a3-f393-e0a9-e50e24dcca9e` | SCPI (upstream) |
| Wi-Fi setup | `6f736369-6c6c-6f73-636f-706500000010` | Below |
| Device Information | `0x180A` | Model and versions |
| Battery | `0x180F` | Battery level |

Pairing uses the 6-digit PIN that the instrument shows (Settings > Wireless Module > BLE PIN, and in
the start-up notice). While a phone waits for it, the instrument also puts the PIN on screen by itself
until pairing ends (at most 30 s; module and instrument of this fork, Command::Pairing). iOS starts pairing at the first protected read or write. An iPhone that knew
the module before this fork caches its old services: forget the device in iOS Settings > Bluetooth once.

### Device Information (`0x180A`), readable without pairing

| Characteristic | UUID | Value |
| --- | --- | --- |
| Manufacturer Name | `0x2A29` | `OpenOSC` |
| Model Number | `0x2A24` | `ZT703S` (`OpenOSC` until the instrument has reported) |
| Firmware Revision | `0x2A26` | The instrument's firmware, e.g. `0.23.11 m12` (version, fork build) |
| Software Revision | `0x2A28` | The module's own firmware version |

### Battery (`0x180F`), readable without pairing

Battery Level `0x2A19` (read, notify): 0–100 %. The instrument reports it to the module at most every
10 s, and a changed level is notified. A read fails with an ATT error until the first report, a few
seconds after the module starts.

### Wi-Fi setup service

| Item | UUID | Properties |
| --- | --- | --- |
| Control | `6f736369-6c6c-6f73-636f-706500000011` | Write (with response), encrypted + authenticated |
| Events | `6f736369-6c6c-6f73-636f-706500000012` | Notify |

Subscribe to Events before writing to Control. All values are binary; strings are UTF-8 without a
terminator. An invalid write fails with an ATT error.

#### Control (writes)

| Opcode | Bytes | Meaning |
| --- | --- | --- |
| `0x01` | `[01]` | Scan for networks |
| `0x02` | `[02][n][SSID: n bytes][password: rest]` | Join and save (n 1–32; password empty or 8–63 bytes) |
| `0x03` | `[03]` | Report status |
| `0x04` | `[04]` | Forget the network in use (Wi-Fi off) |
| `0x04` | `[04][n][SSID: n bytes]` | Forget one saved network by name |
| `0x05` | `[05]` | List the saved networks |

#### Events (notifications)

| Type | Bytes | Meaning |
| --- | --- | --- |
| `0x81` | `[81][index][RSSI: int8 dBm][secure: 0/1][SSID]` | One scanned network |
| `0x82` | `[82][count]` | Scan finished |
| `0x83` | `[83][mode][state][IPv4: 4 bytes, big-endian][SSID]` | Status |
| `0x84` | `[84][code]` | Error |
| `0x85` | `[85][index][in use: 0/1][SSID]` | One saved network, newest first |
| `0x86` | `[86][count]` | Saved list finished |

- mode: 0 Off, 1 Station, 2 Access point.
- state: 0 Off, 1 Joining, 2 Connected, 3 Not connected, 4 Access point.
- error: 1 busy (joining), 2 scan failed, 3 join failed to start, 4 forget failed (no such network).

After a join the module sends a Status at once (Joining) and another when it has an address (Connected)
or after 25 s (Not connected: wrong password or network out of range). Bluetooth stays on for that
session. After a forget the module sends a Status. Passwords are never sent back.
Notifications are cut to the ATT MTU minus 3; request a larger MTU (iOS does so) so SSIDs arrive whole.

## Finding the instrument on the network (Bonjour)

While Wi-Fi is on (Station or Access point) the module answers mDNS as `openosc.local` and advertises,
with the instance name `OpenOSC-XXXXXX` (the same as its Bluetooth name):

| Service type | Port | TXT | When |
| --- | --- | --- | --- |
| `_http._tcp` | 80 | `path=/` | Always: the web admin |
| `_scpi-raw._tcp` | 5025 | `txtvers=1`, `product=OpenOSC` | While Wi-Fi SCPI is on |

An iOS app lists `_scpi-raw._tcp` under `NSBonjourServices` in Info.plist and gives a reason in
`NSLocalNetworkUsageDescription`.

The module withdraws both services when its Wi-Fi is turned off. It cannot when the instrument loses
power, and a host keeps an announcement it heard for a while. So an app treats a browsed service as a
hint: it connects with a short timeout and falls back to Bluetooth.

All wireless clients and USB CDC share one SCPI session. An app keeps one connection, sends one command
at a time and waits for its reply.

## Identifying the fork

`SYSTem:FORK?` answers `marius,<build>` (for example `marius,m12`). Upstream firmware answers error
`-113`, so the query tells the two apart. `*IDN?` is unchanged. Settings > About shows the fork build.

## Firmware updates over Wi-Fi or Bluetooth

Upstream allows the firmware upload and install commands on USB sessions only
([Firmware updates over USB](SCPI_DESKTOP.md#firmware-updates-over-usb)). In this fork the owner can
allow them on Wi-Fi and Bluetooth sessions too: Settings > Wireless Module > Wireless update (Off as
shipped, kept in the settings). The commands and their replies are the same:

1. `SYST:REC:INST?` answers `<session may install>,<Recovery installs on request>`. Both must be `1`.
   With Wireless update off, a wireless session reads `0` first and gets `-203` for the commands below.
2. `MMEM:UPL:DATA "NAME.OSC",<offset>,#<block>` in blocks of up to 512 bytes, from offset 0.
3. `MMEM:UPL:END?` answers `<bytes>,<crc32>` after the image passed the checks Recovery makes.
4. `SYST:REC:INST "NAME.OSC"` restarts into Recovery, which installs the image and starts it. The
   wireless session ends there; the new firmware wakes the module again when Power was left on.

Use Wi-Fi for the upload: an image is 1–2 MB, which takes minutes over Bluetooth.
