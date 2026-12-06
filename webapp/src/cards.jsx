// The Cards section: learn a Card from the box, name it and pick its SD
// Folder; rename, reassign and delete Cards; export and import them.

import { useEffect, useRef, useState } from 'preact/hooks';

import { api, ApiError } from './api.js';
import { Field, useSubmit } from './app.jsx';

const LEARNING_POLL_MS = 1000;
const EXPORT_FILE = 'sanja-box-cards.json';

const byName = (a, b) => a.name.localeCompare(b.name, 'de', { numeric: true, sensitivity: 'base' });
// "04A1B2C3" -> "04 A1 B2 C3", as the box's log shows it.
const spacedUid = (uid) => uid.match(/../g).join(' ');

const CARD_ERRORS = {
  invalid: 'Bitte einen Namen und einen Ordner angeben.',
  full: 'Die Box kann keine weiteren Cards speichern.',
  'not-found': 'Diese Card gibt es nicht mehr.',
};

export function Cards({ onUnauthorized }) {
  const [cards, setCards] = useState(null);
  const [folders, setFolders] = useState([]);
  const [adding, setAdding] = useState(false);
  const [editing, setEditing] = useState(null); // uid

  const failed = (e) => {
    if (e instanceof ApiError && e.status === 401) onUnauthorized();
  };
  const reload = () =>
    Promise.all([api.cards(), api.sdFolders()])
      .then(([c, f]) => {
        setCards(c.cards);
        setFolders(f.folders.map((folder) => folder.path));
      })
      .catch(failed);

  useEffect(() => {
    reload();
  }, []);

  if (!cards) return <section>Laden …</section>;

  const edit = (uid) => {
    setAdding(false);
    setEditing(uid);
  };
  const done = async () => {
    setAdding(false);
    setEditing(null);
    await reload();
  };

  return (
    <section>
      <h2>Cards</h2>
      {cards.length === 0 && !adding && <p>Noch keine Card. Füge die erste hinzu.</p>}
      {cards.length > 0 && (
        <ul class="cards">
          {[...cards].sort(byName).map((card) =>
            editing === card.uid ? (
              <li key={card.uid}>
                <CardForm card={card} folders={folders} onDone={done} onCancel={() => setEditing(null)} />
              </li>
            ) : (
              <li key={card.uid}>
                <div class="row">
                  <strong>{card.name}</strong>
                  <button class="link" onClick={() => edit(card.uid)}>
                    Bearbeiten
                  </button>
                </div>
                <small>{card.content.path}</small>
                {card.missing && <small class="missing">Ordner fehlt oder enthält keine MP3s</small>}
              </li>
            ),
          )}
        </ul>
      )}
      {adding ? (
        <AddCard
          cards={cards}
          folders={folders}
          onDone={done}
          onEdit={edit}
          onCancel={() => setAdding(false)}
          onUnauthorized={onUnauthorized}
        />
      ) : (
        <button
          onClick={() => {
            setEditing(null);
            setAdding(true);
          }}
        >
          Card hinzufügen
        </button>
      )}
      <Backup onImported={reload} onUnauthorized={onUnauthorized} />
    </section>
  );
}

// "Card hinzufügen": the box waits for a Card; once placed, it is named and
// assigned here.
function AddCard({ cards, folders, onDone, onEdit, onCancel, onUnauthorized }) {
  const [learning, setLearning] = useState(null);
  const [error, setError] = useState('');

  useEffect(() => {
    let stopped = false;
    let timer;
    const poll = (status) => {
      if (stopped) return;
      setLearning(status);
      if (status.state === 'waiting') timer = setTimeout(() => api.learning().then(poll, fail), LEARNING_POLL_MS);
    };
    const fail = (e) => {
      if (e instanceof ApiError && e.status === 401) onUnauthorized();
      else setError('Die Box antwortet nicht.');
    };
    api.startLearning().then(poll, fail);
    return () => {
      stopped = true;
      clearTimeout(timer);
      api.stopLearning().catch(() => {});
    };
  }, []);

  const cancel = () => onCancel();

  if (error) {
    return (
      <div>
        <p class="error">{error}</p>
        <button class="secondary" onClick={cancel}>
          Schließen
        </button>
      </div>
    );
  }
  if (!learning) return <p>Laden …</p>;

  if (learning.state === 'off') {
    return (
      <div>
        <p>Die Box wartet nicht mehr auf eine Card.</p>
        <button class="secondary" onClick={cancel}>
          Schließen
        </button>
      </div>
    );
  }
  if (learning.state === 'waiting') {
    return (
      <div class="success">
        <h3>Neue Card</h3>
        <p>Lege die neue Card jetzt auf die Box.</p>
        <p>
          <button class="secondary" onClick={cancel}>
            Abbrechen
          </button>
        </p>
      </div>
    );
  }
  if (learning.name !== null && cards.some((c) => c.uid === learning.uid)) {
    return (
      <div class="success">
        <p>
          Diese Card kennt die Box schon: <strong>{learning.name}</strong>.
        </p>
        <p class="buttons">
          <button onClick={() => onEdit(learning.uid)}>Bearbeiten</button>
          <button class="secondary" onClick={cancel}>
            Abbrechen
          </button>
        </p>
      </div>
    );
  }
  return (
    <div>
      <h3>Neue Card</h3>
      <p>
        <small>Card {spacedUid(learning.uid)} erkannt. Sie spielt erst, wenn sie gespeichert ist.</small>
      </p>
      <CardForm card={{ uid: learning.uid, name: '', content: null }} folders={folders} onDone={onDone} onCancel={cancel} />
    </div>
  );
}

