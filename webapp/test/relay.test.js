// The Spotify relay page on GitHub Pages (pages/callback/, ADR 0002): where
// it sends the browser with Spotify's answer.

import assert from 'node:assert/strict';
import { test } from 'node:test';

import { boxCallbackUrl } from '../../pages/callback/relay.js';

const b64 = (text) => Buffer.from(text).toString('base64url');

test('forwards code and state to the box named in the state', () => {
  const state = `abc123.${b64('http://sanja-box.local')}`;
  assert.equal(
    boxCallbackUrl(`?code=AQB-x_y&state=${state}`),
    `http://sanja-box.local/api/spotify/callback?code=AQB-x_y&state=${state}`,
  );
});

test('forwards to a box on a private IP address with a port', () => {
  for (const origin of ['http://192.168.1.23', 'http://10.0.0.7:8080', 'http://172.20.1.2']) {
    const state = `abc.${b64(origin)}`;
    assert.equal(boxCallbackUrl(`?code=c&state=${state}`), `${origin}/api/spotify/callback?code=c&state=${state}`);
  }
});

test('forwards an error from Spotify, so the box can end the authorization', () => {
  const state = `abc.${b64('http://sanja-box.local')}`;
  assert.equal(
    boxCallbackUrl(`?error=access_denied&state=${state}`),
    `http://sanja-box.local/api/spotify/callback?error=access_denied&state=${state}`,
  );
});

test('falls back to sanja-box.local without a box in the state', () => {
  assert.equal(boxCallbackUrl('?code=c&state=abc'), 'http://sanja-box.local/api/spotify/callback?code=c&state=abc');
});

test('never sends the code to a public or malformed address', () => {
  for (const origin of [
    'https://sanja-box.local',
    'http://evil.example',
    'http://8.8.8.8',
    'http://192.168.1.2/weg',
    'http://user@sanja-box.local',
    'javascript:alert(1)',
    'http://172.32.0.1',
  ]) {
    const state = `abc.${b64(origin)}`;
    assert.equal(
      boxCallbackUrl(`?code=c&state=${state}`),
      `http://sanja-box.local/api/spotify/callback?code=c&state=${state}`,
      origin,
    );
  }
  assert.equal(
    boxCallbackUrl('?code=c&state=abc.%%%'),
    'http://sanja-box.local/api/spotify/callback?code=c&state=abc.%25%25%25',
  );
});

test('drops any other parameters', () => {
  assert.equal(
    boxCallbackUrl('?code=c&state=abc&next=http://evil.example'),
    'http://sanja-box.local/api/spotify/callback?code=c&state=abc',
  );
});

test('does nothing when opened without an answer from Spotify', () => {
  assert.equal(boxCallbackUrl(''), null);
  assert.equal(boxCallbackUrl('?code=c'), null);
});
