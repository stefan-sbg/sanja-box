// What to tell a Parent about the box's connection to the Spotify Bridge, by
// the state in GET /api/spotify/bridge.

export const STATE_TEXT = {
  'not-paired': 'Noch nicht verbunden. Gib den Code ein, den die Bridge anzeigt.',
  connecting: 'Die Box sucht die Bridge …',
  unreachable:
    'Die Bridge ist nicht erreichbar. Ist sie eingeschaltet und im selben Heimnetz wie die Box? Die Box versucht es von selbst weiter.',
  'wrong-code': 'Die Bridge lehnt den Code ab. Bitte prüfe ihn und gib ihn nochmal ein.',
  incompatible: 'Box und Bridge passen nicht zusammen. Bitte bringe beide auf den neuesten Stand.',
  // Not just "choose it in the Spotify app": while the bridge does its normal
  // work, the app may not find it. The command changes that and says what to do.
  'not-logged-in':
    'Die Bridge ist verbunden, aber noch nicht bei Spotify angemeldet. Gib auf der Bridge ein: sudo sanja-bridge spotify',
  ready: 'Die Bridge ist bereit.',
};

export const PROBLEMS = ['unreachable', 'wrong-code', 'incompatible'];
