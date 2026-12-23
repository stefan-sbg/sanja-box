// Mock of the box's HTTP API for Web App development. It keeps its state in
// memory and follows the same contract as the box (api/contract.json,
// checked by test/contract.test.js). Keep its rules in step with the
// Box Core: when the contract changes, both sides change.

const COOKIE_ATTRIBUTES = '; Path=/; Max-Age=31536000; HttpOnly; SameSite=Strict';
const CLEAR_COOKIE = 'session=; Path=/; Max-Age=0; HttpOnly; SameSite=Strict';
const MAX_NETWORKS = 3;
const MAX_PARENTS = 2;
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
const MAX_VOLUME = 30; // the volume scale, as in box_core/settings.hpp
const MAX_AUTO_OFF_MINUTES = 240;
const DEFAULT_SETTINGS = {
  startVolume: 12,
  speakerMaxVolume: 24,
  headphoneMaxVolume: 16,
  ledBrightness: 100,
  autoOffMinutes: 10,
  pauseOnCardRemoved: true,
};
export const SPOTIFY_REDIRECT_URI = 'https://stefan-sbg.github.io/sanja-box/callback/';
const SPOTIFY_SCOPES =
  'user-read-playback-state user-modify-playback-state playlist-read-private playlist-read-collaborative';
const MAX_CARDS = 100;
const LEARNING_MS = 5 * 60 * 1000;
const EXPORT_FORMAT = 'sanja-box-cards';
const EXPORT_VERSION = 1;
const MAX_BODY_BYTES = 16384; // JSON bodies; uploads stream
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
const isWhole = (value, min, max) => Number.isInteger(value) && value >= min && value <= max;
const validSettings = (s) =>
  isWhole(s.speakerMaxVolume, 1, MAX_VOLUME) &&
  isWhole(s.headphoneMaxVolume, 1, MAX_VOLUME) &&
  isWhole(s.startVolume, 1, Math.min(s.speakerMaxVolume, s.headphoneMaxVolume)) &&
  isWhole(s.ledBrightness, 1, 100) &&
  isWhole(s.autoOffMinutes, 0, MAX_AUTO_OFF_MINUTES) &&
  typeof s.pauseOnCardRemoved === 'boolean';
// Charge of the LiFePO4 cell from its voltage; only roughly like the box.
const batteryPercentAt = (millivolts) => Math.max(0, Math.min(100, Math.round(((millivolts - 2800) * 100) / 600)));
const validNetwork = (ssid, password) =>
  ssid.length >= 1 && ssid.length <= 32 && (password.length === 0 || (password.length >= 8 && password.length <= 63));
const validClientId = (clientId) => /^[0-9a-fA-F]{32}$/.test(clientId);
// A plain http origin the relay page can return to, as the Box Core accepts it.
const validBoxUrl = (url) => url.length <= 64 && /^http:\/\/[A-Za-z0-9.-]+(:[0-9]{1,5})?$/.test(url);
// A Pairing Code in its normal form, as the Box Core accepts it; undefined if malformed.
function pairingCode(typed) {
  const code = isString(typed) ? typed.replace(/[ -]/g, '').replace(/[a-z]/g, (c) => c.toUpperCase()) : '';
  return /^[A-HJ-NP-Z2-9]{12}$/.test(code) ? code : undefined;
}
const base64Url = (text) => Buffer.from(text).toString('base64url');
const redirect = (location) => ({ status: 302, location });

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

// Request body size; uploads arrive as a Buffer in the dev server.
const bodyBytes = (body) => (body === undefined ? 0 : Buffer.byteLength(body));


function queryParam(path, name) {
  const query = path.includes('?') ? path.slice(path.indexOf('?') + 1) : '';
  return new URLSearchParams(query).get(name) ?? '';
}

const byteLength = (text) => new TextEncoder().encode(text).length;
const fileNameOrder = (a, b) => a.localeCompare(b, 'de', { numeric: true, sensitivity: 'base' });
const isTrack = (name) => !name.startsWith('.') && name.toLowerCase().endsWith('.mp3') && name.length > 4;

