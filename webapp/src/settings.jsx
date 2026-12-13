import { useEffect, useState } from 'preact/hooks';

import { api, ApiError } from './api.js';

const AUTO_OFF_CHOICES = [0, 5, 10, 15, 20, 30, 45, 60, 90, 120];
const BATTERY_POLL_MS = 60_000;

// "Einstellungen": volume limits, start volume, LED brightness, auto-off and
// the battery level. The box applies saved values at once.
export function Settings({ onUnauthorized }) {
  const [saved, setSaved] = useState(null); // GET /api/settings
  const [draft, setDraft] = useState(null);
  const [busy, setBusy] = useState(false);
  const [message, setMessage] = useState(null); // { error: bool, text }

  const handleError = (e) => {
    if (e instanceof ApiError && e.status === 401) onUnauthorized();
    else if (e instanceof ApiError && e.code === 'invalid') {
      setMessage({ error: true, text: 'Die Startlautstärke darf nicht über den Höchstlautstärken liegen.' });
    } else setMessage({ error: true, text: 'Das hat nicht geklappt. Bitte nochmal versuchen.' });
  };

  const reload = (resetDraft) =>
    api
      .settings()
      .then((s) => {
        setSaved(s);
        if (resetDraft) setDraft(s);
      })
      .catch(handleError);

  useEffect(() => {
    reload(true);
    // Keep the battery level fresh without touching unsaved changes.
    const timer = setInterval(() => reload(false), BATTERY_POLL_MS);
    return () => clearInterval(timer);
  }, []);

  if (!saved || !draft) return <section>Laden …</section>;

  const set = (key) => (value) => {
    setDraft({ ...draft, [key]: value });
    setMessage(null);
  };
  const changed = [
    'startVolume',
    'speakerMaxVolume',
    'headphoneMaxVolume',
    'ledBrightness',
    'autoOffMinutes',
    'pauseOnCardRemoved',
  ].some(
    (key) => draft[key] !== saved[key],
  );
  const startTooLoud = draft.startVolume > Math.min(draft.speakerMaxVolume, draft.headphoneMaxVolume);

  const save = async (event) => {
    event.preventDefault();
    setBusy(true);
    setMessage(null);
    try {
      const { startVolume, speakerMaxVolume, headphoneMaxVolume, ledBrightness, autoOffMinutes, pauseOnCardRemoved } =
        draft;
      const result = await api.saveSettings({
        startVolume,
        speakerMaxVolume,
        headphoneMaxVolume,
        ledBrightness,
        autoOffMinutes,
        pauseOnCardRemoved,
      });
      setSaved(result);
      setDraft(result);
      setMessage({ error: false, text: 'Gespeichert.' });
    } catch (e) {
      handleError(e);
    } finally {
      setBusy(false);
    }
  };

  const autoOffChoices = AUTO_OFF_CHOICES.includes(draft.autoOffMinutes)
    ? AUTO_OFF_CHOICES
    : [...AUTO_OFF_CHOICES, draft.autoOffMinutes].sort((a, b) => a - b);

  return (
    <section>
      <h2>Einstellungen</h2>
      <p class="battery">
        Akku: <strong>{saved.batteryPercent === null ? 'noch nicht gemessen' : `${saved.batteryPercent} %`}</strong>
      </p>
      <form onSubmit={save}>
        <Slider
          label="Höchstlautstärke Lautsprecher"
          value={draft.speakerMaxVolume}
          min={1}
          max={saved.maxVolume}
          onInput={set('speakerMaxVolume')}
        />
        <Slider
          label="Höchstlautstärke Kopfhörer"
          value={draft.headphoneMaxVolume}
          min={1}
          max={saved.maxVolume}
          onInput={set('headphoneMaxVolume')}
        />
        <Slider
          label="Startlautstärke"
          value={draft.startVolume}
          min={1}
          max={saved.maxVolume}
          onInput={set('startVolume')}
          hint="Nach dem Einschalten; höchstens so laut wie die beiden Höchstlautstärken."
        />
        <Slider
          label="Helligkeit des Lichtrings"
          value={draft.ledBrightness}
          min={1}
          max={100}
          unit=" %"
          onInput={set('ledBrightness')}
        />
        <label>
          Ausschalten ohne Wiedergabe nach
          <select value={draft.autoOffMinutes} onChange={(e) => set('autoOffMinutes')(Number(e.currentTarget.value))}>
            {autoOffChoices.map((minutes) => (
              <option key={minutes} value={minutes}>
                {minutes === 0 ? 'nie' : `${minutes} Minuten`}
              </option>
            ))}
          </select>
        </label>
        <label>
          Wenn die Card abgenommen wird
          <select
            value={draft.pauseOnCardRemoved ? 'pause' : 'weiter'}
            onChange={(e) => set('pauseOnCardRemoved')(e.currentTarget.value === 'pause')}
          >
            <option value="pause">pausieren</option>
            <option value="weiter">weiterspielen</option>
          </select>
          {!draft.pauseOnCardRemoved && <small>Anhalten dann mit der Play/Pause-Taste; eine andere Card wechselt.</small>}
        </label>
        {startTooLoud && <p class="error">Die Startlautstärke liegt über einer Höchstlautstärke.</p>}
        {message && <p class={message.error ? 'error' : 'saved'}>{message.text}</p>}
        <button disabled={busy || !changed || startTooLoud}>Speichern</button>
      </form>
    </section>
  );
}

function Slider({ label, value, min, max, unit = '', onInput, hint }) {
  return (
    <label>
      {label}: <output>{`${value}${unit}`}</output>
      <input
        type="range"
        min={min}
        max={max}
        step={1}
        value={value}
        onInput={(e) => onInput(Number(e.currentTarget.value))}
      />
      {hint && <small>{hint}</small>}
    </label>
  );
}
