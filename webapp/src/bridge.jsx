// Einstellungen → Spotify: pairing the box with the Spotify Bridge at home
// (ADR 0005) with the code the bridge shows. Hidden on a box built without
// the bridge, which answers 404.

import { useEffect, useState } from 'preact/hooks';

import { api, ApiError } from './api.js';
import { Field, useSubmit } from './app.jsx';

const REFRESH_MS = 3000;

const STATE_TEXT = {
  'not-paired': 'Noch nicht verbunden. Gib den Code ein, den die Bridge anzeigt.',
  connecting: 'Die Box sucht die Bridge …',
  unreachable:
    'Die Bridge ist nicht erreichbar. Ist sie eingeschaltet und im selben Heimnetz wie die Box? Die Box versucht es von selbst weiter.',
  'wrong-code': 'Die Bridge lehnt den Code ab. Bitte prüfe ihn und gib ihn nochmal ein.',
  incompatible: 'Box und Bridge passen nicht zusammen. Bitte bringe beide auf den neuesten Stand.',
  'not-logged-in':
    'Die Bridge ist verbunden, aber noch nicht bei Spotify angemeldet. Wähle in der Spotify-App deines Kindes einmal „Sanja Box“ als Gerät aus.',
  ready: 'Die Bridge ist bereit.',
};
const PROBLEMS = ['unreachable', 'wrong-code', 'incompatible'];

export function Bridge({ onUnauthorized }) {
  const [state, setState] = useState(null);

  const reload = () =>
    api
      .bridge()
      .then((bridge) => setState(bridge.state))
      .catch((e) => {
        if (e instanceof ApiError && e.status === 401) onUnauthorized();
        if (e instanceof ApiError && e.status === 404) setState('unavailable');
      });

  // The box connects in the background, so its state changes by itself.
  useEffect(() => {
    if (state === 'unavailable') return undefined;
    if (state === null) reload();
    const timer = setInterval(reload, REFRESH_MS);
    return () => clearInterval(timer);
  }, [state]);

  if (state === null || state === 'unavailable') return null;
  return (
    <>
      <h3>Spotify-Bridge</h3>
      <p class={PROBLEMS.includes(state) ? 'error' : state === 'ready' ? 'success' : ''}>{STATE_TEXT[state]}</p>
      {(state === 'not-paired' || state === 'wrong-code') && <Pair onDone={setState} />}
      {state !== 'not-paired' && <Unpair onDone={reload} />}
    </>
  );
}

function Pair({ onDone }) {
  const [code, setCode] = useState('');
  const form = useSubmit(async () => onDone((await api.pairBridge(code)).state), {
    invalid: 'Der Code besteht aus 12 Buchstaben und Ziffern, z. B. ABCD-EFGH-2345. I, O, 0 und 1 kommen nicht vor.',
  });
  return (
    <form onSubmit={form.submit}>
      <Field label="Code der Bridge" value={code} onInput={setCode} autocomplete="off" />
      {form.error && <p class="error">{form.error}</p>}
      <button disabled={form.busy || !code.trim()}>Verbinden</button>
    </form>
  );
}

function Unpair({ onDone }) {
  const form = useSubmit(async () => {
    if (!confirm('Bridge wirklich trennen? Spotify-Karten spielen dann nicht mehr.')) return;
    await api.unpairBridge();
    await onDone();
  }, {});
  return (
    <form onSubmit={form.submit}>
      {form.error && <p class="error">{form.error}</p>}
      <button class="secondary" disabled={form.busy}>
        Trennen
      </button>
    </form>
  );
}
