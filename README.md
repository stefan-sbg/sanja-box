# Sanja Box

Firmware for a child's audio player on ESPuino Complete hardware
(ESP32-WROVER-E, RC522 reader, Neopixel ring, SD card, MAX98357A amp). Placing a Card on the box
plays its Content. Domain language: [GLOSSARY.md](GLOSSARY.md). Decisions:
[docs/adr/](docs/adr/).

Current state: the box boots with a boot animation and flashes green for a
known Card and red for an unknown one. A known Card plays its SD Folder: the
MP3 files directly in that folder, in file-name order (case is ignored and
numbers compare by value, so `2 ...` comes before `10 ...`); subfolders,
other files and hidden files are skipped. Removing the Card pauses, placing
it again resumes, a different Card switches, and playback stops at the end of
the folder. Each Card's Position (track and offset) is kept in NVS, so a Card
continues where it stopped, also after a power cycle; once its Content has
ended it starts from the beginning. Known Cards are a hard-coded seed in
[main/seed_cards.hpp](main/seed_cards.hpp). Turning the encoder changes the
volume (0..30, starting at 12) and shows it on the ring for two seconds. The
speaker is limited to 24 and headphones to 16; plugging in headphones switches
the speaker off and clamps the volume, unplugging switches the speaker back on.
These defaults live in
[components/box_core/include/box_core/settings.hpp](components/box_core/include/box_core/settings.hpp)
until the Web App sets them. Encoder direction and counts per detent are in
menuconfig ("Sanja Box").
A fresh box can be set up from a phone (see
[First-run setup](#first-run-setup)). The Web App is a home-screen app (see
[Home-screen app](#home-screen-app)).

## Layout

| Path | What |
| --- | --- |
| `components/box_core/` | **Box Core**: all behaviour, no ESP-IDF dependencies. Events in (`handle(Event)`), commands out through ports (`include/box_core/ports.hpp`). |
| `components/http_api/` | **HTTP API**: thin JSON adapter from HTTP requests to the Box Core's configuration input (sessions, Parent Accounts, Wi-Fi, status). No ESP-IDF dependencies. |
| `api/contract.json` | **API contract**: request/response scenarios that both the box API and the mock server must satisfy. |
| `main/` | Firmware: thin hardware adapters (RC522, LED ring, PCA9555 port expander, headphone detection, rotary encoder, SD card, MP3 audio player and audio output, Wi-Fi + setup access point + captive DNS, web server, NVS storage, crypto) and the task that feeds events to the core. |
| `components/minimp3/` | [minimp3](https://github.com/lieff/minimp3) MP3 decoder (CC0), vendored unchanged. |
| `webapp/` | **Web App** (Preact + Vite, German UI) with the mock box for development (`webapp/mock/`) and its contract tests (`webapp/test/`). |
| `test/host/` | Host tests (GoogleTest): the Box Core through events and fake ports, and the HTTP API against `api/contract.json`. |
| `partitions.csv` | 16 MB flash: NVS, two OTA slots (4 MB each), LittleFS (the Web App). |
| `scripts/` | Build and test commands, run inside the ESP-IDF Docker image. |

## Requirements

Docker. Firmware and host tests run in the `espressif/idf:v5.5.1` image.
The Web App needs Node 22 with npm; without a local Node, the scripts use the
`node:22` Docker image.

## Test

```sh
scripts/test-host.sh
```

Builds the Box Core and the HTTP API for the host and runs the GoogleTest
suites (`ctest`): Box Core behaviour, and the API contract
(`api/contract.json`) against the real HTTP API over the Box Core.

```sh
cd webapp && npm ci && npm test
```

Runs the same contract against the mock server. Both passing means the box
and the mock agree. When the API changes, change `api/contract.json`, the
HTTP API and the mock together.

## Web App development

```sh
cd webapp && npm ci && npm run dev
```

Serves the Web App with the mock box under `/api/` (state in memory, reset
when the dev server restarts). A saved Wi-Fi network "joins" after 2 s,
unless its password contains `falsch`. Open the printed URL, or use
`npm run dev -- --host` to try it on a phone in the same network.

## Build

```sh
scripts/build-firmware.sh
```

It first builds the Web App (`scripts/build-webapp.sh`: `npm ci && npm run
build` in `webapp/`, which writes gzipped files to `webapp/dist`), because the
firmware build packs `webapp/dist` into the LittleFS image. The firmware lands
in `build/sanja-box.bin`, the Web App image in `build/littlefs.bin`; both are
in `build/flash_args`. Set `SANJA_SKIP_WEBAPP=1` to reuse an existing
`webapp/dist`. Any `idf.py` arguments can be passed,
e.g. `scripts/build-firmware.sh menuconfig`. Options of the box (LED count,
maximum LED brightness) are under "Sanja Box" in menuconfig.

## Flash (USB)

Docker cannot reach the serial port on every host, so the simplest way is
`esptool` on the host after building:

```sh
pip install esptool   # or: pipx install esptool
cd build
python -m esptool --chip esp32 -b 460800 write_flash @flash_args
```

On Linux the serial port can also be passed into the container:

```sh
docker run --rm -it --device=/dev/ttyUSB0 -u "$(id -u):$(id -g)" -e HOME=/tmp \
  --group-add dialout -v "$PWD":/project -w /project espressif/idf:v5.5.1 \
  idf.py -p /dev/ttyUSB0 flash monitor
```

USB flashing is also the recovery path if an update ever fails.

## First-run setup

1. Switch on a freshly flashed box. With no Wi-Fi network saved, it opens the
   open access point **Sanja-Box**.
2. Join it from the iPhone. The captive-portal sheet opens the Web App
   (otherwise open `http://192.168.4.1`).
3. Create the first Parent Account (Elternkonto), then enter the home Wi-Fi.
4. The box joins it and the app says so. The access point closes a minute
   later. Back on the home Wi-Fi, open `http://sanja-box.local` and log in.

A box with a saved network never opens the access point by itself, so SD
playback is undisturbed when no known network is in range. Every API call
except `GET /api/session`, login and first run needs a login, also over the
access point.

## Home-screen app

In Safari on the iPhone, open `http://sanja-box.local`, log in, then
Share → "Zum Home-Bildschirm". The app then opens full screen and stays logged
in for about a year. It has two sections:

- **Jetzt**: the Card and track that play (read-only), and the battery level
  once the box measures it.
- **Einstellungen**: Wi-Fi networks (up to 3; the box joins the strongest one
  in range) and Parent Accounts (Elternkonten). A logged-in Parent can add a
  second Parent Account with the same rights; the box has at most two.

Button combinations on the box (the ring flashes white when one takes effect):

| Hold | For | Does |
| --- | --- | --- |
| Prev + Next | 5 s | Opens the setup access point **Sanja-Box** for 10 minutes, e.g. to add a network on the road. |
| Prev + Play-Pause + Next | 10 s | Deletes both Parent Accounts and all sessions; the next visit to the Web App is a first run. Cards, Positions, Wi-Fi networks and the SD card stay. |

A press while another button is already held belongs to a combination and
does not control playback; the first button of a combination still acts.

## HTTP API

JSON over HTTP; the session is the `session` cookie (HttpOnly, about a year).
The authoritative definition is [api/contract.json](api/contract.json).

| Request | What |
| --- | --- |
| `GET /api/session` | `{firstRun, loggedIn, parent?}`; no login needed |
| `POST /api/session/first-run` | `{name, password}` creates the first Parent Account and logs in; only during first run |
| `POST /api/session` | `{name, password}` logs in |
| `DELETE /api/session` | logs out |
| `GET /api/wifi` | `{networks: [{ssid}], state, accessPoint}`; `state` is `not-configured`, `connecting`, `connected` or `failed` |
| `POST /api/wifi/networks` | `{ssid, password}` saves a network (at most 3; same SSID replaces) and joins |
| `GET /api/parents` | `{parents: [{name}]}`, oldest first |
| `POST /api/parents` | `{name, password}` adds a Parent Account with the same rights (at most 2) |
| `GET /api/status` | "Jetzt": `{state, card, track, battery}`; `state` is `stopped`, `playing` or `paused`; `card` is `{name}` and `track` is `{name, number, count, elapsedMs, durationMs}`, both `null` when stopped; `battery` is `null` until the box measures it |

Errors are `{error: "<code>"}` with `invalid` (400), `wrong-credentials` and
`unauthorized` (401), `not-found` (404), `already-set-up`, `full` and
`name-taken` (409).

## Adding a known Card (for now)

1. Flash and open the serial monitor.
2. Place the Card. The log shows `Card placed: 04 A1 B2 ...`.
3. Add the UID and its SD Folder to `main/seed_cards.hpp`, rebuild and flash.

The SD card must be FAT32. An SD Folder path is absolute from the SD root,
e.g. `SdFolder{"/Bobo"}` for the folder `Bobo` on the card.

## CI

`.github/workflows/ci.yml` runs the Web App contract tests and build (Node 22),
and the host tests and the firmware build in the same `espressif/idf:v5.5.1`
image. The firmware job uses the Web App built by the first job.
