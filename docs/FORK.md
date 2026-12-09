# This fork

OpenOSC for a ZOYI ZT703S with the ESP32-C3 Wireless Module, with changes that make the module
practical with a phone app. Upstream is [bve/OpenOSC](https://github.com/bve/OpenOSC); its README and
documents still apply. The fork's work is on the branch `main`; `upstream` is the copy of upstream's
`main` from when the fork was made.

The changes are covered by host tests and built by GitHub Actions. They have not all been tried on an
instrument yet: please report what misbehaves.

## What is different

### Wireless Module

- **State comes back at start-up.** The instrument wakes the module when Power was left on, and the
  module restores the Wi-Fi mode and Bluetooth state chosen last. Wi-Fi comes first: Bluetooth starts
  only when no saved network is in range or the join fails, or when Wi-Fi is turned off.
- **Five saved networks.** The module scans at start-up and joins the strongest saved one.
- **No sleep by default.** Sleep when idle starts at Never, so an auto-started module stays reachable.
- **Wi-Fi setup over Bluetooth**, the list of saved networks, the battery level and the firmware
  version as Bluetooth services; **Bonjour** on the network.
- **Wireless update** (off as shipped): lets Wi-Fi and Bluetooth SCPI sessions upload and install
  firmware, which upstream allows over USB only.

The details an app needs are in [ble-wifi-setup.md](ble-wifi-setup.md).

### On the instrument

- **Status bar**: upstream's Wi-Fi glyph, which the fork swaps for a Bluetooth one while Bluetooth is
  the module's only radio (in the accent colour once a central is linked), and one notice with the
  address or the Bluetooth PIN when the module comes up. When a phone pairs and asks for the PIN,
  the instrument shows it until pairing is done.
- **Known networks** (Wireless Module menu) lists the networks the module has saved; choosing one joins
  it with its saved password. In Find networks the saved ones come first, marked Saved, and join
  without asking for the password.
- **Wi-Fi awake** (Wireless Module menu; 1 min as shipped, Off, 5, 15, 60 min or Always): how long the
  module's radio stays fully awake after it joins a network. Power save sleeps between beacons, and
  many access points then pass on the mDNS queries for `openosc.local` and Bonjour late or not at
  all. Longer finds the module more reliably and draws more current from the battery.
- **Wireless Module menu**: Forget network forgets the Wi-Fi network in use and turns Wi-Fi off (the
  app can list and forget the others). Connect phone shows a QR code (joins the module's access point, or opens
  the web admin in Station mode), and Wireless update. The Wi-Fi password is typed on upstream's
  on-screen keyboard.
- **Colour themes**: Settings > Display > Appearance > Colour theme recolours the theme in force in
  one of eight palettes (Nordlys, Fosfor, Rav, Midnat, Dagslys, Kobber, Neon, Skifer). theme.json keeps
  its own colours.
- **Danish** as a language, in the `-en-da.OSC` build: choose Dansk under Settings.
- **About** shows the fork build; `SYSTem:FORK?` answers `marius,<build>`.

## Installing

Each push to `main` builds a release named `v<version>-m<build>`:

| File | Use |
| --- | --- |
| `OpenOSC-Firmware-ZT703S-v…-en-da.OSC` | Firmware with English and Danish: copy to the instrument's disk and install in Recovery |
| `OpenOSC-Firmware-ZT703S-v….OSC` | Firmware with English only |
| `OpenOSC-Recovery-ZT703S-v….ZTK` | Recovery, through the factory USB update (F1), when upstream asks for a newer one |
| `OpenOSC-ESP32-C3-v….zip`, `OpenOSC-ESP32-S3-v….zip` | The module, by its chip: the app image through its web admin (Update), or the full image with esptool |

Update the module too: the start-up behaviour, saved networks, Bonjour and the Bluetooth services are
in its firmware. An instrument and a module of different builds still talk to each other.

## Keeping up with upstream

`.github/workflows/fork-sync.yml` merges `bve/OpenOSC` `main` into this fork's `main` every night and
starts a build. `main` must be the repository's default branch (Settings > General > Default branch).
After the merge it runs `scripts/fork_locale.py`, which puts Danish back into the language list and
drops Danish strings upstream removed or changed (they show in English until translated again), and
regenerates the translation tables and fonts. Other conflicts stop the merge and open an issue.

New upstream strings appear in English in the Danish build. `python3 scripts/fork_locale.py` lists
them; translate them in `locales/da.json` and run `python3 scripts/i18n.py generate`.

## Building and testing

`.github/workflows/fork-build.yml` runs the translation checks, the host tests and the screen checks,
then builds the ZT703S firmware, Recovery and the module. Locally, as upstream:
`pio test -e native`, `pio test -e native_ui`, `python3 scripts/test_ui_screens.py`,
`python3 scripts/build_firmware.py --boards zt703s --languages da`.

The fork's own tests are `test/test_companion_setup` (start-up rules, saved networks, the Wi-Fi setup
wire format, the device report) and `test/test_fork_ui` (colour themes, settings).
