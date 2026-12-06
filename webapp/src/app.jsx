import { useEffect, useState } from 'preact/hooks';

import { api, ApiError } from './api.js';
import { Settings } from './settings.jsx';
import { Spotify, SpotifyReturn, spotifyReturn } from './spotify.jsx';
import { Cards } from './cards.jsx';
import { SdFolders } from './sd.jsx';

const POLL_MS = 2000;

// Top level: decides between first run, login and the logged-in app.
export function App() {
  const [session, setSession] = useState(null); // GET /api/session
  const [failed, setFailed] = useState(false);

  const reload = () =>
    api
      .session()
      .then((s) => {
        setSession(s);
        setFailed(false);
      })
      .catch(() => setFailed(true));

  useEffect(() => {
    reload();
  }, []);

  // Back from connecting Spotify (the relay page sent the browser here),
  // possibly in a browser that is not logged in.
  if (spotifyReturn()) return <SpotifyReturn />;
  if (failed) {
    return (
      <Page title="Sanja Box">
        <p class="error">Die Box antwortet nicht.</p>
        <button onClick={reload}>Nochmal versuchen</button>
      </Page>
    );
  }
  if (!session) return <Page title="Sanja Box">Laden …</Page>;
  if (session.firstRun) return <FirstRun onDone={reload} />;
  if (!session.loggedIn) return <Login onDone={reload} />;
  return <Home parent={session.parent} onLoggedOut={reload} />;
}

export function Page({ title, children }) {
  return (
    <main>
      <h1>{title}</h1>
      {children}
    </main>
  );
}

export function Field({ label, type = 'text', value, onInput, autocomplete, hint }) {
  return (
    <label>
      {label}
      <input
        type={type}
        value={value}
        autocomplete={autocomplete}
        autocapitalize="off"
        autocorrect="off"
        spellcheck={false}
        onInput={(e) => onInput(e.currentTarget.value)}
      />
      {hint && <small>{hint}</small>}
    </label>
  );
}

// Runs an async form action and keeps busy/error state for the form.
export function useSubmit(action, messages) {
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState('');
  const submit = async (event) => {
    event.preventDefault();
    setBusy(true);
    setError('');
    try {
      await action();
    } catch (e) {
      const code = e instanceof ApiError ? e.code : undefined;
      setError(messages[code] ?? 'Das hat nicht geklappt. Bitte nochmal versuchen.');
    } finally {
      setBusy(false);
    }
  };
  return { busy, error, setError, submit };
}

function FirstRun({ onDone }) {
  const [name, setName] = useState('');
  const [password, setPassword] = useState('');
  const [repeat, setRepeat] = useState('');
  const form = useSubmit(
    async () => {
      if (password !== repeat) throw new ApiError(400, 'mismatch');
      await api.firstRun(name.trim(), password);
      await onDone();
    },
    {
      mismatch: 'Die Passwörter sind nicht gleich.',
      invalid: 'Bitte einen Namen und ein Passwort mit mindestens 8 Zeichen eingeben.',
      'already-set-up': 'Die Box ist schon eingerichtet. Bitte anmelden.',
    },
  );

  return (
    <Page title="Willkommen!">
      <p>Lege zuerst dein Elternkonto an. Damit meldest du dich später in dieser App an.</p>
      <form onSubmit={form.submit}>
        <Field label="Dein Name" value={name} onInput={setName} autocomplete="username" />
        <Field
          label="Passwort"
          type="password"
          value={password}
          onInput={setPassword}
          autocomplete="new-password"
          hint="Mindestens 8 Zeichen"
        />
        <Field
          label="Passwort wiederholen"
          type="password"
          value={repeat}
          onInput={setRepeat}
          autocomplete="new-password"
        />
        {form.error && <p class="error">{form.error}</p>}
        <button disabled={form.busy}>Elternkonto anlegen</button>
      </form>
    </Page>
  );
}

function Login({ onDone }) {
  const [name, setName] = useState('');
  const [password, setPassword] = useState('');
  const form = useSubmit(
    async () => {
      await api.login(name.trim(), password);
      await onDone();
    },
    {
      'wrong-credentials': 'Name oder Passwort stimmt nicht.',
      invalid: 'Bitte Name und Passwort eingeben.',
    },
  );

  return (
    <Page title="Anmelden">
      <form onSubmit={form.submit}>
        <Field label="Name" value={name} onInput={setName} autocomplete="username" />
        <Field label="Passwort" type="password" value={password} onInput={setPassword} autocomplete="current-password" />
        {form.error && <p class="error">{form.error}</p>}
        <button disabled={form.busy}>Anmelden</button>
      </form>
    </Page>
  );
}

