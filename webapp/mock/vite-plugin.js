// Serves the mock box under /api/ in the Vite dev server (`npm run dev`), so
// the Web App runs without a box. State lives in memory until the dev server
// restarts.
//
// To feel like the real box, a saved network "joins" after 2 s, unless its
// password contains "falsch", which fails. The access point then closes after
// 60 s, as on the box. An uploaded firmware image "restarts" the box after
// 4 s, which then reports the new version.

import { createMockBox } from './box.js';

const JOIN_DELAY_MS = 2000;
const ACCESS_POINT_GRACE_MS = 60_000;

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
  const box = createMockBox();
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

        res.statusCode = response.status;
        if (response.setCookie) res.setHeader('Set-Cookie', response.setCookie);
        if (response.body === undefined) return res.end();
        res.setHeader('Content-Type', 'application/json');
        res.end(JSON.stringify(response.body));
      });
    },
  };
}
