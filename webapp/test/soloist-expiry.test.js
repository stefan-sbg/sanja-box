import assert from 'node:assert/strict';
import { test } from 'node:test';

import { soloistNotice } from '../src/soloist-expiry.js';

test('nothing to say while Soloist has more than 14 days left, or nobody knows', () => {
  for (const days of [90, 15, null, undefined]) assert.equal(soloistNotice(days), null);
});

test('a warning from 14 days before the expiry, with what to do', () => {
  assert.match(soloistNotice(14).text, /in 14 Tagen ab.*sudo sanja-bridge update/);
  assert.match(soloistNotice(2).text, /in 2 Tagen ab/);
  assert.match(soloistNotice(1).text, /in weniger als einem Tag ab/);
  assert.equal(soloistNotice(14).expired, false);
});

test('a clear text once it has expired', () => {
  assert.equal(soloistNotice(0).expired, true);
  assert.match(soloistNotice(0).text, /ist abgelaufen.*spielen nicht.*sudo sanja-bridge update/);
});
