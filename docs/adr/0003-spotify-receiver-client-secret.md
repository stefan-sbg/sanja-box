# The Spotify Connect receiver uses the developer app's client secret

cspot (philippe44's fork) fetches audio with an access token it obtains through the client credentials flow, which needs the Client Secret of the Parent's Spotify developer app, although the Parent's authorization (ADR 0002) uses PKCE and needs none. The secret is set locally in menuconfig, never committed (sdkconfig is ignored) and never exposed through the HTTP API or the log; the box uses it with the Client ID the Parent entered in the Web App.

## Consequences

- A locally built firmware image (`.bin`) contains the secret in plain text, so it must not be shared or published; anyone who builds their own box sets their own secret.
