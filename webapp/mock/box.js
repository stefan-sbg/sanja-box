// Mock of the box's HTTP API for Web App development. It keeps its state in
// memory and follows the same contract as the box (api/contract.json,
// checked by test/contract.test.js). Keep its rules in step with the
// Box Core: when the contract changes, both sides change.

const COOKIE_ATTRIBUTES = '; Path=/; Max-Age=31536000; HttpOnly; SameSite=Strict';
const CLEAR_COOKIE = 'session=; Path=/; Max-Age=0; HttpOnly; SameSite=Strict';
const MAX_NETWORKS = 3;
const MAX_BODY_BYTES = 4096; // JSON bodies; uploads stream
const MAX_FOLDER_NAME_BYTES = 64;
const MAX_FILE_NAME_BYTES = 120;
const FRESH_SD_FREE_BYTES = 8 * 1024 ** 3;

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

// SD naming rules, as in the Box Core (components/box_core/src/file_names.cpp).
const utf8Bytes = (text) => new TextEncoder().encode(text).length;
const validName = (name, maxBytes) =>
  isString(name) &&
  name.length > 0 &&
  utf8Bytes(name) <= maxBytes &&
  !name.startsWith('.') &&
  !name.endsWith('.') &&
  !name.endsWith(' ') &&
  name !== 'System Volume Information' &&
  !/[\u0000-\u001f\u007f/\\:*?"<>|]/.test(name);
const isMp3 = (name) => name.toLowerCase().endsWith('.mp3') && name.length > 4;
const sameName = (a, b) => a.toLowerCase() === b.toLowerCase();

// File-name order: case ignored, digit runs compared by value ("2" < "10").
export function fileNameCompare(a, b) {
  const lower = (c) => (c >= 'A' && c <= 'Z' ? c.toLowerCase() : c);
  const isDigit = (c) => c >= '0' && c <= '9';
  let i = 0;
  let j = 0;
  while (i < a.length && j < b.length) {
    if (isDigit(a[i]) && isDigit(b[j])) {
      while (i < a.length && a[i] === '0') i++;
      while (j < b.length && b[j] === '0') j++;
      let endA = i;
      let endB = j;
      while (endA < a.length && isDigit(a[endA])) endA++;
      while (endB < b.length && isDigit(b[endB])) endB++;
      if (endA - i !== endB - j) return endA - i - (endB - j);
      const digitsA = a.slice(i, endA);
      const digitsB = b.slice(j, endB);
      if (digitsA !== digitsB) return digitsA < digitsB ? -1 : 1;
      i = endA;
      j = endB;
      continue;
    }
    const ca = lower(a[i]);
    const cb = lower(b[j]);
    if (ca !== cb) return ca < cb ? -1 : 1;
    i++;
    j++;
  }
  if (i < a.length || j < b.length) return j < b.length ? -1 : 1;
  return a < b ? -1 : a > b ? 1 : 0;
}

const byteLength = (body) => (body === undefined ? 0 : Buffer.byteLength(body));

export function createMockBox() {
  const accounts = []; // { name, password }
  const sessions = new Map(); // token -> parent name
  const networks = []; // { ssid, password }
  let state = 'not-configured';
  let accessPoint = true;
  let nextToken = 1;
  const sdFolders = new Map(); // folder name -> Map(file name -> size in bytes)
  let sdFreeBytes = FRESH_SD_FREE_BYTES;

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
  };

  const sdError = {
    invalid: () => error(400, 'invalid'),
    notFound: () => error(404, 'not-found'),
    exists: () => error(409, 'exists'),
  };
  const findFolder = (name) => (validName(name, MAX_FOLDER_NAME_BYTES) ? sdFolders.get(name) : undefined);
  const sortedNames = (names) => [...names].sort(fileNameCompare);

  // SD Folders. Routes with path parameters ({}), which arrive decoded. The
  // upload route streams on the box; here its body is a string or Buffer.
  const sdRoutes = [
    {
      route: 'GET /api/sd/folders',
      handler: () =>
        json(200, {
          folders: sortedNames(sdFolders.keys()).map((name) => ({
            name,
            tracks: [...sdFolders.get(name).keys()].filter(isMp3).length,
          })),
          freeBytes: sdFreeBytes,
        }),
    },
    {
      route: 'POST /api/sd/folders',
      handler: ({ body }) => {
        const input = parseObject(body);
        if (!input || !isString(input.name)) return sdError.invalid();
        if (!validName(input.name, MAX_FOLDER_NAME_BYTES)) return sdError.invalid();
        if ([...sdFolders.keys()].some((name) => sameName(name, input.name))) return sdError.exists();
        sdFolders.set(input.name, new Map());
        return json(201, { name: input.name });
      },
    },
    {
      route: 'GET /api/sd/folders/{}',
      handler: ({ params: [folder] }) => {
        const files = findFolder(folder);
        if (!files) return sdError.notFound();
        return json(200, { name: folder, files: sortedNames(files.keys()).map((name) => ({ name })) });
      },
    },
    {
      route: 'DELETE /api/sd/folders/{}',
      handler: ({ params: [folder] }) => {
        const files = findFolder(folder);
        if (!files) return sdError.notFound();
        for (const size of files.values()) sdFreeBytes += size;
        sdFolders.delete(folder);
        return { status: 204 };
      },
    },
    {
      route: 'PUT /api/sd/folders/{}/files/{}',
      streamed: true,
      handler: ({ params: [folder, file], body }) => {
        if (!validName(file, MAX_FILE_NAME_BYTES) || !isMp3(file)) return sdError.invalid();
        const files = findFolder(folder);
        if (!files) return sdError.notFound();
        if ([...files.keys()].some((name) => sameName(name, file))) return sdError.exists();
        const size = byteLength(body);
        if (size > sdFreeBytes) return error(507, 'no-space');
        files.set(file, size);
        sdFreeBytes -= size;
        return json(201, { name: file });
      },
    },
    {
      route: 'DELETE /api/sd/folders/{}/files/{}',
      handler: ({ params: [folder, file] }) => {
        const files = findFolder(folder);
        if (!files || !files.has(file)) return sdError.notFound();
        sdFreeBytes += files.get(file);
        files.delete(file);
        return { status: 204 };
      },
    },
  ];

  // Matches "METHOD /path" against a route with {} parameters; returns the
  // decoded parameters, or null.
  function match(route, method, path) {
    const [routeMethod, routePath] = route.split(' ');
    if (routeMethod !== method) return null;
    const want = routePath.split('/');
    const have = path.split('/');
    if (want.length !== have.length) return null;
    const params = [];
    for (let i = 0; i < want.length; i++) {
      if (want[i] === '{}') {
        let decoded;
        try {
          decoded = decodeURIComponent(have[i]);
        } catch {
          return null;
        }
        if (decoded === '') return null;
        params.push(decoded);
      } else if (want[i] !== have[i]) {
        return null;
      }
    }
    return params;
  }

  return {
    // request: { method, path, cookie, body } -> { status, body?, setCookie? }
    handle({ method, path, cookie, body }) {
      const bare = path.split('?')[0];
      const key = `${method} ${bare}`;
      const token = sessionToken(cookie);
      const parent = sessions.get(token);
      if (publicRoutes[key]) return publicRoutes[key]({ token, parent, body });
      if (loginRoutes[key]) {
        if (parent === undefined) return error(401, 'unauthorized');
        return loginRoutes[key]({ token, parent, body });
      }
      for (const { route, handler, streamed } of sdRoutes) {
        const params = match(route, method, bare);
        if (!params) continue;
        if (parent === undefined) return error(401, 'unauthorized');
        if (!streamed && byteLength(body) > MAX_BODY_BYTES) return error(413, 'too-large');
        return handler({ params, body });
      }
      return error(404, 'not-found');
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
        case 'sdCardFull':
          sdFreeBytes = 0;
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
