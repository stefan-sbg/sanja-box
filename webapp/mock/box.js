// Mock of the box's HTTP API for Web App development. It keeps its state in
// memory and follows the same contract as the box (api/contract.json,
// checked by test/contract.test.js). Keep its rules in step with the
// Box Core: when the contract changes, both sides change.

const COOKIE_ATTRIBUTES = '; Path=/; Max-Age=31536000; HttpOnly; SameSite=Strict';
const CLEAR_COOKIE = 'session=; Path=/; Max-Age=0; HttpOnly; SameSite=Strict';
const MAX_NETWORKS = 3;
export const SPOTIFY_REDIRECT_URI = 'https://stefan-sbg.github.io/sanja-box/callback/';
const SPOTIFY_SCOPES =
  'user-read-playback-state user-modify-playback-state playlist-read-private playlist-read-collaborative';

const json = (status, body) => ({ status, body });
const error = (status, code) => json(status, { error: code });

function sessionToken(cookie) {
  for (const pair of (cookie ?? '').split(';')) {
    const [name, ...value] = pair.trim().split('=');
    if (name === 'session') return value.join('=');
  }
  return '';
}

function parseObject(body) {
  try {
    const parsed = JSON.parse(body);
    return parsed !== null && typeof parsed === 'object' && !Array.isArray(parsed) ? parsed : null;
  } catch {
    return null;
  }
}

const isString = (value) => typeof value === 'string';
const validAccount = (name, password) =>
  name.length >= 1 && name.length <= 32 && password.length >= 8 && password.length <= 64;
const validNetwork = (ssid, password) =>
  ssid.length >= 1 && ssid.length <= 32 && (password.length === 0 || (password.length >= 8 && password.length <= 63));
const validClientId = (clientId) => /^[0-9a-fA-F]{32}$/.test(clientId);
// A plain http origin the relay page can return to, as the Box Core accepts it.
const validBoxUrl = (url) => url.length <= 64 && /^http:\/\/[A-Za-z0-9.-]+(:[0-9]{1,5})?$/.test(url);
const base64Url = (text) => Buffer.from(text).toString('base64url');
const redirect = (location) => ({ status: 302, location });

function queryParam(path, name) {
  const query = path.includes('?') ? path.slice(path.indexOf('?') + 1) : '';
  return new URLSearchParams(query).get(name) ?? '';
}

