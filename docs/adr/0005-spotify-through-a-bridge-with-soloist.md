# Spotify comes through a Spotify Bridge running Soloist

Spotify refuses audio keys to cspot for the Child's account (ADR 0004), but since August 2026 it offers Soloist, an official headless Spotify Connect client. Soloist does not run on the ESP32: it needs Linux with PipeWire or PulseAudio. As an interim solution a Raspberry Pi 5 at home, the Spotify Bridge, runs Soloist and streams its sound over Wi-Fi to the box. The box still decides what plays: Cards, Position, volume, buttons, the Web App and starting a Context through the Web API stay on the box, and the bridge only takes cspot's place as the receiver. A small service on the bridge stands between the two, because Soloist's WebSocket API has no authentication and is meant for the loopback address.

This narrows ADR 0001: the sound still comes out of the box, but for Spotify Contexts the box is no longer self-contained. SD Folders do not depend on the bridge.

Status: accepted, but conditional on two tests with the real hardware. First, on the Pi alone: pairing with the Child's account (others report `session_access_denied`, spotify/soloist#41), starting Contexts at a track and offset, capturing the sound, skipping. Second, with the box: 30 minutes of sound at the worst Wi-Fi spot in the house. If pairing fails, we drop this.

The implementation was meant to follow the tests. It was built ahead of them, against a simulated Soloist and a simulated box, because the Raspberry Pi arrives later. So it is complete but unproven, and what the tests show may still change it. The default firmware stays MP3-only until both tests and the hardware acceptance have passed.

## Considered Options

- **Bridge owns the Spotify logic**, the box only reports Cards and buttons: would move logic that is already built and tested, and make the bridge harder to remove again.
- **Exposing Soloist's WebSocket API to the network**, without a service of our own: no authentication, and the sound needs a service anyway.
- **Compressed audio**: needs less Wi-Fi throughput, but costs decoding on the ESP32. We start with uncompressed 16-bit/44.1 kHz stereo (about 1.4 Mbit/s) and about 2 s of buffer, and compress only if the second test fails.

## Consequences

- Spotify Cards play only at home while the bridge runs; elsewhere they flash red.
- The box plays only what a Card started. Music sent to the bridge from a Spotify app, and what Spotify's Autoplay appends to a Context, stays silent.
- The bridge is paired with exactly one box, with a code the Parent enters in the Web App.
- Digital silence is how a hanging Soloist is noticed: after 5 s the bridge sets it going again, and after 10 s without sound the box pauses. So a Track with true silence of more than about 15 s may pause although nothing is wrong; Play goes on. We accept that as rare.
- Soloist builds expire after 90 days, so the bridge updates Soloist by itself. The downloads are not signed (spotify/soloist#31): we trust HTTPS.
- Soloist is a third build variant next to MP3-only and cspot, which stays switched off (ADR 0004). It needs neither cspot nor the receiver's client secret (ADR 0003). Once accepted on the hardware it becomes the default build; without a paired bridge it behaves like the MP3-only one.
- Spotify's documentation does not say whether Soloist's sound may be sent on to another device of one's own. Its developer policy rules out capturing streams and products aimed at children. This stays a private, non-commercial setup that stores no audio.
