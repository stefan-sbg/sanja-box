# ESP-IDF with cspot for on-device Spotify playback

Spotify Contents play on the box itself, not on another Spotify Connect device it remote-controls, so the box works as a self-contained player. The only Spotify Connect receiver for the ESP32 is cspot, and it requires ESP-IDF. So the firmware is written in C++ on plain ESP-IDF rather than Arduino, which is what upstream ESPuino uses. Starting a Spotify Context still needs the Spotify Web API (OAuth, `PUT /me/player/play` targeting the box), and it requires Spotify Premium.

## Considered Options

- **Box as remote control** (Web API only, audio on another Connect device): much simpler, but the sound would not come from the box.
- **Arduino / Arduino-as-IDF-component**: would allow reusing ESPuino code, but it does not fit cspot's ESP-IDF build.

## Consequences

- cspot is licensed GPL-3.0-or-later, so the firmware as a whole is GPLv3
  (LICENSE at the repository root). Anyone who receives a firmware image is
  entitled to its source; closed-source components (e.g. Espressif's
  `esp_audio_codec` blobs) and GPL-incompatible ones (libhelix, RPSL) cannot
  be linked in. cspot's helper library bell has parts without a licence
  statement (feelfreelinux/cspot#184), which matters only if binaries are
  published.
- cspot comes from philippe44's maintained fork as a git submodule pinned to
  a commit (`third_party/cspot`); updating it is a deliberate bump.
