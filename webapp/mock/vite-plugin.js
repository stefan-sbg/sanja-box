// Serves the mock box under /api/ in the Vite dev server (`npm run dev`), so
// the Web App runs without a box. State lives in memory until the dev server
// restarts.
//
// To feel like the real box, a saved network "joins" after 2 s, unless its
// password contains "falsch", which fails. The access point then closes after
// 60 s, as on the box. After "Card hinzufügen", a Card with a new UID is
// "placed" after 3 s. The SD card holds a few demo folders.

import { createMockBox } from './box.js';

const JOIN_DELAY_MS = 2000;
const ACCESS_POINT_GRACE_MS = 60_000;
const CARD_PLACED_AFTER_MS = 3000;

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

function readBody(req) {
  return new Promise((resolve, reject) => {
    let body = '';
    req.setEncoding('utf8');
    req.on('data', (chunk) => (body += chunk));
    req.on('end', () => resolve(body));
    req.on('error', reject);
  });
}

export function mockBox() {
  const box = createMockBox({ sd: DEMO_SD });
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
      // So "Jetzt" has a battery level to show.
      box.simulate('batteryMeasured', { millivolts: 3280 });
      server.middlewares.use(async (req, res, next) => {
        if (!req.url.startsWith('/api/')) return next();
        const body = await readBody(req);
        const response = box.handle({ method: req.method, path: req.url, cookie: req.headers.cookie, body });

        if (req.method === 'POST' && req.url === '/api/wifi/networks' && response.status === 201) {
          pretendToJoin(response.body.ssid);
        }
        // Skip Spotify and the relay page: "consent" at once and come back
        // through the callback, as the relay page would.
        if (req.method === 'POST' && req.url === '/api/spotify/authorize' && response.status === 200) {
          const state = new URL(response.body.url).searchParams.get('state');
          response.body.url = `/api/spotify/callback?code=mock&state=${encodeURIComponent(state)}`;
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