// Name and SD Folder of a new or known Card; for a known Card also delete.
function CardForm({ card, folders, onDone, onCancel }) {
  const known = card.content !== null;
  const [name, setName] = useState(card.name);
  const [path, setPath] = useState(card.content?.path ?? '');
  const [confirmDelete, setConfirmDelete] = useState(false);
  const form = useSubmit(async () => {
    await api.saveCard(card.uid, name.trim(), { type: 'sd-folder', path });
    await onDone();
  }, CARD_ERRORS);
  const remove = useSubmit(async () => {
    await api.deleteCard(card.uid);
    await onDone();
  }, CARD_ERRORS);

  // A Card whose folder is gone keeps it selectable, so it is visible.
  const choices = known && !folders.includes(card.content.path) ? [card.content.path, ...folders] : folders;
  const reassigned = known && path !== card.content.path;

  return (
    <form onSubmit={form.submit}>
      <Field label="Name" value={name} onInput={setName} />
      <label>
        Ordner auf der SD-Karte
        <select value={path} onChange={(e) => setPath(e.currentTarget.value)}>
          <option value="" disabled>
            Bitte wählen …
          </option>
          {choices.map((folder) => (
            <option key={folder} value={folder}>
              {folder}
            </option>
          ))}
        </select>
        {folders.length === 0 && <small>Auf der SD-Karte ist kein Ordner mit MP3s.</small>}
        {reassigned && <small>Die Card startet dann wieder von vorne.</small>}
      </label>
      {(form.error || remove.error) && <p class="error">{form.error || remove.error}</p>}
      <p class="buttons">
        <button disabled={form.busy || !name.trim() || !path}>Speichern</button>
        <button type="button" class="secondary" onClick={onCancel}>
          Abbrechen
        </button>
        {known && !confirmDelete && (
          <button type="button" class="link" onClick={() => setConfirmDelete(true)}>
            Löschen
          </button>
        )}
      </p>
      {confirmDelete && (
        <p class="buttons">
          <span>„{card.name}“ wirklich löschen?</span>
          <button type="button" class="danger" disabled={remove.busy} onClick={remove.submit}>
            Ja, löschen
          </button>
          <button type="button" class="secondary" onClick={() => setConfirmDelete(false)}>
            Nein
          </button>
        </p>
      )}
    </form>
  );
}

// Export all Cards to a file and import them again.
function Backup({ onImported, onUnauthorized }) {
  const [message, setMessage] = useState('');
  const [error, setError] = useState('');
  const fileInput = useRef(null);

  const fail = (e, text) => {
    if (e instanceof ApiError && e.status === 401) onUnauthorized();
    else setError(text);
  };

  const exportCards = async () => {
    setMessage('');
    setError('');
    try {
      const data = await api.exportCards();
      const url = URL.createObjectURL(new Blob([JSON.stringify(data, null, 2)], { type: 'application/json' }));
      const link = document.createElement('a');
      link.href = url;
      link.download = EXPORT_FILE;
      document.body.appendChild(link);
      link.click();
      link.remove();
      setTimeout(() => URL.revokeObjectURL(url), 10_000);
    } catch (e) {
      fail(e, 'Der Export hat nicht geklappt.');
    }
  };

  const importCards = async (event) => {
    const file = event.currentTarget.files?.[0];
    event.currentTarget.value = '';
    if (!file) return;
    setMessage('');
    setError('');
    let data;
    try {
      data = JSON.parse(await file.text());
    } catch {
      setError('Diese Datei ist kein Cards-Export.');
      return;
    }
    try {
      const result = await api.importCards(data);
      setMessage(`${result.imported} ${result.imported === 1 ? 'Card' : 'Cards'} importiert.`);
      await onImported();
    } catch (e) {
      fail(
        e,
        e instanceof ApiError && e.code === 'full'
          ? 'So viele Cards kann die Box nicht speichern.'
          : 'Diese Datei ist kein gültiger Cards-Export.',
      );
    }
  };

  return (
    <div>
      <h3>Sicherung</h3>
      <p>
        <small>Beim Import kommen die Cards aus der Datei dazu; gleiche Cards werden überschrieben.</small>
      </p>
      <p class="buttons">
        <button class="secondary" onClick={exportCards}>
          Cards exportieren
        </button>
        <button class="secondary" onClick={() => fileInput.current.click()}>
          Cards importieren
        </button>
        <input
          ref={fileInput}
          class="hidden"
          type="file"
          accept="application/json,.json"
          onChange={importCards}
        />
      </p>
      {message && <p class="success">{message}</p>}
      {error && <p class="error">{error}</p>}
    </div>
  );
}
