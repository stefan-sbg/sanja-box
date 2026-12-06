// Mock of the box's HTTP API for Web App development. It keeps its state in
// memory and follows the same contract as the box (api/contract.json,
// checked by test/contract.test.js). Keep its rules in step with the
// Box Core: when the contract changes, both sides change.

const COOKIE_ATTRIBUTES = '; Path=/; Max-Age=31536000; HttpOnly; SameSite=Strict';
const CLEAR_COOKIE = 'session=; Path=/; Max-Age=0; HttpOnly; SameSite=Strict';
const MAX_NETWORKS = 3;
const MAX_PARENTS = 2;

// The contract's fixture: the box knows the Card "Bobo" and its two tracks.
const BOBO = { name: 'Bobo', tracks: ['01 Anfang.mp3', '02 Ende.mp3'] };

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

export function createMockBox() {
  const accounts = []; // { name, password }
  const sessions = new Map(); // token -> parent name
  const networks = []; // { ssid, password }
  let state = 'not-configured';
  let accessPoint = true;
  let nextToken = 1;
  let playing = null; // { card, trackIndex, paused }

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
  };

  // Routes that need a session.
  const loginRoutes = {
    'DELETE /api/session': ({ token }) => {
      sessions.delete(token);
      return { status: 204, setCookie: CLEAR_COOKIE };
    },
    'GET /api/wifi': () => json(200, { networks: networks.map(({ ssid }) => ({ ssid })), state, accessPoint }),
    'GET /api/parents': () => json(200, { parents: accounts.map(({ name }) => ({ name })) }),
    'POST /api/parents': ({ body }) => {
      const input = parseObject(body);
      if (!input || !isString(input.name) || !isString(input.password)) return error(400, 'invalid');
      if (!validAccount(input.name, input.password)) return error(400, 'invalid');
      if (accounts.some((a) => a.name === input.name)) return error(409, 'name-taken');
      if (accounts.length >= MAX_PARENTS) return error(409, 'full');
      accounts.push({ name: input.name, password: input.password });
      return json(201, { name: input.name });
    },
    // battery stays null until the box measures it (power ticket).
    'GET /api/status': () => {
      if (!playing) return json(200, { state: 'stopped', card: null, track: null, battery: null });
      const { card, trackIndex, paused } = playing;
      return json(200, {
        state: paused ? 'paused' : 'playing',
        card: { name: card.name },
        track: {
          name: card.tracks[trackIndex],
          number: trackIndex + 1,
          count: card.tracks.length,
          elapsedMs: 0,
          durationMs: 0,
        },
        battery: null,
      });
    },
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
  };

  return {
    // request: { method, path, cookie, body } -> { status, body?, setCookie? }
    handle({ method, path, cookie, body }) {
      const key = `${method} ${path.split('?')[0]}`;
      const token = sessionToken(cookie);
      const parent = sessions.get(token);
      if (publicRoutes[key]) return publicRoutes[key]({ token, parent, body });
      if (!loginRoutes[key]) return error(404, 'not-found');
      if (parent === undefined) return error(401, 'unauthorized');
      return loginRoutes[key]({ token, parent, body });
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
        case 'knownCardPlaced':
          if (playing?.card === BOBO) playing.paused = false;
          else playing = { card: BOBO, trackIndex: 0, paused: false };
          break;
        case 'cardRemoved':
          if (playing) playing.paused = true;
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
