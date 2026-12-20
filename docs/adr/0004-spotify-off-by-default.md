# Spotify is off by default; the box plays SD Folders only

Spotify refuses audio keys to unofficial Spotify Connect receivers such as cspot for accounts created after about 2024 (librespot #1649, cspot #185). The Child's account is such an account: the hardware test on 2026-12-06 paired, started Contexts and then failed every track with "Failed to get audio key". In November 2026 an apparently official reply from Spotify said these devices are being phased out for security reasons, so no fix is expected. We ship v1 with MP3s from SD only. Spotify sits behind the build switch `CONFIG_SANJA_SPOTIFY` ("Sanja Box" → Spotify in menuconfig, or `sdkconfig.spotify`), which is off by default. We keep the code rather than delete it so it can return if Spotify or cspot changes.

This narrows ADR 0001: ESP-IDF stays, but on-device Spotify is no longer what the default firmware does.

## Consequences

- Without the switch the firmware neither builds nor links cspot or the Spotify adapters, needs neither the cspot submodule nor the receiver's client secret (ADR 0003), and is about 0.6 MB smaller.
- The Box Core runs without Spotify ports: the HTTP API answers 404 for `/api/spotify*`, a Card cannot be assigned a Spotify Context, and Spotify Cards from an import are kept but flash red when placed. The Web App hides Spotify when `/api/spotify` answers 404.
- CI builds both variants, so the Spotify code keeps compiling, and the contract covers both.
