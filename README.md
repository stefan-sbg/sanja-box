# Sanja Box

Firmware for a child's audio player on ESPuino Complete hardware
(ESP32-WROVER-E, RC522 reader, Neopixel ring, SD card, MAX98357A amp). Placing a Card on the box
plays its Content. Domain language: [GLOSSARY.md](GLOSSARY.md). Decisions:
[docs/adr/](docs/adr/).

Current state: the box boots with a boot animation and flashes green for a
known Card and red for an unknown one. While it is on with nothing to show
(no Card's track), a faint warm white dot runs slowly around the ring. A known Card plays its SD Folder: the
MP3 files directly in that folder, in file-name order (case is ignored and
numbers compare by value, so `2 ...` comes before `10 ...`); subfolders,
other files and hidden files are skipped. Removing the Card pauses (or, if
a Parent set "Wenn die Card abgenommen wird: weiterspielen", playback goes on
until Play/Pause), placing it again resumes, a different Card switches, and playback stops at the end of
the folder. Each Card's Position (track and offset) is kept in NVS, so a Card
continues where it stopped, also after a power cycle; once its Content has
ended it starts from the beginning. Parents learn and manage Cards in the
Web App (see [Cards](#cards)); they are kept in NVS. Turning the encoder changes the
volume (0..30, starting at 12) and shows it on the ring for two seconds. The
speaker is limited to 24 and headphones to 16; plugging in headphones switches
the speaker off and clamps the volume, unplugging switches the speaker back on.
Holding the encoder button for two seconds powers the box off (deep sleep,
the Position is saved first); pressing it wakes the box. After 10 minutes
without playback the box powers off by itself; the Child using the box, a
Parent using the Web App, an open setup access point, learning a Card and
SD or firmware uploads count as use too. A tap on the encoder shows the
battery level on the ring; a low battery (3.05 V, LiFePO4) blinks the ring
orange once a minute, a critical one (2.90 V) saves the Position and powers
off. The battery voltage correction is in menuconfig.
These defaults live in
[components/box_core/include/box_core/settings.hpp](components/box_core/include/box_core/settings.hpp)
until a Parent changes them under "Einstellungen" in the Web App (speaker and
headphone limits, start volume, LED brightness, auto-off minutes, 0 = never,
whether removing the Card pauses;
the battery level is shown there too). Changed settings are kept in NVS and
apply at once; the start volume applies from the next boot. Encoder direction and counts per detent are in
menuconfig ("Sanja Box").
A fresh box can be set up from a phone (see
[First-run setup](#first-run-setup)). The Web App is a home-screen app (see
[Home-screen app](#home-screen-app)).

Spotify is **off by default** ([ADR 0004](docs/adr/0004-spotify-off-by-default.md)):
Spotify refuses audio keys to cspot for newer accounts, so the box plays SD
Folders only. In the cspot build variant (see [Build variants](#build-variants)), a Parent can
connect the Child's Spotify Account in the Web App (see
[Connecting Spotify](#connecting-spotify)); a Card then plays a Spotify
playlist, album or show on the box itself (see [Spotify Cards](#spotify-cards)).

## Layout

| Path | What |
| --- | --- |
| `components/box_core/` | **Box Core**: all behaviour, no ESP-IDF dependencies. Events in (`handle(Event)`), commands out through ports (`include/box_core/ports.hpp`). |
| `components/box_core/include/box_core/firmware_update.hpp` | **Firmware update**: streams an uploaded image into the inactive OTA slot (`FirmwareUpdate`) and decides whether a new image stays (`BootConfirmation`). Apart from the Box Core, so an upload never holds up playback. |
| `components/http_api/` | **HTTP API**: thin JSON adapter from HTTP requests to the Box Core's configuration input (sessions, Parent Accounts, Wi-Fi, Cards, settings, status, SD Folders) and the firmware update. No ESP-IDF dependencies. |
| `components/bridge_link/` | **Bridge link**: the box's end of the link to the Spotify Bridge ([format](docs/bridge-link.md)): frames, handshake, heartbeats, when to try again, and the buffer for the sound (`SoundStream`). No ESP-IDF dependencies. |
| `bridge/` | **Spotify Bridge service** (Python with the package websockets) and its tests with a simulated box and a simulated Soloist, and the installation on a Raspberry Pi (`install.sh`, `system/`, tested by `install_test/`), see [Spotify Bridge](#spotify-bridge). |
| `components/web_app/` | The built Web App (`webapp/dist`), embedded in the app image, with a table from URL path to gzipped file. |
| `api/contract.json` | **API contract**: request/response scenarios that both the box API and the mock server must satisfy. |
| `api/bridge-link.json` | Test vectors of the bridge link, checked by the host tests and the bridge service's tests. |
| `main/` | Firmware: thin hardware adapters (RC522, LED ring, PCA9555 port expander, headphone detection, rotary encoder, SD card, MP3 audio player and audio output, Wi-Fi + setup access point + captive DNS, web server, NVS storage, crypto, OTA, and in the build variants with Spotify the Spotify Connect receiver, `cspot_receiver` or `bridge_receiver` with `bridge_client` and `bridge_sound`, and the Spotify Web API) and the task that feeds events to the core. |
| `third_party/cspot/` | [cspot](https://github.com/philippe44/cspot) (philippe44's fork), the Spotify Connect receiver, as a git submodule pinned to a commit (GPL-3.0). |
| `components/minimp3/` | [minimp3](https://github.com/lieff/minimp3) MP3 decoder (CC0), vendored unchanged. |
| `pages/` | **Spotify relay page** (ADR 0002), published on GitHub Pages by `.github/workflows/pages.yml`; its logic is tested in `webapp/test/relay.test.js`. |
| `webapp/` | **Web App** (Preact + Vite, German UI) with the mock box for development (`webapp/mock/`) and its contract tests (`webapp/test/`). |
| `test/host/` | Host tests (GoogleTest): the Box Core through events and fake ports, and the HTTP API against `api/contract.json`. |
| `partitions.csv` | 16 MB flash: NVS, two OTA slots (4 MB each), a spare LittleFS partition (unused). |
| `version.txt` | The firmware version the Web App shows; raise it for every release. |
| `scripts/` | Build and test commands, run inside the ESP-IDF Docker image. |

## Requirements

The repository has a submodule (cspot), needed only for the cspot
build variant: clone with `--recursive` or run
`git submodule update --init --recursive`.

Docker. Firmware and host tests run in the `espressif/idf:v5.5.1` image.
The Web App needs Node 22 with npm; without a local Node, the scripts use the
`node:22` Docker image.

## Test

```sh
scripts/test-host.sh
```

Builds the Box Core and the HTTP API for the host and runs the GoogleTest
suites (`ctest`): Box Core behaviour, the API contract
(`api/contract.json`) against the real HTTP API over the Box Core, and the
box's end of the link to the Spotify Bridge.

```sh
scripts/test-bridge.sh
```

Runs the Spotify Bridge's service against a simulated box and a simulated
Soloist. Needs Python 3.12 or newer with the package websockets
(`python3-websockets` in Debian); without it, the script puts one into
`build-bridge-venv/`.

```sh
scripts/test-bridge-chain.sh
```

Plays Contexts from the simulated Soloist through real PulseAudio, the bridge
service and the box's own link and buffer code, and compares what is heard
sample by sample (needs Docker; not in CI).

```sh
bridge/test1/run-tests.sh
```

Rehearses [Test 1](bridge/test1/README.md), the guided check of Soloist on the
Raspberry Pi, with a simulated Soloist and real PulseAudio in a container
(about 3.5 minutes).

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
`SANJA_MOCK_SPOTIFY=0 npm run dev` mocks a box built without Spotify,
`SANJA_MOCK_BRIDGE=1 npm run dev` one built for the Spotify Bridge (a Pairing
Code ending in 2, 3, 4 or 5 shows a problem, 6 a Soloist that expires soon, 7 an
expired one, any other works).

## Build

```sh
scripts/build-firmware.sh
```

It first builds the Web App (`scripts/build-webapp.sh`: `npm ci && npm run
build` in `webapp/`, which writes gzipped files to `webapp/dist`), because the
firmware build embeds `webapp/dist` in the app image. The firmware, Web App
included, lands in `build/sanja-box.bin`; `build/flash_args` lists everything
a USB flash writes. Set `SANJA_SKIP_WEBAPP=1` to reuse an existing
`webapp/dist`. Any `idf.py` arguments can be passed,
e.g. `scripts/build-firmware.sh menuconfig`. Options of the box (LED count,
maximum LED brightness, which the Web App's brightness is a percentage of)
are under "Sanja Box" in menuconfig.
After changing `sdkconfig.defaults`, delete `sdkconfig` so the build picks the
defaults up.

### Build variants

| Variant | Spotify | Needs | Image |
| --- | --- | --- | --- |
| `mp3` (default) | none, SD Folders only ([ADR 0004](docs/adr/0004-spotify-off-by-default.md)) | | about 1.2 MB |
| `cspot` | on the box itself through cspot | the cspot submodule and the receiver's client secret ([ADR 0003](docs/adr/0003-spotify-receiver-client-secret.md)) | about 1.9 MB |
| `bridge` | through the Spotify Bridge ([ADR 0005](docs/adr/0005-spotify-through-a-bridge-with-soloist.md)); complete, but built ahead of its hardware tests and unproven until they have passed | | about 1.4 MB |
| `bridge-tone` | as `bridge`, but it only plays a test tone, see [Testing the Wi-Fi](#testing-the-wi-fi) | | about 1.4 MB |

```sh
SANJA_VARIANT=bridge scripts/build-firmware.sh
```

builds a variant into `build-bridge/` with its own configuration in
`sdkconfig.bridge.local` (likewise for the others), so the variants can be
built side by side. Both are ignored by git. Pass `idf.py` arguments as above;
the client secret, for example, is set with
`SANJA_VARIANT=cspot scripts/build-firmware.sh menuconfig`. After changing
`sdkconfig.defaults`, delete the `sdkconfig.<variant>.local` files too.

Without `SANJA_VARIANT` the build uses `build/` and `sdkconfig` as described
above: MP3-only, unless Spotify is on in menuconfig ("Sanja Box" → "Spotify",
then the receiver: cspot or Spotify Bridge). An `sdkconfig` that only has
`CONFIG_SANJA_SPOTIFY=y` means cspot.

cspot generates protobuf code with nanopb; the first cspot build installs nanopb's
Python dependencies (protobuf 4, grpcio-tools for `protoc`) into
`build-pydeps/`, which needs internet once.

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

USB flashing is also the recovery path if an update ever fails (see below).

## Firmware update

In the Web App, section **Firmware** (below Einstellungen): choose `build/sanja-box.bin`
and tap "Firmware installieren". The box streams the file into its inactive
OTA slot, checks it, restarts into it (about 1.5 s after answering) and the
app reloads itself with the new Web App. Cards, Positions, Parent Accounts,
sessions and Wi-Fi networks live in NVS, which an update does not touch; a
Card that is playing is paused and its Position saved before the restart.

- The box rejects a file that is not a Sanja Box image (`not-firmware`), is
  larger than a slot (`too-large`), arrives incomplete (`incomplete`) or
  fails ESP-IDF's image verification (`broken`). In all these cases it keeps
  running the old firmware untouched.
- **Rollback.** A new image stays only once it has passed its self-check
  (NVS opens and the web server runs, so the Web App can update again) and
  then run 30 s without a reset. If the self-check fails, it marks itself
  invalid and restarts into the previous image; a crash or watchdog reset
  before it is confirmed makes the bootloader return to the previous image
  (`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`). The Web App then reports that
  the box runs the old version again. Powering off (long press, critical
  battery, auto-off) within those 30 s keeps an image that has passed its
  self-check, since waking from deep sleep boots afresh.
- **Testing the rollback.** Build an image with "Build a deliberately broken
  image (rollback test)" enabled under "Sanja Box" in menuconfig and install
  it from the Web App: the box must come back with the previous version.
- **Web App packaging.** The Web App is embedded in the app image
  (`components/web_app`), not stored in the LittleFS partition, because an
  OTA update writes only the app slot: in LittleFS the Web App would stay
  old while the API changed underneath it. One `.bin` updates both, and the
  build is the only place the pair is put together. The cost is about 10 KB
  of the 4 MB slot. The partition table itself cannot change through an
  update, so the (now unused) LittleFS partition stays in it.
- The version comes from `version.txt` and is shown in the Web App.

### USB recovery

If a box no longer answers in the Web App (e.g. an image that passed its
self-check but cannot join the Wi-Fi), flash it over USB as in
[Flash (USB)](#flash-usb). This writes the bootloader, the partition table,
the firmware to the first OTA slot and an empty OTA state, so the box boots
the flashed firmware whatever was in the other slot. NVS is not erased, so
Cards, Positions, accounts and networks are kept. Only if NVS itself is
broken, erase everything first (`python -m esptool --chip esp32 erase_flash`)
and set the box up again (first run).

Without the build tree, the three files plus `ota_data_initial.bin` from a
CI run (`sanja-box-firmware` artifact) are enough:
`python -m esptool --chip esp32 -b 460800 write_flash @flash_args` in the
folder that holds them.

## First-run setup

1. Switch on a freshly flashed box. With no Wi-Fi network saved, it opens the
   open access point **Sanja-Box**.
2. Join it from the iPhone. The captive-portal sheet opens the Web App
   (otherwise open `http://192.168.4.1`).
3. Create the first Parent Account (Elternkonto), then enter the home Wi-Fi.
4. The box joins it and the app says so. The access point closes a minute
   later. Back on the home Wi-Fi, open `http://sanja-box.local` and log in.

The setup access point closes after 10 minutes without a Parent using the
Web App (any request with a session, first run or logging in restarts the 10
minutes), also on a box with no network saved; Prev + Next held for 5 s open
it again.

A box with a saved network never opens the access point by itself, so SD
playback is undisturbed when no known network is in range. Every API call
except `GET /api/session`, logging in and first run needs a session, also
over the access point.

## Home-screen app

In Safari on the iPhone, open `http://sanja-box.local`, log in, then
Share → "Zum Home-Bildschirm". The app then opens full screen and stays logged
in for about a year. Its sections:

- **Jetzt**: the Card and track that play (read-only), and the battery level
  once the box has measured it.
- **Cards**: see [Cards](#cards).
- **Einstellungen**: volume, brightness and auto-off, Wi-Fi networks (up to 3; the box joins the strongest one
  in range), Spotify (see [Connecting Spotify](#connecting-spotify)) and
  Parent Accounts (Elternkonten). A logged-in Parent can add a
  second Parent Account with the same rights; the box has at most two.
  Networks and Parent Accounts can be deleted after a confirmation. Deleting
  the network the box is on moves it to another saved one; deleting the last
  one opens the setup access point as on a fresh box (it closes after 10
  minutes without a Parent using the Web App). Deleting a Parent
  Account ends its sessions at once (your own logs you out); the last one can
  only be removed by the button-combination reset.

Button combinations on the box (the ring flashes white when one takes effect):

| Hold | For | Does |
| --- | --- | --- |
| Prev + Next | 5 s | Opens the setup access point **Sanja-Box** for 10 minutes (without a Parent using the Web App), e.g. to add a network on the road, or again on a box without networks. |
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
| `DELETE /api/wifi/networks/{ssid}` | forgets a network (SSID percent-encoded); 204, 404 `not-found`. The box leaves it if on it; with none left, the setup access point opens |
| `GET /api/settings` | `{startVolume, speakerMaxVolume, headphoneMaxVolume, maxVolume, ledBrightness, autoOffMinutes, pauseOnCardRemoved, batteryPercent}`; volumes on the scale 0..`maxVolume`, brightness in %, `batteryPercent` is `null` until the battery was measured |
| `PUT /api/settings` | `{startVolume, speakerMaxVolume, headphoneMaxVolume, ledBrightness, autoOffMinutes, pauseOnCardRemoved?}` (whole numbers; `pauseOnCardRemoved` a boolean, unchanged when left out) changes the settings and answers like `GET`; `invalid` unless limits are 1..30, the start volume is 1..both limits, brightness 1..100 and auto-off 0..240 |
| `GET /api/spotify` | `{clientId, connection, redirectUri}`; `connection` is `not-configured`, `not-connected` or `connected` |
| `PUT /api/spotify/client-id` | `{clientId}` (32 hex digits) sets the Client ID of the Parent's Spotify app; another one disconnects |
| `POST /api/spotify/authorize` | `{boxUrl?}` (e.g. `http://sanja-box.local`) returns `{url}`, the Spotify authorization page to open |
| `GET /api/spotify/callback?code&state` | from the relay page, no session: the state authenticates it; redirects to `/?spotify=connected`, `wrong-state`, `denied` or `failed` |
| `DELETE /api/spotify` | "Trennen": forgets the tokens, keeps the Client ID |
| `GET /api/spotify/token` | `{accessToken}`: a short-lived access token, so the Web App can look up a Context's name at Spotify; 409 `not-connected`, 503 `unreachable` |
| `GET /api/cards` | `{cards: [{uid, name, content, missing}]}` in the order they were added; `content` is `{type: "sd-folder", path}` or `{type: "spotify", uri, name}` (`uri` is `spotify:playlist:…`, `spotify:album:…` or `spotify:show:…`; `name` is the Context's name at Spotify, may be empty); `missing`: the SD Folder is gone or has no MP3s |
| `PUT /api/cards/{uid}` | `{name, content}` assigns, renames or reassigns a Card (201 new, 200 changed); new Content discards the Position; at most 100 Cards |
| `DELETE /api/cards/{uid}` | forgets the Card and its Position |
| `GET /api/cards/learning` | `{state}`: `off`, `waiting`, or `placed` with `uid` and `name` (`null` for a new Card) |
| `POST /api/cards/learning` | "Card hinzufügen": the next placed Card is held without playing (ends when that Card is saved, on `DELETE`, or after 5 minutes) |
| `DELETE /api/cards/learning` | stops learning |
| `GET /api/cards/export` | `{format: "sanja-box-cards", version: 1, cards: [{uid, name, content}]}` |
| `POST /api/cards/import` | an export; adds its Cards and replaces those with the same UID, all or nothing; `{imported}` |
| `GET /api/sd/folders` | `{folders: [{path}]}`: the folders with MP3 files, for the Card's folder picker |
| `GET /api/sd` | `{folders: [{name, tracks}], freeBytes}`: the SD section, all folders at the SD root in file-name order |
| `POST /api/sd/folders` | `{name}` creates an SD Folder |
| `GET /api/sd/folders/{folder}` | `{name, files: [{name}]}`: its visible files in file-name order |
| `DELETE /api/sd/folders/{folder}` | deletes the folder with everything in it |
| `PUT /api/sd/folders/{folder}/files/{file}` | uploads one MP3; the body is the raw file |
| `DELETE /api/sd/folders/{folder}/files/{file}` | deletes a file |
| `GET /api/firmware` | `{version}` of the running firmware |
| `POST /api/firmware` | raw body = the firmware image (`application/octet-stream`, streamed, not multipart); `202 {version}` of the new image, then the box restarts |
| `GET /api/parents` | `{parents: [{name}]}`, oldest first |
| `POST /api/parents` | `{name, password}` adds a Parent Account with the same rights (at most 2) |
| `DELETE /api/parents/{name}` | deletes a Parent Account (name percent-encoded) and ends its sessions; 204 (clears the cookie if it was one's own), 404 `not-found`, 409 `last-parent` |
| `GET /api/status` | "Jetzt": `{state, card, track, battery}`; `state` is `stopped`, `playing` or `paused`; `card` is `{name}` and `track` is `{name, number, count, elapsedMs, durationMs}`, both `null` when stopped; `battery` is `null` until the box has measured it, then `{percent}` |

Errors are `{error: "<code>"}` with `invalid`, `not-firmware` and `incomplete`
(400), `wrong-credentials` and `unauthorized` (401), `not-found` (404),
`already-set-up`, `full`, `name-taken`, `not-configured`, `not-connected`,
`exists` and `restarting` (409), `too-large` (413), `broken` (422), `failed`
and `sd-error` (500), `unreachable` (503) and `no-space` (507).
A UID is upper-case hex without separators, e.g. `04A1B2C3D4E580`.

### SD Folders

The SD section manages the folders at the SD card's root (`GET /api/sd`);
folders nested deeper, e.g. copied on a PC, are deleted with their root
folder. `GET /api/sd/folders` lists the folders a Card can play, nested ones
included, by path. `{folder}` and `{file}` are percent-encoded names.

Names are 1 to 64 (folders) or 120 (files) bytes of UTF-8, not hidden
(`.name`), without `/ \ : * ? " < > |`, and do not end in a space or dot. Uploads take MP3s only and never replace a file, and FAT ignores
case, so `01.MP3` counts as `01.mp3`. Renaming and moving are not offered.

Uploads are one request per file, raw body, without multipart, streamed like
firmware uploads: the HTTP API accepts the upload on its name and size under
the core lock, then the body streams onto the SD card outside it, so the box
keeps playing. It goes to a hidden `.<name>.part` file in 8 KB pieces and is
renamed once complete, so a broken upload leaves no track behind; an upload
larger than the free space is rejected before anything is written.
Deleting files or the folder of the Card that is playing stops playback
first; the Card continues at its Position when placed again. A Card whose SD
Folder is gone or holds no MP3 shows as `missing` in `GET /api/cards` and
plays nothing.

## Connecting Spotify

Only in the build variants with Spotify (see [Build variants](#build-variants)); in the MP3-only one the
`/api/spotify` resources answer 404 and the Web App hides Spotify.

The Child's Spotify Account is connected with Authorization Code + PKCE
(ADR 0002). Spotify only redirects to HTTPS, so the redirect URI is a static
relay page on GitHub Pages that forwards code and state to the box by
navigating the browser to `http://<box>/api/spotify/callback`. The box puts
its own address into the state (`<random>.<base64url(origin)>`); the relay
accepts only `http://*.local` or private IPv4 addresses and otherwise uses
`http://sanja-box.local`. The box keeps the verifier and the state (single
use, ten minutes) in RAM and the Client ID and refresh token in NVS.

One-time repository setting: **Settings → Pages → Build and deployment →
Source: GitHub Actions**. The `Pages` workflow then publishes `pages/` on
every push to `main` that changes it (or run it by hand), at
`https://stefan-sbg.github.io/sanja-box/callback/`. A fork changes the URI in
menuconfig ("Sanja Box" → Spotify redirect URI); the Web App shows the URI
the box uses.

In the Web App (Spotify section), the guide walks the Parent through it:
create an app at developer.spotify.com/dashboard (Web API, redirect URI
exactly as shown, with the trailing slash), add the Child's account under
"User Management" (development mode, at most 5 users), enter the Client ID,
tap "Verbinden" and log in with the Child's account. On iPhone the Spotify
login opens in a browser window apart from the home-screen app; the result
page there needs no session, and the app refreshes its status when it is
back in front.

## Cards

In the Web App, "Card hinzufügen" makes the box wait for a Card: place the
new Card on the box (it flashes green and does not play), then give it a name
and pick its SD Folder. From then on it plays when placed. A Card can be
renamed, given another folder (it then starts from the beginning) or deleted.
"Cards exportieren" saves all Cards to a file; "Cards importieren" adds them
back, e.g. after a reset.

The SD card must be FAT32. An SD Folder is any folder with MP3 files, up to
four levels below the root, e.g. `/Bobo` or `/Hörspiele/Sams`.

## Spotify Cards

Only in the build variants with Spotify. In the MP3-only one, a Card cannot be
assigned a Spotify Context; Spotify Cards from an import are kept and flash
red. How it works, further down, describes the cspot variant; for the other one
see [Spotify Bridge](#spotify-bridge).

A Card plays a Spotify playlist, album or show (a Spotify Context) on the box
itself, with the Child's Spotify Account (Premium). In the Web App, pick
"eine Playlist, ein Album oder einen Podcast von Spotify" and paste the share
link ("Teilen" → "Link kopieren"); the Web App looks up and shows the
Context's name. Placing the Card starts the Context on the box from the
Card's Position, in its original order (no shuffle, no repeat); removing it
pauses. Buttons, volume, the progress ring and the Position work as for SD
Folders. Without Wi-Fi or a connected Spotify Account the Card flashes red;
SD Cards still play. Only in the first minute after switching the box on, while
Wi-Fi and the Spotify Bridge are still coming up, a Spotify Card waits instead:
it flashes green, the ring breathes green, and the Context starts by itself as
soon as it can. Taking the Card off cancels that; after the minute it flashes
red.

When another device (a tablet, a phone) starts playing on the Child's
Spotify Account while the box has a Context, the box keeps the Position,
pauses and the ring breathes purple. The buttons then leave the other device
alone; placing the Card again (remove it first if it is still on the box)
starts the Context on the box at the kept Position and takes playback back.

How it works: the box is its own Spotify Connect device through
[cspot](https://github.com/philippe44/cspot) (ADR 0001). The Child's Spotify
app pairs with it **once**: on the same Wi-Fi, open Spotify, tap the devices
icon and choose "Sanja Box" (ZeroConf: mDNS `_spotify-connect._tcp` and
`/spotify_info` on the box's web server, no login). The box keeps the login
in NVS and logs in by itself from then on. Placing a Card makes sure the
receiver is logged in, looks the box up in `GET /me/player/devices` by name,
then `PUT /me/player/play` with the context URI, the track offset and the
position, and turns shuffle and repeat off. These Web API calls run in their
own task, so the box never waits for Spotify.

cspot fetches audio with an access token from the client credentials of the
Parent's Spotify developer app: set its "Spotify developer app Client Secret"
under "Sanja Box" in menuconfig. The secret stays on your machine and the
box (never in the repository, the API or the log), but a firmware image you
build contains it in plain text, so do not share your `.bin` files
([ADR 0003](docs/adr/0003-spotify-receiver-client-secret.md)).

Not verified on hardware yet (ticket #17): that cspot plays audio with
today's Spotify, the track index of a Context as cspot reports it, the
episode order of shows, and that cspot reports a takeover by another device
(its `DISC` event) and plays again once the Card restarts the Context.

## Spotify Bridge

Only in the `bridge` build variant
([ADR 0005](docs/adr/0005-spotify-through-a-bridge-with-soloist.md)): the box
and the bridge pair and stay connected, and Spotify Cards play, with Next and
Previous. There is also a test tone.

**Unproven so far:** all of it was built ahead, against a simulated Soloist and
a simulated box, because the Raspberry Pi arrives later. The default firmware
stays MP3-only until the two hardware tests of ADR 0005 and the hardware
acceptance have passed.

If the sound stays away for 10 s, whatever the reason, the box pauses, keeps its
Position and flashes red. It does not go on by itself; Play or placing the Card
again starts the Context there, Next and Previous do nothing until then. Shorter gaps close by themselves, and if
Soloist hangs, the bridge sets it going again once.

### Installing the bridge

You need a Raspberry Pi 5 that does nothing else, with a fresh Raspberry Pi OS
Lite (64-bit, Trixie), internet access and preferably a network cable (use only
one network connection: cable or Wi-Fi). Older versions of Raspberry Pi OS do
not work. You also need the Child's Spotify Account (Premium). Get this
repository onto the Pi, as a clone or as an archive from GitHub ("Code" →
"Download ZIP"), and run in its directory:

```sh
sudo bash bridge/install.sh
```

The script speaks German. It

1. says that using Soloist means accepting Spotify's terms, and asks;
2. installs PulseAudio, Avahi and the bridge service, and downloads Soloist from
   Spotify (it is never part of this repository: Spotify forbids passing it on);
3. asks for the Soloist API key, which a Parent creates in
   [Spotify's dashboard](https://developer.spotify.com/dashboard/soloist). It
   is not shown while it is entered, and only the service can read it;
4. offers to connect the bridge with the Child's Spotify Account: choose "Sanja
   Box" in the Spotify app of a phone in the same Wi-Fi;
5. shows the Pairing Code, which a Parent enters in the Web App under
   Einstellungen → Spotify.

From then on everything starts by itself, also after a power cut. Run the script
again (from a newer copy of this repository, if there is one) to repair or
update the bridge and Soloist; the Pairing Code, the key and the login stay. A
newer Soloist is tried first then, as in every update (see below).
Afterwards there is one command:

| Command | |
| --- | --- |
| `sudo sanja-bridge status` | shows whether everything runs |
| `sudo sanja-bridge code` | shows the Pairing Code again |
| `sudo sanja-bridge spotify` | connects the bridge with the Child's Spotify Account; for up to 10 minutes nothing else runs on the bridge |
| `sudo sanja-bridge key` | stores a new Soloist API key |
| `sudo sanja-bridge update` | gets the newest Soloist now, unless something plays |
| `sudo sanja-bridge uninstall` | removes the bridge; asks before it deletes the Pairing Code, the key and the login |

Three systemd units run as the user `sanja-bridge` without any privileges:
`sanja-pulseaudio` (the sound output), `sanja-soloist` and `sanja-bridge` (the
service below). `sudo journalctl -u 'sanja-*'` shows what they log.

A build of Soloist expires 90 days after its build date. So every Sunday night
between 3 and 4 `sanja-soloist-update`, the only part that runs as root,
downloads the newest one from Spotify. While something plays, or has played in
the last five minutes, it waits, until 6 at the latest. The new build has to
start and be logged in; otherwise, and after a power cut in the middle, the old
one returns with the key and the login as they were. `sudo sanja-bridge status`
shows how the last update went. If it keeps failing, the Web App warns from 14
days before the expiry. The bridge has to be on at that time: an update that was
missed is not made up for by day.

`scripts/test-install-bridge.sh` checks all this in a Debian container with
systemd and a stand-in for Soloist (needs Docker and internet access, starts a
privileged container, takes about four minutes). It plays Spotify's download
server itself, so the update is tested over real HTTPS.

### Running the service by hand

The service runs on Linux with Python 3.12 or newer and Avahi, which announces
it in the home network (`avahi-daemon` and `avahi-utils`):

```sh
cd bridge
python3 -m sanja_bridge serve
```

Like this it only has the test tone. For Spotify it also needs the package
websockets, Soloist's WebSocket API and the pipe that PulseAudio puts Soloist's
sound into (`bridge/system/bridge.pa`): `--soloist-api ws://127.0.0.1:24726
--sound PIPE`.

The first start makes up the Pairing Code and shows it if it runs in a
terminal; `python3 -m sanja_bridge code` shows it again. A Parent enters it in
the Web App under Einstellungen → Spotify. The box finds the bridge by itself
and connects again after either was restarted. The code is kept in
`~/.local/state/sanja-bridge/pairing-code` (or `--state-dir`); delete that file
and restart the service to get a new one.

The service listens on TCP port 24725 (`--port`), IPv4 only, and serves only
addresses of private networks. The link is authenticated but not encrypted;
[docs/bridge-link.md](docs/bridge-link.md) describes it.

### Testing the Wi-Fi

Shows whether the Wi-Fi carries the sound at some place in the house, without
Spotify (test 2 of [ADR 0005](docs/adr/0005-spotify-through-a-bridge-with-soloist.md)).
No serial cable is needed:

1. Build with `SANJA_VARIANT=bridge-tone scripts/build-firmware.sh` and install
   `build-bridge-tone/sanja-box.bin` in the Web App under Firmware.
2. Pair the box with an installed bridge; its log is
   `sudo journalctl -u sanja-bridge`. Or run the service by hand and keep the
   log: `python3 -m sanja_bridge serve 2>&1 | tee tone.log`.
3. Put the box where the Wi-Fi is worst and leave it for 30 minutes. It plays
   the tone by itself as soon as it is connected and does not switch itself off
   when idle. The tone changes its pitch every minute; the encoder sets
   the volume, Play/Pause pauses.

Every 10 s the log gets a line with the lowest buffer level, the signal and the
dropouts since the box was switched on. `grep DROPOUT` finds the
dropouts; the test is passed if there is none and the box did not have to
connect again (`box connected`). After 30 minutes the tone starts over.
Afterwards install the usual firmware the same way.

## Licence

The firmware can include cspot (in the cspot build variant), which is GPL-3.0-or-later, so the Sanja Box as
a whole is licensed under the GNU General Public License v3 (see
[LICENSE](LICENSE)). Whoever gets a firmware image must be able to get its
source. Vendored and fetched components keep their own licences (minimp3:
CC0; ESP-IDF and the component registry libraries: Apache-2.0 or MIT).

## CI

`.github/workflows/ci.yml` runs the Web App contract tests and build (Node 22),
the Spotify Bridge service's tests (Python 3.13), and the host tests and the
firmware build in the same `espressif/idf:v5.5.1`
image. Two more firmware jobs build the variants `cspot` (with the submodule)
and `bridge` (without it) so that code keeps compiling; their images are not
kept. The firmware jobs use the Web App built by the first job.
