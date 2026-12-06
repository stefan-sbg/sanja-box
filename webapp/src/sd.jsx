// The SD section: SD Folders and their files. Parents create folders,
// upload MP3s (one request per file, with progress) and delete files and
// folders. Renaming and moving are not offered: for large collections,
// copying on a PC is faster.

import { useEffect, useState } from 'preact/hooks';

import { api, ApiError } from './api.js';
import { Field, useSubmit } from './app.jsx';

const FOLDER_NAME_RULES = 'Bitte einen Namen ohne / \\ : * ? " < > | eingeben, der nicht mit einem Punkt beginnt.';

function formatBytes(bytes) {
  if (bytes >= 1024 ** 3) return `${(bytes / 1024 ** 3).toFixed(1).replace('.', ',')} GB`;
  if (bytes >= 1024 ** 2) return `${Math.round(bytes / 1024 ** 2)} MB`;
  return `${Math.round(bytes / 1024)} KB`;
}

const tracksText = (n) => (n === 1 ? '1 Titel' : `${n} Titel`);

export function SdFolders({ onUnauthorized }) {
  const [sd, setSd] = useState(null);
  const [failed, setFailed] = useState(false);
  const [open, setOpen] = useState(null); // name of the folder shown

  const handle = (e) => {
    if (e instanceof ApiError && e.status === 401) onUnauthorized();
    else setFailed(true);
  };
  const reload = () =>
    api
      .sdFolders()
      .then((s) => {
        setSd(s);
        setFailed(false);
      })
      .catch(handle);

  useEffect(() => {
    reload();
  }, []);

  if (open !== null) {
    return (
      <Folder
        name={open}
        onClose={() => {
          setOpen(null);
          reload();
        }}
        onError={handle}
      />
    );
  }

  return (
    <section>
      <h2>SD-Karte</h2>
      {failed && <p class="error">Die SD-Karte lässt sich gerade nicht lesen.</p>}
      {!sd && !failed && <p>Laden …</p>}
      {sd && (
        <>
          {sd.folders.length === 0 ? (
            <p>Noch keine Ordner auf der SD-Karte.</p>
          ) : (
            <ul class="folders">
              {sd.folders.map((f) => (
                <li key={f.name}>
                  <button class="link" onClick={() => setOpen(f.name)}>
                    {f.name}
                  </button>{' '}
                  <small>{tracksText(f.tracks)}</small>
                </li>
              ))}
            </ul>
          )}
          <p>
            <small>{formatBytes(sd.freeBytes)} frei</small>
          </p>
          <CreateFolder onCreated={(name) => setOpen(name)} />
        </>
      )}
    </section>
  );
}

function CreateFolder({ onCreated }) {
  const [name, setName] = useState('');
  const form = useSubmit(
    async () => {
      const created = await api.createSdFolder(name.trim());
      setName('');
      onCreated(created.name);
    },
    {
      invalid: FOLDER_NAME_RULES,
      exists: 'Diesen Ordner gibt es schon.',
    },
  );
  return (
    <form onSubmit={form.submit}>
      <h3>Neuer Ordner</h3>
      <Field label="Name" value={name} onInput={setName} hint="Zum Beispiel der Name des Albums oder Hörbuchs" />
      {form.error && <p class="error">{form.error}</p>}
      <button disabled={form.busy}>Ordner anlegen</button>
    </form>
  );
}

const UPLOAD_ERRORS = {
  invalid: 'nur MP3-Dateien mit gültigem Namen',
  exists: 'schon vorhanden',
  'no-space': 'die SD-Karte ist voll',
  network: 'Verbindung unterbrochen',
};

