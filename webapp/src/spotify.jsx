// Einstellungen → Spotify: connecting the Child's Spotify Account (ADR 0002).
// The Parent enters the Client ID of their own Spotify developer app, then
// "Verbinden" opens Spotify's authorization page. Spotify redirects to the
// relay page on GitHub Pages, which sends the browser back to the box
// (/api/spotify/callback), and the box redirects to /?spotify=<outcome>.

import { useEffect, useState } from 'preact/hooks';

import { api, ApiError } from './api.js';
import { Field, Page, useSubmit } from './app.jsx';
import { Bridge, useBridgeAvailable } from './bridge.jsx';

const RETURN_TEXT = {
  connected: 'Spotify ist verbunden.',
  'wrong-state':
    'Diese Anmeldung ist abgelaufen oder gehört nicht zu dieser Box. Bitte in der App nochmal auf „Verbinden“ tippen.',
  denied: 'Die Anmeldung bei Spotify wurde abgebrochen.',
  failed:
    'Spotify hat die Verbindung abgelehnt oder war nicht erreichbar. Stimmt die Client ID, und ist das Spotify-Konto deines Kindes in deiner Spotify-App freigeschaltet?',
};

// The outcome the box reported after the relay page, if this is that visit.
export function spotifyReturn() {
  return new URLSearchParams(location.search).get('spotify');
}

// Shown after Spotify, often in a Safari window apart from the home-screen
// app (iOS gives it its own cookies), so it needs no login.
export function SpotifyReturn() {
  const outcome = spotifyReturn();
  const ok = outcome === 'connected';
  return (
    <Page title="Spotify">
      <p class={ok ? 'success' : 'error'}>{RETURN_TEXT[outcome] ?? RETURN_TEXT.failed}</p>
      <p>Du kannst dieses Fenster schließen und zur Sanja-Box-App zurückkehren.</p>
      <button onClick={() => location.replace('/')}>Zur App</button>
    </Page>
  );
}

// Whether the box has Spotify: one built without it (CONFIG_SANJA_SPOTIFY
// off) has no /api/spotify and answers 404. null until the box answered.
export function useSpotifyAvailable() {
  const [available, setAvailable] = useState(null);
  useEffect(() => {
    api.spotify().then(
      () => setAvailable(true),
      (e) => setAvailable(!(e instanceof ApiError && e.status === 404)),
    );
  }, []);
  return available;
}

const STATUS_TEXT = {
  'not-configured': 'Noch nicht eingerichtet.',
  'not-connected': 'Noch kein Spotify-Konto verbunden.',
  connected: 'Das Spotify-Konto deines Kindes ist verbunden.',
};

export function Spotify({ onUnauthorized }) {
  const [spotify, setSpotify] = useState(null);
  const hasBridge = useBridgeAvailable();

  const reload = () =>
    api
      .spotify()
      .then(setSpotify)
      .catch((e) => {
        if (e instanceof ApiError && e.status === 401) onUnauthorized();
        if (e instanceof ApiError && e.status === 404) setSpotify({ connection: 'unavailable' });
      });

  useEffect(() => {
    reload();
    // Connecting finishes in another window; refresh when the app is back.
    const onVisible = () => document.visibilityState === 'visible' && reload();
    document.addEventListener('visibilitychange', onVisible);
    return () => document.removeEventListener('visibilitychange', onVisible);
  }, []);

  if (!spotify) return <section>Laden …</section>;
  if (spotify.connection === 'unavailable') return null; // a box built without Spotify

  const connected = spotify.connection === 'connected';
  return (
    <section>
      <h2>Spotify</h2>
      <p>{STATUS_TEXT[spotify.connection]}</p>
      {connected ? (
        <>
          {hasBridge === false && (
            <p>
              <small>
                <Pairing />
              </small>
            </p>
          )}
          <Disconnect onDone={reload} />
        </>
      ) : (
        <>
          {spotify.connection === 'not-connected' && <Connect />}
          <Guide redirectUri={spotify.redirectUri} open={spotify.connection === 'not-configured'} />
        </>
      )}
      <ClientId current={spotify.clientId} connected={connected} onSaved={setSpotify} />
      <Bridge onUnauthorized={onUnauthorized} />
    </section>
  );
}

