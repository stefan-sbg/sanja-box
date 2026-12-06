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
  deleteNetwork: (ssid) => call('DELETE', `/api/wifi/networks/${encodeURIComponent(ssid)}`),
  parents: () => call('GET', '/api/parents'),
  addParent: (name, password) => call('POST', '/api/parents', { name, password }),
  deleteParent: (name) => call('DELETE', `/api/parents/${encodeURIComponent(name)}`),
  status: () => call('GET', '/api/status'),
  firmware: () => call('GET', '/api/firmware'),
  uploadFirmware,
  settings: () => call('GET', '/api/settings'),
  saveSettings: (settings) => call('PUT', '/api/settings', settings),
  spotify: () => call('GET', '/api/spotify'),
  setSpotifyClientId: (clientId) => call('PUT', '/api/spotify/client-id', { clientId }),
  // The Spotify authorization page; boxUrl is where the relay page returns to.
  authorizeSpotify: (boxUrl) => call('POST', '/api/spotify/authorize', { boxUrl }),
  disconnectSpotify: () => call('DELETE', '/api/spotify'),
  cards: () => call('GET', '/api/cards'),
  // content: { type: 'sd-folder', path }
  saveCard: (uid, name, content) => call('PUT', `/api/cards/${encodeURIComponent(uid)}`, { name, content }),
  deleteCard: (uid) => call('DELETE', `/api/cards/${encodeURIComponent(uid)}`),
  learning: () => call('GET', '/api/cards/learning'),
  startLearning: () => call('POST', '/api/cards/learning'),
  stopLearning: () => call('DELETE', '/api/cards/learning'),
  exportCards: () => call('GET', '/api/cards/export'),
  importCards: (data) => call('POST', '/api/cards/import', data),
  sdFolders: () => call('GET', '/api/sd/folders'),
};

// Sends a firmware image (.bin) as the raw request body, so the box can
// stream it into flash. XHR rather than fetch, because only XHR reports
// upload progress. onProgress gets 0..1.
function uploadFirmware(file, onProgress) {
  return new Promise((resolve, reject) => {
    const xhr = new XMLHttpRequest();
    xhr.open('POST', '/api/firmware');
    xhr.withCredentials = true;
    xhr.setRequestHeader('Content-Type', 'application/octet-stream');
    xhr.upload.onprogress = (e) => {
      if (e.lengthComputable) onProgress?.(e.loaded / e.total);
    };
    xhr.onload = () => {
      let data;
      try {
        data = JSON.parse(xhr.responseText);
      } catch {
        data = undefined;
      }
      if (xhr.status >= 200 && xhr.status < 300) resolve(data);
      else reject(new ApiError(xhr.status, data?.error));
    };
    xhr.onerror = () => reject(new ApiError(0, 'network'));
    xhr.send(file);
  });
}