function Folder({ name, onClose, onError }) {
  const [files, setFiles] = useState(null);
  const [missing, setMissing] = useState(false);
  const [upload, setUpload] = useState(null); // { index, count, file, fraction }
  const [results, setResults] = useState([]); // [{ file, error? }] of the last upload
  const [busy, setBusy] = useState(false);

  const reload = () =>
    api
      .sdFolder(name)
      .then((f) => setFiles(f.files))
      .catch((e) => {
        if (e instanceof ApiError && e.status === 404) setMissing(true);
        else onError(e);
      });

  useEffect(() => {
    reload();
  }, [name]);

  // One file after the other: the box writes to the SD card piece by piece,
  // and sequential uploads keep that fast and the progress honest.
  const uploadAll = async (event) => {
    const chosen = [...event.currentTarget.files].sort((a, b) => a.name.localeCompare(b.name, 'de', { numeric: true }));
    event.currentTarget.value = '';
    if (chosen.length === 0) return;
    setBusy(true);
    const done = [];
    for (let i = 0; i < chosen.length; i++) {
      const file = chosen[i];
      setUpload({ index: i, count: chosen.length, file: file.name, fraction: 0 });
      try {
        await api.uploadSdFile(name, file, (fraction) =>
          setUpload({ index: i, count: chosen.length, file: file.name, fraction }),
        );
        done.push({ file: file.name });
      } catch (e) {
        if (e instanceof ApiError && e.status === 401) return onError(e);
        done.push({ file: file.name, error: UPLOAD_ERRORS[e.code] ?? 'Fehler beim Speichern' });
        if (e.code === 'no-space') break;
      }
    }
    setUpload(null);
    setResults(done);
    setBusy(false);
    reload();
  };

  const deleteFile = async (file) => {
    if (!confirm(`„${file}“ löschen?`)) return;
    setBusy(true);
    await api.deleteSdFile(name, file).catch(() => {});
    setBusy(false);
    reload();
  };

  const deleteFolder = async () => {
    const question =
      `Ordner „${name}“ mit allen Dateien löschen?\n\n` +
      'Karten, die diesen Ordner abspielen, spielen danach nichts mehr.';
    if (!confirm(question)) return;
    setBusy(true);
    await api.deleteSdFolder(name).catch(() => {});
    setBusy(false);
    onClose();
  };

  const failedUploads = results.filter((r) => r.error);
  return (
    <section>
      <p>
        <button class="link" onClick={onClose} disabled={upload !== null}>
          ← Alle Ordner
        </button>
      </p>
      <h2>{name}</h2>
      {missing && <p class="error">Diesen Ordner gibt es nicht mehr.</p>}
      {files && files.length === 0 && <p>Der Ordner ist leer.</p>}
      {files && files.length > 0 && (
        <ul class="files">
          {files.map((f) => (
            <li key={f.name}>
              <span>{f.name}</span>
              <button class="link danger" onClick={() => deleteFile(f.name)} disabled={busy}>
                Löschen
              </button>
            </li>
          ))}
        </ul>
      )}

      {upload ? (
        <div class="upload">
          <p>
            {upload.index + 1} von {upload.count}: {upload.file}
          </p>
          <progress max="1" value={(upload.index + upload.fraction) / upload.count} />
          <p>
            <small>Bitte die App offen lassen, bis alles hochgeladen ist. Die Box spielt dabei weiter.</small>
          </p>
        </div>
      ) : (
        files && (
          <label class="button">
            MP3s hochladen
            <input type="file" accept=".mp3,audio/mpeg" multiple hidden onChange={uploadAll} disabled={busy} />
          </label>
        )
      )}

      {results.length > 0 && !upload && (
        <p class={failedUploads.length ? 'error' : 'success'}>
          {results.length - failedUploads.length} von {results.length} Dateien hochgeladen.
          {failedUploads.map((r) => (
            <span key={r.file}>
              <br />
              {r.file}: {r.error}
            </span>
          ))}
        </p>
      )}

      {files && !upload && (
        <p>
          <button class="danger" onClick={deleteFolder} disabled={busy}>
            Ordner löschen
          </button>
        </p>
      )}
    </section>
  );
}
