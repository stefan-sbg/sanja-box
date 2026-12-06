// Mock of the box's HTTP API for Web App development. It keeps its state in
// memory and follows the same contract as the box (api/contract.json,
// checked by test/contract.test.js). Keep its rules in step with the
// Box Core: when the contract changes, both sides change.

const COOKIE_ATTRIBUTES = '; Path=/; Max-Age=31536000; HttpOnly; SameSite=Strict';
const CLEAR_COOKIE = 'session=; Path=/; Max-Age=0; HttpOnly; SameSite=Strict';
const MAX_NETWORKS = 3;
const MAX_VOLUME = 30; // the volume scale, as in box_core/settings.hpp
const MAX_AUTO_OFF_MINUTES = 240;
const DEFAULT_SETTINGS = { startVolume: 12, speakerMaxVolume: 24, headphoneMaxVolume: 16, ledBrightness: 100, autoOffMinutes: 10 };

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
const isWhole = (value, min, max) => Number.isInteger(value) && value >= min && value <= max;
const validSettings = (s) =>
  isWhole(s.speakerMaxVolume, 1, MAX_VOLUME) &&
  isWhole(s.headphoneMaxVolume, 1, MAX_VOLUME) &&
  isWhole(s.startVolume, 1, Math.min(s.speakerMaxVolume, s.headphoneMaxVolume)) &&
  isWhole(s.ledBrightness, 1, 100) &&
  isWhole(s.autoOffMinutes, 0, MAX_AUTO_OFF_MINUTES);
// Charge of the LiFePO4 cell from its voltage; only roughly like the box.
const batteryPercentAt = (millivolts) => Math.max(0, Math.min(100, Math.round(((millivolts - 2800) * 100) / 600)));
const validNetwork = (ssid, password) =>
  ssid.length >= 1 && ssid.length <= 32 && (password.length === 0 || (password.length >= 8 && password.length <= 63));

export function createMockBox() {
  const accounts = []; // { name, password }
  const sessions = new Map(); // token -> parent name
  const networks = []; // { ssid, password }
  let state = 'not-configured';
  let accessPoint = true;
  let nextToken = 1;
  let settings = { ...DEFAULT_SETTINGS };
  let batteryPercent = null; // until the box has measured the battery
  const settingsBody = () => ({ ...settings, maxVolume: MAX_VOLUME, batteryPercent });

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
    'GET /api/settings': () => json(200, settingsBody()),
    'PUT /api/settings': ({ body }) => {
      const input = parseObject(body);
      if (!input) return error(400, 'invalid');
      const changed = {};
      for (const key of Object.keys(DEFAULT_SETTINGS)) changed[key] = input[key];
      if (!validSettings(changed)) return error(400, 'invalid');
      settings = changed;
      return json(200, settingsBody());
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
    // details: the contract step, e.g. { millivolts } for batteryMeasured.
    simulate(event, details = {}) {
      switch (event) {
        case 'batteryMeasured':
          batteryPercent = batteryPercentAt(details.millivolts);
          break;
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
