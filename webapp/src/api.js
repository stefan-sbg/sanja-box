// Client for the box's HTTP API (contract: api/contract.json). The session
// is an HttpOnly cookie, so the app never handles the token itself.

export class ApiError extends Error {
  constructor(status, code) {
    super(code ?? `HTTP ${status}`);
    this.status = status;
    this.code = code;
  }
}

async function call(method, path, body) {
  const response = await fetch(path, {
    method,
    credentials: 'same-origin',
    headers: body === undefined ? {} : { 'Content-Type': 'application/json' },
    body: body === undefined ? undefined : JSON.stringify(body),
  });
  const data = response.status === 204 ? undefined : await response.json().catch(() => undefined);
  if (!response.ok) throw new ApiError(response.status, data?.error);
  return data;
}

export const api = {
  session: () => call('GET', '/api/session'),
  firstRun: (name, password) => call('POST', '/api/session/first-run', { name, password }),
  login: (name, password) => call('POST', '/api/session', { name, password }),
  logout: () => call('DELETE', '/api/session'),
  wifi: () => call('GET', '/api/wifi'),
  addNetwork: (ssid, password) => call('POST', '/api/wifi/networks', { ssid, password }),
  spotify: () => call('GET', '/api/spotify'),
  setSpotifyClientId: (clientId) => call('PUT', '/api/spotify/client-id', { clientId }),
  // The Spotify authorization page; boxUrl is where the relay page returns to.
  authorizeSpotify: (boxUrl) => call('POST', '/api/spotify/authorize', { boxUrl }),
  disconnectSpotify: () => call('DELETE', '/api/spotify'),
};