export function createMockBox() {
  const accounts = []; // { name, password }
  const sessions = new Map(); // token -> parent name
  const networks = []; // { ssid, password }
  let state = 'not-configured';
  let accessPoint = true;
  let nextToken = 1;
  const spotify = { clientId: '', connected: false, pending: null }; // pending: { state }

  const spotifyStatus = () =>
    json(200, {
      clientId: spotify.clientId,
      connection: spotify.connected ? 'connected' : spotify.clientId ? 'not-connected' : 'not-configured',
      redirectUri: SPOTIFY_REDIRECT_URI,
    });

  function startSession(status, name) {
    const token = `mock-${nextToken++}-${Math.random().toString(16).slice(2)}`;
    sessions.set(token, name);
    return { status, body: { parent: name }, setCookie: `session=${token}${COOKIE_ATTRIBUTES}` };
  }

  // Public routes: session state, login and first run.
  const publicRoutes = {
    'GET /api/session': ({ parent }) => {
      const body = { firstRun: accounts.length === 0, loggedIn: parent !== undefined };
      if (parent !== undefined) body.parent = parent;
      return json(200, body);
    },
    'POST /api/session': ({ body }) => {
      const input = parseObject(body);
      if (!input || !isString(input.name) || !isString(input.password)) return error(400, 'invalid');
      const account = accounts.find((a) => a.name === input.name && a.password === input.password);
      return account ? startSession(200, account.name) : error(401, 'wrong-credentials');
    },
    'POST /api/session/first-run': ({ body }) => {
      if (accounts.length > 0) return error(409, 'already-set-up');
      const input = parseObject(body);
      if (!input || !isString(input.name) || !isString(input.password)) return error(400, 'invalid');
      if (!validAccount(input.name, input.password)) return error(400, 'invalid');
      accounts.push({ name: input.name, password: input.password });
      return startSession(201, input.name);
    },
    // From the relay page, often without the session cookie: the single-use
    // state authenticates it. Every code is accepted except "ungueltig".
    'GET /api/spotify/callback': ({ path }) => {
      const state = queryParam(path, 'state');
      if (!spotify.pending || !state || state !== spotify.pending.state) return redirect('/?spotify=wrong-state');
      spotify.pending = null;
      if (queryParam(path, 'error') || !queryParam(path, 'code')) return redirect('/?spotify=denied');
      if (queryParam(path, 'code') === 'ungueltig') return redirect('/?spotify=failed');
      spotify.connected = true;
      return redirect('/?spotify=connected');
    },
  };

  // Routes that need a session.
  const loginRoutes = {
    'DELETE /api/session': ({ token }) => {
      sessions.delete(token);
      return { status: 204, setCookie: CLEAR_COOKIE };
    },
    'GET /api/wifi': () => json(200, { networks: networks.map(({ ssid }) => ({ ssid })), state, accessPoint }),
    'POST /api/wifi/networks': ({ body }) => {
      const input = parseObject(body);
      if (!input || !isString(input.ssid) || !isString(input.password)) return error(400, 'invalid');
      if (!validNetwork(input.ssid, input.password)) return error(400, 'invalid');
      const saved = networks.find((n) => n.ssid === input.ssid);
      if (saved) saved.password = input.password;
      else if (networks.length >= MAX_NETWORKS) return error(409, 'full');
      else networks.push({ ssid: input.ssid, password: input.password });
      state = 'connecting';
      return json(201, { ssid: input.ssid });
    },
    'GET /api/spotify': () => spotifyStatus(),
    'DELETE /api/spotify': () => {
      spotify.connected = false;
      spotify.pending = null;
      return { status: 204 };
    },
    'PUT /api/spotify/client-id': ({ body }) => {
      const input = parseObject(body);
      if (!input || !isString(input.clientId) || !validClientId(input.clientId)) return error(400, 'invalid');
      if (input.clientId !== spotify.clientId) {
        spotify.clientId = input.clientId;
        spotify.connected = false;
        spotify.pending = null;
      }
      return spotifyStatus();
    },
    'POST /api/spotify/authorize': ({ body }) => {
      const input = parseObject(body);
      if (!input || (input.boxUrl !== undefined && !isString(input.boxUrl))) return error(400, 'invalid');
      if (!spotify.clientId) return error(409, 'not-configured');
      const boxUrl = input.boxUrl ?? '';
      if (boxUrl && !validBoxUrl(boxUrl)) return error(400, 'invalid');
      const state = `mock${nextToken++}${boxUrl ? `.${base64Url(boxUrl)}` : ''}`;
      spotify.pending = { state };
      const query = new URLSearchParams({
        response_type: 'code',
        client_id: spotify.clientId,
        redirect_uri: SPOTIFY_REDIRECT_URI,
        code_challenge_method: 'S256',
        code_challenge: 'mock-challenge',
        state,
        scope: SPOTIFY_SCOPES,
      });
      return json(200, { url: `https://accounts.spotify.com/authorize?${query}` });
    },
  };

  return {
    // request: { method, path, cookie, body } -> { status, body?, setCookie?, location? }
    handle({ method, path, cookie, body }) {
      const key = `${method} ${path.split('?')[0]}`;
      const token = sessionToken(cookie);
      const parent = sessions.get(token);
      if (publicRoutes[key]) return publicRoutes[key]({ token, parent, body, path });
      if (!loginRoutes[key]) return error(404, 'not-found');
      if (parent === undefined) return error(401, 'unauthorized');
      return loginRoutes[key]({ token, parent, body, path });
    },

    // Something the hardware reports, as named in the contract's boxEvent.
    simulate(event) {
      switch (event) {
        case 'networkConnected':
          state = 'connected';
          break;
        case 'networkConnectFailed':
          state = 'failed';
          break;
        case 'networkDisconnected':
          state = 'connecting';
          break;
        case 'accessPointClosed':
          accessPoint = false;
          break;
        default:
          throw new Error(`unknown box event ${event}`);
      }
    },

    // The password of a saved network, so the dev server can pretend that a
    // wrong one fails.
    networkPassword(ssid) {
      return networks.find((n) => n.ssid === ssid)?.password;
    },
  };
}