// The sections of the logged-in app, in the order of the navigation. Each
// view gets onUnauthorized, to call when the session has ended.
const SECTIONS = [
  { id: 'jetzt', title: 'Jetzt', View: Jetzt },
  { id: 'cards', title: 'Cards', View: Cards },
  { id: 'sd', title: 'SD-Karte', View: SdFolders },
  { id: 'einstellungen', title: 'Einstellungen', View: SettingsSection },
];

// The open section lives in the URL hash, so a reload keeps it.
function useSection() {
  const current = () => SECTIONS.find((s) => `#${s.id}` === location.hash) ?? SECTIONS[0];
  const [section, setSection] = useState(current);
  useEffect(() => {
    const onHashChange = () => setSection(current());
    addEventListener('hashchange', onHashChange);
    return () => removeEventListener('hashchange', onHashChange);
  }, []);
  return section;
}

function Home({ parent, onLoggedOut }) {
  const section = useSection();
  const logout = async () => {
    await api.logout().catch(() => {});
    onLoggedOut();
  };

  return (
    <Page title="Sanja Box">
      <p class="who">
        Angemeldet als <strong>{parent}</strong>{' '}
        <button class="link" onClick={logout}>
          Abmelden
        </button>
      </p>
      <nav>
        {SECTIONS.map((s) => (
          <a key={s.id} href={`#${s.id}`} class={s === section ? 'active' : ''}>
            {s.title}
          </a>
        ))}
      </nav>
      <section.View parent={parent} onUnauthorized={onLoggedOut} />
    </Page>
  );
}

// Calls load now and every intervalMs; a 401 ends the session.
function usePolling(load, intervalMs, onUnauthorized) {
  const [data, setData] = useState(null);
  const [failed, setFailed] = useState(false);
  useEffect(() => {
    let stopped = false;
    const reload = () =>
      load()
        .then((d) => {
          if (stopped) return;
          setData(d);
          setFailed(false);
        })
        .catch((e) => {
          if (stopped) return;
          if (e instanceof ApiError && e.status === 401) onUnauthorized();
          else setFailed(true);
        });
    reload();
    const timer = setInterval(reload, intervalMs);
    return () => {
      stopped = true;
      clearInterval(timer);
    };
  }, []);
  return { data, failed };
}

const STATUS_POLL_MS = 5000;

const PLAY_STATE_TEXT = {
  playing: 'Spielt',
  paused: 'Pausiert',
};

function formatTime(ms) {
  const seconds = Math.floor(ms / 1000);
  return `${Math.floor(seconds / 60)}:${String(seconds % 60).padStart(2, '0')}`;
}

// "Jetzt": what the box is doing, read-only.
function Jetzt({ onUnauthorized }) {
  const { data: status, failed } = usePolling(api.status, STATUS_POLL_MS, onUnauthorized);

  if (!status) return <section>{failed ? <p class="error">Die Box antwortet nicht.</p> : <p>Laden …</p>}</section>;

  return (
    <section>
      <h2>Jetzt</h2>
      {status.state === 'stopped' ? (
        <p>Gerade läuft nichts.</p>
      ) : (
        <dl class="status">
          <dt>Karte</dt>
          <dd>
            {status.card.name} <small>{PLAY_STATE_TEXT[status.state]}</small>
          </dd>
          <dt>Titel</dt>
          <dd>
            {status.track.name}
            <small>
              {/* A Spotify Context does not tell its length: count 0. */}
              Titel {status.track.number}
              {status.track.count > 0 && ` von ${status.track.count}`}
              {status.track.durationMs > 0 &&
                ` · ${formatTime(status.track.elapsedMs)} / ${formatTime(status.track.durationMs)}`}
            </small>
          </dd>
        </dl>
      )}
      <dl class="status">
        <dt>Akku</dt>
        <dd>{status.battery ? <Battery battery={status.battery} /> : <small>noch nicht gemessen</small>}</dd>
      </dl>
      {failed && <p class="error">Die Box antwortet gerade nicht.</p>}
    </section>
  );
}

function Battery({ battery }) {
  return <span>{battery.percent} %</span>;
}

