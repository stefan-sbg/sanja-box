// Spotify relay (ADR 0002). Spotify only redirects to HTTPS, the box only
// speaks HTTP on the home network, so Spotify redirects here and this page
// forwards its answer to the box by navigating the browser there. Nothing is
// sent anywhere else; the box holds the PKCE verifier, so the code alone is
// useless.
//
// The box puts its own address into the state: "<random>.<base64url(origin)>".
// Only plain http origins on the local network are accepted, so this page
// can never send a code to the internet; otherwise it uses sanja-box.local.

export const DEFAULT_BOX = 'http://sanja-box.local';

function isPrivateIPv4(host) {
  const parts = host.split('.');
  if (parts.length !== 4 || !parts.every((p) => /^\d{1,3}$/.test(p) && Number(p) <= 255)) return false;
  const [a, b] = parts.map(Number);
  return a === 10 || (a === 172 && b >= 16 && b <= 31) || (a === 192 && b === 168);
}

function isLocalHost(host) {
  return /^[a-z0-9-]+(\.[a-z0-9-]+)*\.local$/i.test(host) || isPrivateIPv4(host);
}

function decodeBase64Url(text) {
  const base64 = text.replace(/-/g, '+').replace(/_/g, '/');
  return atob(base64.padEnd(base64.length + ((4 - (base64.length % 4)) % 4), '='));
}

// The box origin named in the state, if it is one the relay may go to.
function boxOrigin(state) {
  const dot = state.indexOf('.');
  if (dot < 0) return DEFAULT_BOX;
  try {
    const origin = decodeBase64Url(state.slice(dot + 1));
    const url = new URL(origin);
    if (url.protocol !== 'http:' || url.origin !== origin || !isLocalHost(url.hostname)) return DEFAULT_BOX;
    return origin;
  } catch {
    return DEFAULT_BOX;
  }
}

// Where to send the browser for the query string Spotify redirected with
// (location.search), or null if this is not an answer from Spotify.
export function boxCallbackUrl(search) {
  const params = new URLSearchParams(search);
  const state = params.get('state');
  const code = params.get('code');
  const error = params.get('error');
  if (!state || (!code && !error)) return null;

  const forward = new URLSearchParams();
  if (code) forward.set('code', code);
  if (error) forward.set('error', error);
  forward.set('state', state);
  return `${boxOrigin(state)}/api/spotify/callback?${forward}`;
}