// A UID of 4, 7 or 10 bytes in hex, as upper case; undefined otherwise.
function normalUid(text) {
  if (!isString(text) || !/^([0-9a-fA-F]{8}|[0-9a-fA-F]{14}|[0-9a-fA-F]{20})$/.test(text)) return undefined;
  return text.toUpperCase();
}

// An absolute path below the SD root, without empty, "." or ".." parts.
function validSdPath(path) {
  if (!isString(path) || path.length < 2 || byteLength(path) > 255 || !path.startsWith('/') || path.endsWith('/')) {
    return false;
  }
  return path
    .slice(1)
    .split('/')
    .every((part) => part !== '' && part !== '.' && part !== '..');
}

// A Spotify playlist, album or show: "spotify:playlist:<22 base-62 characters>".
const validSpotifyUri = (uri) => isString(uri) && /^spotify:(playlist|album|show):[0-9A-Za-z]{22}$/.test(uri);

// The Content of a Card from a request; undefined if malformed or invalid.
function contentInput(content) {
  if (content === null || typeof content !== 'object') return undefined;
  if (content.type === 'sd-folder' && validSdPath(content.path)) return { type: 'sd-folder', path: content.path };
  if (content.type !== 'spotify' || !validSpotifyUri(content.uri)) return undefined;
  const name = content.name ?? '';
  if (!isString(name) || byteLength(name) > 128) return undefined;
  return { type: 'spotify', uri: content.uri, name };
}

// { name, content } from a request; undefined if malformed or invalid.
function cardInput(input) {
  if (!input || !isString(input.name)) return undefined;
  const content = contentInput(input.content);
  if (!content || input.name.length === 0 || byteLength(input.name) > 64) return undefined;
  return { name: input.name, content };
}

const sameContent = (a, b) => a.type === b.type && a.path === b.path && a.uri === b.uri;