function SettingsSection({ parent, onUnauthorized }) {
  return (
    <>
      <Settings onUnauthorized={onUnauthorized} />
      <Wifi onUnauthorized={onUnauthorized} />
      <Spotify onUnauthorized={onUnauthorized} />
      <Parents parent={parent} onUnauthorized={onUnauthorized} />
      <section>
        <h2>Firmware</h2>
        <Firmware onUnauthorized={onUnauthorized} />
      </section>
    </>
  );
}

const MAX_PARENTS = 2;

// A list entry with "Löschen" that asks before it deletes. remove() runs the
// deletion; question is what to ask.
function DeletableItem({ children, question, remove, messages }) {
  const [asking, setAsking] = useState(false);
  const action = useSubmit(async () => {
    await remove();
    setAsking(false);
  }, messages);
  return (
    <li>
      {children}{' '}
      {!asking && (
        <button type="button" class="link" onClick={() => setAsking(true)}>
          Löschen
        </button>
      )}
      {asking && (
        <p class="buttons">
          <span>{question}</span>
          <button type="button" class="danger" disabled={action.busy} onClick={action.submit}>
            Ja, löschen
          </button>
          <button type="button" class="secondary" onClick={() => setAsking(false)}>
            Nein
          </button>
        </p>
      )}
      {action.error && <p class="error">{action.error}</p>}
    </li>
  );
}

const PARENT_DELETE_ERRORS = {
  'last-parent': 'Das letzte Elternkonto kann nicht gelöscht werden.',
  'not-found': 'Dieses Elternkonto gibt es nicht mehr.',
};

function Parents({ parent, onUnauthorized }) {
  const [parents, setParents] = useState(null);

  const reload = () =>
    api
      .parents()
      .then((p) => setParents(p.parents))
      .catch((e) => {
        if (e instanceof ApiError && e.status === 401) onUnauthorized();
      });

  useEffect(() => {
    reload();
  }, []);

  if (!parents) return <section>Laden …</section>;

  return (
    <section>
      <h2>Elternkonten</h2>
      <ul class="networks">
        {parents.map((p) =>
          parents.length > 1 ? (
            <DeletableItem
              key={p.name}
              question={
                p.name === parent
                  ? `Dein Elternkonto „${p.name}“ wirklich löschen? Du wirst danach abgemeldet.`
                  : `Elternkonto „${p.name}“ wirklich löschen? Es wird auf allen Geräten sofort abgemeldet.`
              }
              remove={async () => {
                await api.deleteParent(p.name);
                if (p.name === parent) onUnauthorized();
                else await reload();
              }}
              messages={PARENT_DELETE_ERRORS}
            >
              {p.name}
              {p.name === parent && <small class="inline"> (du)</small>}
            </DeletableItem>
          ) : (
            // The last Parent Account can only be removed by the reset below.
            <li key={p.name}>
              {p.name}
              {p.name === parent && <small class="inline"> (du)</small>}
            </li>
          ),
        )}
      </ul>
      {parents.length < MAX_PARENTS && <AddParent onAdded={reload} />}
      <p>
        <small>
          Passwort vergessen? Halte an der Box die Tasten Zurück, Play/Pause und Weiter zusammen 10 Sekunden lang
          gedrückt, bis der Ring weiß blinkt. Dann sind beide Elternkonten gelöscht und du legst in dieser App ein
          neues an. Karten und SD-Karte bleiben erhalten.
        </small>
      </p>
    </section>
  );
}

function AddParent({ onAdded }) {
  const [name, setName] = useState('');
  const [password, setPassword] = useState('');
  const form = useSubmit(
    async () => {
      await api.addParent(name.trim(), password);
      setName('');
      setPassword('');
      await onAdded();
    },
    {
      invalid: 'Bitte einen Namen und ein Passwort mit mindestens 8 Zeichen eingeben.',
      'name-taken': 'Diesen Namen gibt es schon.',
      full: 'Es gibt schon zwei Elternkonten.',
    },
  );

  return (
    <form onSubmit={form.submit}>
      <h3>Zweites Elternkonto anlegen</h3>
      <p>
        <small>Das zweite Elternkonto hat dieselben Rechte wie deins.</small>
      </p>
      <Field label="Name" value={name} onInput={setName} autocomplete="off" />
      <Field
        label="Passwort"
        type="password"
        value={password}
        onInput={setPassword}
        autocomplete="new-password"
        hint="Mindestens 8 Zeichen"
      />
      {form.error && <p class="error">{form.error}</p>}
      <button disabled={form.busy}>Elternkonto anlegen</button>
    </form>
  );
}

