// Share links the Parent pastes for a Spotify Context.
import assert from 'node:assert/strict';
import { test } from 'node:test';

import { contextUriOf } from '../src/spotify-link.js';

test('a playlist share link becomes its spotify: URI', () => {
  assert.equal(
    contextUriOf('https://open.spotify.com/playlist/37i9dQZF1DX0XUsuxWHRQd?si=a1b2c3d4e5f6'),
    'spotify:playlist:37i9dQZF1DX0XUsuxWHRQd',
  );
});

test('album and show links, also localized or embedded, are accepted', () => {
  assert.equal(
    contextUriOf('https://open.spotify.com/intl-de/album/4aawyAB9vmqN3uQ7FjRGTy'),
    'spotify:album:4aawyAB9vmqN3uQ7FjRGTy',
  );
  assert.equal(
    contextUriOf('  https://open.spotify.com/embed/show/5CfCWKI5pZ28U0uOzXkDHe?utm_source=x '),
    'spotify:show:5CfCWKI5pZ28U0uOzXkDHe',
  );
  assert.equal(contextUriOf('spotify:album:4aawyAB9vmqN3uQ7FjRGTy'), 'spotify:album:4aawyAB9vmqN3uQ7FjRGTy');
});

test('tracks, audiobooks, short links and other text are not Contexts', () => {
  for (const text of [
    'https://open.spotify.com/track/4aawyAB9vmqN3uQ7FjRGTy',
    'https://open.spotify.com/audiobook/4aawyAB9vmqN3uQ7FjRGTy',
    'https://spotify.link/AbCdEf',
    'https://example.com/playlist/37i9dQZF1DX0XUsuxWHRQd',
    'https://open.spotify.com/playlist/zu-kurz',
    '',
  ]) {
    assert.equal(contextUriOf(text), null, text);
  }
});