// options.sd: the SD card's folders and their files, { '/Bobo': ['01.mp3'] }.
// options.now: the clock in milliseconds (for the learning timeout).
// options.spotify: false for a box built without Spotify (no /api/spotify
// resources, no new Spotify Cards; imported ones stay).
// options.bridge: true for a box built for the Spotify Bridge.
export function createMockBox({
  sd = {},
  now = () => Date.now(),
  spotify: withSpotify = true,
  bridge: withBridge = false,
} = {}) {
  const accounts = []; // { name, password }
  const sessions = new Map(); // token -> parent name
  const networks = []; // { ssid, password }
  let state = 'not-configured';
  let accessPoint = true;
  let nextToken = 1;
  let version = MOCK_FIRMWARE_VERSION;
  let installed = null; // version of an uploaded image waiting for the restart
  let settings = { ...DEFAULT_SETTINGS };
  let batteryPercent = null; // until the box has measured the battery
  const settingsBody = () => ({ ...settings, maxVolume: MAX_VOLUME, batteryPercent });
  const spotify = { clientId: '', connected: false, pending: null }; // pending: { state }

  const bridge = { code: null, state: 'not-paired', soloistDaysLeft: null };
  const bridgeStatus = () => json(200, { state: bridge.state, soloistDaysLeft: bridge.soloistDaysLeft });

  const spotifyStatus = () =>
    json(200, {
      clientId: spotify.clientId,
      connection: spotify.connected ? 'connected' : spotify.clientId ? 'not-connected' : 'not-configured',
      redirectUri: SPOTIFY_REDIRECT_URI,
    });
  const cards = []; // { uid, name, content }, in the order they were added
  let learning = { state: 'off' }; // and uid, name when placed; since
  let learningSince = 0;
  let playing = null; // { uid, trackIndex, paused }: the Card whose Content plays

  function status() {
    const battery = batteryPercent === null ? null : { percent: batteryPercent };
    const card = playing && findCard(playing.uid);
    if (!card) return { state: 'stopped', card: null, track: null, battery };
    const tracks = tracksIn(card.content.path).sort(fileNameOrder);
    return {
      state: playing.paused ? 'paused' : 'playing',
      card: { name: card.name },
      track: {
        name: tracks[playing.trackIndex],
        number: playing.trackIndex + 1,
        count: tracks.length,
        elapsedMs: 0,
        durationMs: 0,
      },
      battery,
    };
  }

  const tracksIn = (path) => (sd[path] ?? []).filter(isTrack);
  const cardStatus = (card) => ({
    ...card,
    missing: card.content.type === 'sd-folder' && tracksIn(card.content.path).length === 0,
  });
  const findCard = (uid) => cards.find((c) => c.uid === uid);
  function learningNow() {
    if (learning.state !== 'off' && now() - learningSince >= LEARNING_MS) learning = { state: 'off' };
    return learning;
  }
  // The SD section changes the same SD card the Cards see: sd is copied, so
  // the caller's object stays as it was.
  sd = Object.fromEntries(Object.entries(sd).map(([path, files]) => [path, [...files]]));
  const sdSizes = new Map(); // file path -> bytes, of uploaded files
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
    'GET /api/status': () => json(200, status()),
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
    'GET /api/settings': () => json(200, settingsBody()),
    'PUT /api/settings': ({ body }) => {
      const input = parseObject(body);
      if (!input) return error(400, 'invalid');
      const changed = {};
      for (const key of Object.keys(DEFAULT_SETTINGS)) changed[key] = input[key];
      // Optional: without it the setting stays.
      if (!('pauseOnCardRemoved' in input)) changed.pauseOnCardRemoved = settings.pauseOnCardRemoved;
      if (!validSettings(changed)) return error(400, 'invalid');
      settings = changed;
      return json(200, settingsBody());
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
    'GET /api/spotify/token': () =>
      spotify.connected ? json(200, { accessToken: 'mock-access-token' }) : error(409, 'not-connected'),
    'GET /api/spotify/bridge': bridgeStatus,
    'PUT /api/spotify/bridge': ({ body }) => {
      const code = pairingCode(parseObject(body)?.code);
      if (!code) return error(400, 'invalid');
      bridge.code = code;
      bridge.state = 'connecting';
      bridge.soloistDaysLeft = null;
      return bridgeStatus();
    },
    'DELETE /api/spotify/bridge': () => {
      bridge.code = null;
      bridge.state = 'not-paired';
      bridge.soloistDaysLeft = null;
      return { status: 204 };
    },
    'GET /api/cards': () => json(200, { cards: cards.map(cardStatus) }),
    'GET /api/cards/learning': () => json(200, learningNow()),
    'POST /api/cards/learning': () => {
      learning = { state: 'waiting' };
      learningSince = now();
      return json(200, learning);
    },
    'DELETE /api/cards/learning': () => {
      learning = { state: 'off' };
      return { status: 204 };
    },
    'GET /api/cards/export': () =>
      json(200, {
        format: EXPORT_FORMAT,
        version: EXPORT_VERSION,
        cards: cards.map(({ uid, name, content }) => ({ uid, name, content })),
      }),
    'POST /api/cards/import': ({ body }) => {
      const input = parseObject(body);
      if (!input || !Array.isArray(input.cards)) return error(400, 'invalid');
      const imported = [];
      for (const item of input.cards) {
        const uid = normalUid(item?.uid);
        const card = cardInput(item);
        if (!uid || !card) return error(400, 'invalid');
        imported.push({ uid, ...card });
      }
      const newUids = new Set(imported.map((c) => c.uid).filter((uid) => !findCard(uid)));
      if (cards.length + newUids.size > MAX_CARDS) return error(409, 'full');
      for (const card of imported) {
        const known = findCard(card.uid);
        if (known) Object.assign(known, card);
        else cards.push(card);
      }
      return json(200, { imported: imported.length });
    },
    'GET /api/sd/folders': () =>
      json(200, {
        folders: Object.keys(sd)
          .filter((path) => !path.split('/').some((part) => part.startsWith('.')) && tracksIn(path).length > 0)
          .sort(fileNameOrder)
          .map((path) => ({ path })),
      }),
  };

  const sdError = {
    invalid: () => error(400, 'invalid'),
    notFound: () => error(404, 'not-found'),
    exists: () => error(409, 'exists'),
  };
  const sortedNames = (names) => [...names].sort(fileNameCompare);
  // SD Folders here are the folders at the SD root, by name ("Bobo" is sd['/Bobo']).
  const insideFolder = (name) => (path) => path === `/${name}` || path.startsWith(`/${name}/`);
  const rootFolders = () => [
    ...new Set(
      Object.keys(sd)
        .map((path) => path.split('/')[1])
        .filter((name) => name && !name.startsWith('.')),
    ),
  ];
  const folderExists = (name) => validName(name, MAX_FOLDER_NAME_BYTES) && rootFolders().includes(name);
  const visibleFiles = (name) => (sd[`/${name}`] ?? []).filter((file) => !file.startsWith('.'));

  // Routes with path parameters ({}), which arrive decoded. The SD upload
  // route streams on the box; here its body is a string or Buffer.
  const paramRoutes = [
    {
      // The parameter is the SSID. The box leaves a deleted
      // network it is on (networkDisconnected); with none left, it opens the
      // setup access point as on a fresh box.
      route: 'DELETE /api/wifi/networks/{}',
      handler: ({ params: [ssid] }) => {
        const index = networks.findIndex((n) => n.ssid === ssid);
        if (index < 0) return error(404, 'not-found');
        networks.splice(index, 1);
        if (networks.length === 0) {
          state = 'not-configured';
          accessPoint = true;
        }
        return { status: 204 };
      },
    },
    {
      // The parameter is the Parent's name. All of the
      // account's sessions end; deleting one's own logs out.
      route: 'DELETE /api/parents/{}',
      handler: ({ params: [name], parent }) => {
        const index = accounts.findIndex((a) => a.name === name);
        if (index < 0) return error(404, 'not-found');
        if (accounts.length === 1) return error(409, 'last-parent');
        accounts.splice(index, 1);
        for (const [token, owner] of sessions) if (owner === name) sessions.delete(token);
        return name === parent ? { status: 204, setCookie: CLEAR_COOKIE } : { status: 204 };
      },
    },
    {
      route: 'PUT /api/cards/{}',
      handler: ({ params: [uidHex], body }) => {
        const uid = normalUid(uidHex);
        const card = cardInput(parseObject(body));
        if (!uid || !card) return error(400, 'invalid');
        const known = findCard(uid);
        // Without Spotify no Card gets a Spotify Context; one it has stays.
        if (!withSpotify && card.content.type === 'spotify' && !(known && sameContent(known.content, card.content))) {
          return error(400, 'invalid');
        }
        if (known) {
          // Reassigning discards the Position on the box; the mock keeps none.
          Object.assign(known, card);
        } else {
          if (cards.length >= MAX_CARDS) return error(409, 'full');
          cards.push({ uid, ...card });
        }
        if (learning.state === 'placed' && learning.uid === uid) learning = { state: 'off' };
        return json(known ? 200 : 201, cardStatus(findCard(uid)));
      },
    },
    {
      route: 'DELETE /api/cards/{}',
      handler: ({ params: [uidHex] }) => {
        const uid = normalUid(uidHex);
        const index = cards.findIndex((c) => c.uid === uid);
        if (!uid || index < 0) return error(404, 'not-found');
        cards.splice(index, 1);
        return { status: 204 };
      },
    },
    {
      route: 'GET /api/sd',
      handler: () =>
        json(200, {
          folders: sortedNames(rootFolders()).map((name) => ({ name, tracks: visibleFiles(name).filter(isMp3).length })),
          freeBytes: sdFreeBytes,
        }),
    },
    {
      route: 'POST /api/sd/folders',
      handler: ({ body }) => {
        const input = parseObject(body);
        if (!input || !isString(input.name)) return sdError.invalid();
        if (!validName(input.name, MAX_FOLDER_NAME_BYTES)) return sdError.invalid();
        if (rootFolders().some((name) => sameName(name, input.name))) return sdError.exists();
        sd[`/${input.name}`] = [];
        return json(201, { name: input.name });
      },
    },
    {
      route: 'GET /api/sd/folders/{}',
      handler: ({ params: [folder] }) => {
        if (!folderExists(folder)) return sdError.notFound();
        return json(200, { name: folder, files: sortedNames(visibleFiles(folder)).map((name) => ({ name })) });
      },
    },
    {
      route: 'DELETE /api/sd/folders/{}',
      handler: ({ params: [folder] }) => {
        if (!folderExists(folder)) return sdError.notFound();
        for (const path of Object.keys(sd).filter(insideFolder(folder))) delete sd[path];
        for (const [path, size] of sdSizes) {
          if (insideFolder(folder)(path)) {
            sdFreeBytes += size;
            sdSizes.delete(path);
          }
        }
        return { status: 204 };
      },
    },
    {
      route: 'PUT /api/sd/folders/{}/files/{}',
      streamed: true,
      handler: ({ params: [folder, file], body }) => {
        if (!validName(file, MAX_FILE_NAME_BYTES) || !isMp3(file)) return sdError.invalid();
        if (!folderExists(folder)) return sdError.notFound();
        const files = (sd[`/${folder}`] ??= []);
        if (files.some((name) => sameName(name, file))) return sdError.exists();
        const size = bodyBytes(body);
        if (size > sdFreeBytes) return error(507, 'no-space');
        files.push(file);
        sdSizes.set(`/${folder}/${file}`, size);
        sdFreeBytes -= size;
        return json(201, { name: file });
      },
    },
    {
      route: 'DELETE /api/sd/folders/{}/files/{}',
      handler: ({ params: [folder, file] }) => {
        if (!folderExists(folder) || !visibleFiles(folder).includes(file)) return sdError.notFound();
        sd[`/${folder}`] = sd[`/${folder}`].filter((name) => name !== file);
        const path = `/${folder}/${file}`;
        sdFreeBytes += sdSizes.get(path) ?? 0;
        sdSizes.delete(path);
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
    // request: { method, path, cookie, body } -> { status, body?, setCookie?, location? }
    handle({ method, path, cookie, body }) {
      const bare = path.split('?')[0];
      const key = `${method} ${bare}`;
      if (!withSpotify && (bare === '/api/spotify' || bare.startsWith('/api/spotify/'))) {
        return error(404, 'not-found');
      }
      if (!withBridge && bare === '/api/spotify/bridge') return error(404, 'not-found');
      const token = sessionToken(cookie);
      const parent = sessions.get(token);
      if (publicRoutes[key]) return publicRoutes[key]({ token, parent, body, path });
      if (loginRoutes[key]) {
        if (parent === undefined) return error(401, 'unauthorized');
        return loginRoutes[key]({ token, parent, body, path });
      }
      for (const { route, handler, streamed } of paramRoutes) {
        const params = match(route, method, bare);
        if (!params) continue;
        if (parent === undefined) return error(401, 'unauthorized');
        if (!streamed && bodyBytes(body) > MAX_BODY_BYTES) return error(413, 'too-large');
        return handler({ params, body, parent });
      }
      return error(404, 'not-found');
    },

    // Something the hardware reports, as named in the contract's boxEvent.
    // details: what the event carries, e.g. { uid } for cardPlaced or
    // { millivolts } for batteryMeasured.
    simulate(event, details = {}) {
      switch (event) {
        case 'batteryMeasured':
          batteryPercent = batteryPercentAt(details.millivolts);
          break;
        case 'cardPlaced':
          if (learningNow().state !== 'off') {
            learning = { state: 'placed', uid: details.uid, name: findCard(details.uid)?.name ?? null };
          } else if (playing?.uid === details.uid) {
            playing.paused = false;
          } else if (findCard(details.uid) && tracksIn(findCard(details.uid).content.path).length > 0) {
            playing = { uid: details.uid, trackIndex: 0, paused: false };
          }
          break;
        case 'cardRemoved':
          if (playing && settings.pauseOnCardRemoved) playing.paused = true;
          break;
        case 'networkConnected':
          if (networks.length > 0) state = 'connected';
          break;
        case 'networkConnectFailed':
          if (networks.length > 0) state = 'failed';
          break;
        case 'networkDisconnected':
          if (networks.length > 0) state = 'connecting';
          break;
        case 'accessPointClosed':
          // Without a saved network it stays open, as on a fresh box.
          if (networks.length > 0) accessPoint = false;
          break;
        case 'bridgeConnection':
          if (bridge.code) {
            bridge.state = details.state;
            bridge.soloistDaysLeft = details.soloistDaysLeft ?? null;
          }
          break;
        case 'sdCardFull':
          sdFreeBytes = 0;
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
