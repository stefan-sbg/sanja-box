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
Holding the encoder button for two seconds powers the box off (deep sleep,
the Position is saved first); pressing it wakes the box. After 10 minutes
without playback the box powers off by itself. A tap on the encoder shows the
battery level on the ring; a low battery (3.05 V, LiFePO4) blinks the ring
orange once a minute, a critical one (2.90 V) saves the Position and powers
off. The battery voltage correction is in menuconfig.
These defaults live in
[components/box_core/include/box_core/settings.hpp](components/box_core/include/box_core/settings.hpp)
until the Web App sets them. Encoder direction and counts per detent are in
menuconfig ("Sanja Box").

## Layout

| Path | What |
| --- | --- |
| `components/box_core/` | **Box Core**: all behaviour, no ESP-IDF dependencies. Events in (`handle(Event)`), commands out through ports (`include/box_core/ports.hpp`). |
| `main/` | Firmware: thin hardware adapters (RC522, LED ring, PCA9555 port expander, headphone detection, rotary encoder, SD card, MP3 audio player and audio output) and the task that feeds events to the core. |
| `components/minimp3/` | [minimp3](https://github.com/lieff/minimp3) MP3 decoder (CC0), vendored unchanged. |
| `test/host/` | Host unit tests (GoogleTest) that drive the Box Core through events and assert on fake ports. |
| `partitions.csv` | 16 MB flash: NVS, two OTA slots (4 MB each), LittleFS. |
| `scripts/` | Build and test commands, run inside the ESP-IDF Docker image. |

## Requirements

Only Docker. Everything runs in the `espressif/idf:v5.5.1` image; nothing is
installed locally.

## Test

```sh
scripts/test-host.sh
```

Builds the Box Core for the host and runs the GoogleTest suite (`ctest`).

## Build

```sh
scripts/build-firmware.sh
```

The image lands in `build/sanja-box.bin`. Any `idf.py` arguments can be passed,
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

## Adding a known Card (for now)

1. Flash and open the serial monitor.
2. Place the Card. The log shows `Card placed: 04 A1 B2 ...`.
3. Add the UID and its SD Folder to `main/seed_cards.hpp`, rebuild and flash.

The SD card must be FAT32. An SD Folder path is absolute from the SD root,
e.g. `SdFolder{"/Bobo"}` for the folder `Bobo` on the card.

## CI

`.github/workflows/ci.yml` runs the host tests and the firmware build in the
same `espressif/idf:v5.5.1` image.
