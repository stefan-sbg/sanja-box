// Serves the mock box under /api/ in the Vite dev server (`npm run dev`), so
// the Web App runs without a box. State lives in memory until the dev server
// restarts.
//
// To feel like the real box, a saved network "joins" after 2 s, unless its
// password contains "falsch", which fails. The access point then closes after
// 60 s, as on the box. After "Card hinzufügen", a Card with a new UID is
// "placed" after 3 s. The SD card holds a few demo folders. The battery reads
// as a little over half full. An uploaded firmware image "restarts" the box
// after 4 s, which then reports the new version. A Spotify Bridge answers a
// Pairing Code after 3 s; a code ending in 2, 3, 4 or 5 shows a problem.

import { createMockBox } from './box.js';

const JOIN_DELAY_MS = 2000;
const ACCESS_POINT_GRACE_MS = 60_000;
const CARD_PLACED_AFTER_MS = 3000;
const BRIDGE_ANSWERS_AFTER_MS = 3000;
const BRIDGE_OUTCOMES = { 2: 'unreachable', 3: 'wrong-code', 4: 'incompatible', 5: 'not-logged-in', 7: 'not-logged-in' };
const SOLOIST_DAYS = { 2: null, 3: null, 4: null, 6: 10, 7: 0 }; // 6: expires soon, 7: has expired

const DEMO_SD = {
  '/Bobo Siebenschläfer': ['01 Bobo geht schlafen.mp3', '02 Bobo im Zoo.mp3'],
  '/Hörspiele/Das Sams': ['Sams 1.mp3', 'Sams 2.mp3', 'Sams 10.mp3'],
  '/Hörspiele/Leer': [],
  '/Musik/Kinderlieder': ['Alle meine Entchen.mp3'],
};

const randomUid = () =>
  Array.from({ length: 7 }, () => Math.floor(Math.random() * 256).toString(16).padStart(2, '0'))
    .join('')
    .toUpperCase();

const RESTART_DELAY_MS = 4000;

// The body as a Buffer (firmware uploads are binary).
function readBody(req) {
  return new Promise((resolve, reject) => {
    const chunks = [];
    req.on('data', (chunk) => chunks.push(chunk));
    req.on('end', () => resolve(Buffer.concat(chunks)));
    req.on('error', reject);
  });
}

export function mockBox() {
  // SANJA_MOCK_SPOTIFY=0 npm run dev: a box built without Spotify.
  // SANJA_MOCK_BRIDGE=1 npm run dev: a box built for the Spotify Bridge.
  const box = createMockBox({
    sd: DEMO_SD,
    spotify: process.env.SANJA_MOCK_SPOTIFY !== '0',
    bridge: process.env.SANJA_MOCK_BRIDGE === '1',
  });
  box.simulate('batteryMeasured', { millivolts: 3280 });
  let closeAccessPoint;

  function pretendToJoin(ssid) {
    clearTimeout(closeAccessPoint);
    setTimeout(() => {
      if (box.networkPassword(ssid)?.includes('falsch')) {
        box.simulate('networkConnectFailed');
        return;
      }
      box.simulate('networkConnected');
      closeAccessPoint = setTimeout(() => box.simulate('accessPointClosed'), ACCESS_POINT_GRACE_MS);
    }, JOIN_DELAY_MS);
  }

  return {
    name: 'sanja-box-mock',
    apply: 'serve',
    configureServer(server) {
      server.middlewares.use(async (req, res, next) => {
        if (!req.url.startsWith('/api/')) return next();
        const raw = await readBody(req);
        const upload = req.method === 'POST' && req.url === '/api/firmware';
        const body = upload ? raw : raw.toString('utf8');
        const response = box.handle({ method: req.method, path: req.url, cookie: req.headers.cookie, body });

        if (upload && response.status === 202) {
          setTimeout(() => box.simulate('restarted'), RESTART_DELAY_MS);
        }

        if (req.method === 'POST' && req.url === '/api/wifi/networks' && response.status === 201) {
          pretendToJoin(response.body.ssid);
        }
        // A deleted network may be the one the box is on: it leaves it and
        // joins another saved one, if any.
        if (req.method === 'DELETE' && req.url.startsWith('/api/wifi/networks/') && response.status === 204) {
          box.simulate('networkDisconnected');
          pretendToJoin('');
        }
        // Skip Spotify and the relay page: "consent" at once and come back
        // through the callback, as the relay page would.
        if (req.method === 'POST' && req.url === '/api/spotify/authorize' && response.status === 200) {
          const state = new URL(response.body.url).searchParams.get('state');
          response.body.url = `/api/spotify/callback?code=mock&state=${encodeURIComponent(state)}`;
        }
        // Pairing: the last character of the code picks the outcome.
        if (req.method === 'PUT' && req.url === '/api/spotify/bridge' && response.status === 200) {
          const last = JSON.parse(body).code.replace(/[ -]/g, '').at(-1);
          const state = BRIDGE_OUTCOMES[last] ?? 'ready';
          const soloistDaysLeft = SOLOIST_DAYS[last] ?? 90;
          const answer = () => box.simulate('bridgeConnection', { state, soloistDaysLeft });
          setTimeout(answer, BRIDGE_ANSWERS_AFTER_MS);
        }
        if (req.method === 'POST' && req.url === '/api/cards/learning' && response.status === 200) {
          setTimeout(() => box.simulate('cardPlaced', { uid: randomUid() }), CARD_PLACED_AFTER_MS);
        }
        // So "Jetzt" has something to show: a newly saved Card is placed again
        // and plays.
        const savedCard = /^\/api\/cards\/([0-9A-Fa-f]+)$/.exec(req.url);
        if (req.method === 'PUT' && savedCard && response.status === 201) {
          setTimeout(() => box.simulate('cardPlaced', { uid: savedCard[1].toUpperCase() }), CARD_PLACED_AFTER_MS);
        }

        res.statusCode = response.status;
        if (response.setCookie) res.setHeader('Set-Cookie', response.setCookie);
        if (response.location) res.setHeader('Location', response.location);
        if (response.body === undefined) return res.end();
        res.setHeader('Content-Type', 'application/json');
        res.end(JSON.stringify(response.body));
      });
    },
  };
}