const RESTART_POLL_MS = 2000;
// A new image boots, checks itself and may roll back (two restarts).
const RESTART_TIMEOUT_MS = 120_000;

const FIRMWARE_ERRORS = {
  'not-firmware': 'Diese Datei ist keine Firmware für die Sanja Box. Bitte die Datei sanja-box.bin wählen.',
  'too-large': 'Die Datei ist zu groß für die Box.',
  incomplete: 'Die Übertragung ist abgebrochen. Bitte nochmal versuchen.',
  broken: 'Die Firmware-Datei ist beschädigt. Die Box läuft unverändert weiter.',
  restarting: 'Die Box startet gerade neu. Bitte kurz warten.',
  network: 'Die Verbindung zur Box ist abgebrochen. Bitte nochmal versuchen.',
};

function Firmware({ onUnauthorized }) {
  const [version, setVersion] = useState(null);
  const [file, setFile] = useState(null);
  const [progress, setProgress] = useState(null); // 0..1 while uploading
  const [phase, setPhase] = useState('idle'); // idle | uploading | restarting | done | rolled-back | lost
  const [error, setError] = useState('');

  useEffect(() => {
    api
      .firmware()
      .then((f) => setVersion(f.version))
      .catch((e) => {
        if (e instanceof ApiError && e.status === 401) onUnauthorized();
      });
  }, []);

  // After the upload the box restarts. Wait until it answers again, then
  // load the Web App afresh: the new firmware brings its own.
  const waitForRestart = (oldVersion, newVersion) => {
    const started = Date.now();
    const poll = async () => {
      try {
        const now = await api.firmware();
        // By 10 s the old firmware has certainly restarted (after 1.5 s).
        const restarted = Date.now() - started > 10_000;
        if (now.version === newVersion && (newVersion !== oldVersion || restarted)) {
          setPhase('done');
          setTimeout(() => window.location.reload(), 1500);
          return;
        }
        // The box answers with its old version once it has rolled back.
        if (now.version === oldVersion && restarted) {
          setPhase('rolled-back');
          return;
        }
      } catch {
        // still restarting
      }
      if (Date.now() - started > RESTART_TIMEOUT_MS) setPhase('lost');
      else setTimeout(poll, RESTART_POLL_MS);
    };
    setTimeout(poll, RESTART_POLL_MS);
  };

  const install = async (event) => {
    event.preventDefault();
    if (!file) return;
    setError('');
    setPhase('uploading');
    setProgress(0);
    try {
      const result = await api.uploadFirmware(file, setProgress);
      setPhase('restarting');
      waitForRestart(version, result.version);
    } catch (e) {
      if (e instanceof ApiError && e.status === 401) return onUnauthorized();
      setPhase('idle');
      setError(FIRMWARE_ERRORS[e?.code] ?? 'Das Update hat nicht geklappt. Bitte nochmal versuchen.');
    }
  };

  return (
    <form onSubmit={install}>
      <p>Installierte Version: {version ?? '…'}</p>
      {phase === 'uploading' && <progress value={progress ?? 0} max="1" />}
      {phase === 'restarting' && <p>Die Box installiert das Update und startet neu. Bitte warten …</p>}
      {phase === 'done' && <p class="success">Update installiert. Die App lädt neu …</p>}
      {phase === 'rolled-back' && (
        <p class="error">
          Die neue Firmware ist nicht richtig gestartet. Die Box läuft wieder mit Version {version}.
        </p>
      )}
      {phase === 'lost' && (
        <p class="error">
          Die Box meldet sich nicht mehr. Bitte die Seite neu laden. Hilft das nicht, die Box per USB neu
          bespielen (siehe Anleitung).
        </p>
      )}
      {error && <p class="error">{error}</p>}
      {(phase === 'idle' || phase === 'rolled-back') && (
        <>
          <label>
            Firmware-Datei (sanja-box.bin)
            <input type="file" accept=".bin,application/octet-stream" onChange={(e) => setFile(e.currentTarget.files[0] ?? null)} />
          </label>
          <small>Karten, Positionen und Einstellungen bleiben erhalten. Die Box startet dabei neu.</small>
          <button disabled={!file}>Firmware installieren</button>
        </>
      )}
    </form>
  );
}

