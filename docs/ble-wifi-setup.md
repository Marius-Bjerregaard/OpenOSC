# Wi-Fi setup over Bluetooth (fork)

The ESP32-C3 Wireless Module offers a second GATT service beside the Nordic UART (SCPI) service. An app
uses it to scan for networks and give the module Wi-Fi credentials, without the instrument's menus.

## Startup behaviour

- The instrument remembers whether the Wireless Module was powered (Settings > Wireless Module > Power)
  and wakes it at startup when it was left on.
- The module remembers the Wi-Fi mode (Off, Access point, Station) and the Bluetooth state chosen last,
  from the instrument menu, the web admin or this service.
- At wake, Wi-Fi comes first. With Station and Bluetooth both chosen, the module joins the saved network.
  If it has no address after 20 s, Wi-Fi turns off and Bluetooth starts. To try Wi-Fi again, restart the
  instrument. Bluetooth also starts when the user later turns Wi-Fi off.
- With Access point chosen, Bluetooth waits until Wi-Fi is turned off.

## Security

Both characteristics need an encrypted, authenticated link: the central pairs with the 6-digit PIN that the
instrument shows (the same pairing as Bluetooth SCPI). iOS starts pairing at the first write.

## Service

| Item | UUID | Properties |
| --- | --- | --- |
| Service | `6f736369-6c6c-6f73-636f-706500000010` | |
| Control | `6f736369-6c6c-6f73-636f-706500000011` | Write (with response), encrypted + authenticated |
| Events | `6f736369-6c6c-6f73-636f-706500000012` | Notify |

Subscribe to Events before writing to Control. All values are binary; strings are UTF-8 without a terminator.

### Control (writes)

| Opcode | Bytes | Meaning |
| --- | --- | --- |
| `0x01` | `[01]` | Scan for networks |
| `0x02` | `[02][n][SSID: n bytes][password: rest]` | Join and save (n 1–32; password empty or 8–63 bytes) |
| `0x03` | `[03]` | Report status |
| `0x04` | `[04]` | Forget the saved network (Wi-Fi off) |

An invalid write fails with an ATT error.

### Events (notifications)

| Type | Bytes | Meaning |
| --- | --- | --- |
| `0x81` | `[81][index][RSSI: int8 dBm][secure: 0/1][SSID]` | One scanned network |
| `0x82` | `[82][count]` | Scan finished |
| `0x83` | `[83][mode][state][IPv4: 4 bytes, big-endian][SSID]` | Status |
| `0x84` | `[84][code]` | Error |

- mode: 0 Off, 1 Station, 2 Access point.
- state: 0 Off, 1 Joining, 2 Connected, 3 Not connected, 4 Access point.
- error: 1 busy (joining), 2 scan failed, 3 join failed to start, 4 forget failed.

After a join the module sends a Status at once (Joining) and another when it has an address (Connected) or
after 25 s (Not connected: wrong password or network out of range). Bluetooth stays on for that session.
Notifications are cut to the ATT MTU minus 3; request a larger MTU (iOS does so) so SSIDs arrive whole.
