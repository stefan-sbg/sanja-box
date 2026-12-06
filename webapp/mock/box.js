// Mock of the box's HTTP API for Web App development. It keeps its state in
// memory and follows the same contract as the box (api/contract.json,
// checked by test/contract.test.js). Keep its rules in step with the
// Box Core: when the contract changes, both sides change.

const COOKIE_ATTRIBUTES = '; Path=/; Max-Age=31536000; HttpOnly; SameSite=Strict';
const CLEAR_COOKIE = 'session=; Path=/; Max-Age=0; HttpOnly; SameSite=Strict';
const MAX_NETWORKS = 3;
const OTA_SLOT_BYTES = 0x400000; // partitions.csv
const MOCK_FIRMWARE_VERSION = '0.0.0-mock';

// The checks the box makes before it writes an upload to its OTA slot
// (components/box_core/src/firmware_update.cpp): image magic, application
// description magic and project name. Returns the image's version, or null.
function firmwareVersion(bytes) {
  if (bytes.length < 112 || bytes[0] !== 0xe9 || bytes.readUInt32LE(32) !== 0xabcd5432) return null;
  const text = (offset) => {
    const field = bytes.subarray(offset, offset + 32);
    const end = field.indexOf(0);
    return field.subarray(0, end === -1 ? 32 : end).toString('latin1');
  };
  return text(32 + 48) === 'sanja-box' ? text(32 + 16) : null;
}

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
  let version = MOCK_FIRMWARE_VERSION;
  let installed = null; // version of an uploaded image waiting for the restart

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
    'GET /api/firmware': () => json(200, { version }),
    // The body is the raw image (a Buffer; strings are taken as UTF-8).
    'POST /api/firmware': ({ body }) => {
      if (installed !== null) return error(409, 'restarting');
      const bytes = Buffer.isBuffer(body) ? body : Buffer.from(body ?? '');
      if (bytes.length > OTA_SLOT_BYTES) return error(413, 'too-large');
      const uploaded = firmwareVersion(bytes);
      if (uploaded === null) return error(400, 'not-firmware');
      installed = uploaded;
      return json(202, { version: uploaded });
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
        case 'accessPointClosed':
          accessPoint = false;
          break;
        case 'restarted':
          // After a firmware upload: the box runs the new image.
          if (installed !== null) version = installed;
          installed = null;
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