const STATE_TEXT = {
  'not-configured': 'Noch kein WLAN eingetragen.',
  connecting: 'Verbinde …',
  connected: 'Verbunden.',
  failed: 'Keine Verbindung. Ist das Passwort richtig und das WLAN in Reichweite?',
};

function Wifi({ onUnauthorized }) {
  const [wifi, setWifi] = useState(null);

  const reload = () =>
    api
      .wifi()
      .then(setWifi)
      .catch((e) => {
        if (e instanceof ApiError && e.status === 401) onUnauthorized();
      });

  useEffect(() => {
    reload();
  }, []);

  // While the box is joining a network, or while the phone may still be on
  // the setup access point, keep the status fresh.
  const waiting = wifi && (wifi.state === 'connecting' || (wifi.accessPoint && wifi.state === 'connected'));
  useEffect(() => {
    if (!waiting) return undefined;
    const timer = setInterval(reload, POLL_MS);
    return () => clearInterval(timer);
  }, [waiting]);

  if (!wifi) return <section>Laden …</section>;

  const joinedDuringSetup = wifi.accessPoint && wifi.state === 'connected';
  return (
    <section>
      <h2>WLAN</h2>
      {joinedDuringSetup ? (
        <div class="success">
          <p>Die Box ist jetzt in deinem WLAN.</p>
          <p>
            Verbinde dein iPhone wieder mit deinem WLAN und öffne{' '}
            <a href="http://sanja-box.local/">sanja-box.local</a>. Dort meldest du dich mit deinem Elternkonto an.
          </p>
          <p>
            <small>Der Einrichtungs-Hotspot der Box schließt sich bald von selbst.</small>
          </p>
        </div>
      ) : (
        <p class={wifi.state === 'failed' ? 'error' : ''}>{STATE_TEXT[wifi.state]}</p>
      )}
      {wifi.networks.length > 0 && (
        <ul class="networks">
          {wifi.networks.map((n) => (
            <DeletableItem
              key={n.ssid}
              question={
                wifi.networks.length === 1
                  ? `WLAN „${n.ssid}“ wirklich löschen? Ohne gespeichertes WLAN öffnet die Box wieder den Hotspot „Sanja-Box“.`
                  : `WLAN „${n.ssid}“ wirklich löschen? Ist die Box gerade damit verbunden, wechselt sie in ein anderes gespeichertes WLAN.`
              }
              remove={async () => {
                await api.deleteNetwork(n.ssid);
                await reload();
              }}
              messages={{ 'not-found': 'Dieses WLAN ist nicht mehr gespeichert.' }}
            >
              {n.ssid}
            </DeletableItem>
          ))}
        </ul>
      )}
      {wifi.networks.length < 3 && <AddNetwork first={wifi.networks.length === 0} onAdded={reload} />}
      {wifi.networks.length > 0 && (
        <p>
          <small>
            Die Box verbindet sich mit dem stärksten gespeicherten WLAN in Reichweite. Unterwegs ein WLAN eintragen:
            Halte an der Box Zurück und Weiter zusammen 5 Sekunden lang gedrückt, bis der Ring weiß blinkt. Die Box
            öffnet dann 10 Minuten lang den Hotspot „Sanja-Box“.
          </small>
        </p>
      )}
    </section>
  );
}

function AddNetwork({ first, onAdded }) {
  const [ssid, setSsid] = useState('');
  const [password, setPassword] = useState('');
  const form = useSubmit(
    async () => {
      await api.addNetwork(ssid, password);
      setSsid('');
      setPassword('');
      await onAdded();
    },
    {
      invalid: 'Bitte den WLAN-Namen und ein Passwort mit 8 bis 63 Zeichen eingeben (leer bei offenem WLAN).',
      full: 'Es sind schon 3 WLANs gespeichert.',
    },
  );

  return (
    <form onSubmit={form.submit}>
      <h3>{first ? 'Dein WLAN eintragen' : 'Weiteres WLAN eintragen'}</h3>
      <Field label="WLAN-Name" value={ssid} onInput={setSsid} />
      <Field label="WLAN-Passwort" type="password" value={password} onInput={setPassword} autocomplete="off" />
      {form.error && <p class="error">{form.error}</p>}
      <button disabled={form.busy}>Speichern und verbinden</button>
    </form>
  );
}
