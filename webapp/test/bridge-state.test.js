import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { test } from 'node:test';

import { STATE_TEXT } from '../src/bridge-state.js';

test('a bridge that is not logged in is connected with its command, as it may be invisible in the Spotify app', () => {
  assert.match(STATE_TEXT['not-logged-in'], /Gib auf der Bridge ein: sudo sanja-bridge spotify/);
});

test('there is a text for every state the box reports', () => {
  const contract = readFileSync(new URL('../../api/contract.json', import.meta.url), 'utf8');
  const states = new Set([...contract.matchAll(/"state": "([a-z-]+)", "soloistDaysLeft"/g)].map((match) => match[1]));
  assert.ok(states.size > 3);
  for (const state of states) assert.ok(STATE_TEXT[state], state);
});