function Connect() {
  const form = useSubmit(
    async () => {
      const { url } = await api.authorizeSpotify(location.origin);
      location.href = url;
    },
    { 'not-configured': 'Bitte zuerst die Client ID eintragen.' },
  );
  return (
    <form onSubmit={form.submit}>
      <p>
        <small>Melde dich gleich bei Spotify mit dem Konto deines Kindes an, nicht mit deinem eigenen.</small>
      </p>
      {form.error && <p class="error">{form.error}</p>}
      <button disabled={form.busy}>Verbinden</button>
    </form>
  );
}

function Disconnect({ onDone }) {
  const form = useSubmit(async () => {
    if (!confirm('Spotify-Konto wirklich trennen? Spotify-Karten spielen dann nicht mehr.')) return;
    await api.disconnectSpotify();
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

function ClientId({ current, connected, onSaved }) {
  const [clientId, setClientId] = useState(current);
  const form = useSubmit(
    async () => {
      const value = clientId.trim();
      if (connected && value !== current && !confirm('Mit einer anderen Client ID wird Spotify getrennt. Weiter?')) {
        return;
      }
      onSaved(await api.setSpotifyClientId(value));
    },
    { invalid: 'Die Client ID besteht aus 32 Zeichen (Ziffern und Buchstaben a–f).' },
  );
  return (
    <form onSubmit={form.submit}>
      <Field label="Client ID deiner Spotify-App" value={clientId} onInput={setClientId} autocomplete="off" />
      {form.error && <p class="error">{form.error}</p>}
      <button class={current ? 'secondary' : ''} disabled={form.busy || clientId.trim() === current}>
        Client ID speichern
      </button>
    </form>
  );
}

// Once, so the box can play Spotify itself: the Child's Spotify app pairs
// with the box's Spotify Connect receiver (cspot). With the Spotify Bridge the
// bridge is what has to be paired, see bridge.jsx.
function Pairing() {
  return (
    <>
      Einmalig, damit die Box selbst Spotify spielen kann: Öffne auf einem Handy im selben WLAN die Spotify-App mit
      dem Konto deines Kindes, tippe auf das Geräte-Symbol und wähle <strong>„Sanja Box“</strong>. Danach meldet
      sich die Box selbst an.
    </>
  );
}

function Guide({ redirectUri, open }) {
  return (
    <details open={open}>
      <summary>So richtest du Spotify ein (einmalig)</summary>
      <ol class="guide">
        <li>
          Öffne <a href="https://developer.spotify.com/dashboard">developer.spotify.com/dashboard</a> und melde dich
          mit <strong>deinem eigenen</strong> Spotify-Konto an. Dafür brauchst du Spotify Premium.
        </li>
        <li>
          Tippe auf „Create app“. Name und Beschreibung sind egal, z. B. „Sanja Box“. Trage als „Redirect URI“
          genau diese Adresse ein (mit dem Schrägstrich am Ende):
          <code class="copy">{redirectUri}</code>
          Wähle bei den APIs „Web API“ aus und speichere.
        </li>
        <li>
          Deine App läuft im Entwicklungsmodus: Nur Spotify-Konten, die du freischaltest, dürfen sie benutzen
          (höchstens 5). Öffne in der App „User Management“ und trage den Namen und die E-Mail-Adresse des
          Spotify-Kontos deines Kindes ein.
        </li>
        <li>
          Öffne „Settings“, kopiere die <strong>Client ID</strong> und trage sie unten ein. Das Client Secret
          wird hier nicht eingetragen.
        </li>
        <li>
          Tippe auf „Verbinden“ und melde dich bei Spotify mit dem Konto <strong>deines Kindes</strong> an. Ist dort
          schon dein eigenes Konto angemeldet, melde es vorher ab („Nicht du?“). Dein Handy muss dabei im selben WLAN
          sein wie die Box.
        </li>
        <li>
          <Pairing />
        </li>
      </ol>
    </details>
  );
}
