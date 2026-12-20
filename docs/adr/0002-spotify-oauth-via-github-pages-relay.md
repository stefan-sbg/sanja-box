# Spotify OAuth via a static relay page on GitHub Pages

The Web App is served by the box over plain HTTP at `sanja-box.local`, but Spotify only accepts HTTPS or loopback redirect URIs. The registered redirect URI is therefore a static page on this repo's GitHub Pages, which runs in the Parent's browser and only forwards the authorization code to the box on the local network; GitHub never talks to the box. The box holds the PKCE verifier, so a leaked code is useless.

## Considered Options

- **HTTPS on the box with a self-signed certificate**: certificate warning on the phone, and the TLS server competes with cspot for RAM.
- **One-time laptop script with a loopback redirect**, pasting the refresh token: works, but needs a computer and is clumsy.

## Deviation

The authorization needs no client secret, but the Spotify Connect receiver does: cspot fetches audio with the developer app's client credentials ([ADR 0003](0003-spotify-receiver-client-secret.md)).
