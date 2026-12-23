// Checks the mock server against the shared HTTP API contract
// (api/contract.json). The box's own API is checked against the same file by
// test/host/api_contract_test.cpp, so passing both means they agree.

import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { test } from 'node:test';

import { createMockBox } from '../mock/box.js';
import { firmwareImage } from './firmware-image.js';

const contract = JSON.parse(readFileSync(new URL('../../api/contract.json', import.meta.url), 'utf8'));

// Does actual match the expected shape? Returns why not, or null.
function mismatch(expected, actual, where) {
  if (typeof expected === 'string' && expected.startsWith('$')) {
    const type = { $string: 'string', $boolean: 'boolean', $number: 'number' }[expected];
    return typeof actual === type ? null : `${where}: expected ${expected}, got ${JSON.stringify(actual)}`;
  }
  if (Array.isArray(expected)) {
    if (!Array.isArray(actual) || actual.length !== expected.length) {
      return `${where}: expected ${JSON.stringify(expected)}, got ${JSON.stringify(actual)}`;
    }
    for (let i = 0; i < expected.length; i++) {
      const why = mismatch(expected[i], actual[i], `${where}[${i}]`);
      if (why) return why;
    }
    return null;
  }
  if (expected !== null && typeof expected === 'object') {
    if (actual === null || typeof actual !== 'object' || Array.isArray(actual)) {
      return `${where}: expected an object, got ${JSON.stringify(actual)}`;
    }
    const expectedKeys = Object.keys(expected).sort();
    const actualKeys = Object.keys(actual).sort();
    if (JSON.stringify(expectedKeys) !== JSON.stringify(actualKeys)) {
      return `${where}: expected keys ${expectedKeys}, got ${actualKeys}`;
    }
    for (const key of expectedKeys) {
      const why = mismatch(expected[key], actual[key], `${where}.${key}`);
      if (why) return why;
    }
    return null;
  }
  return expected === actual ? null : `${where}: expected ${JSON.stringify(expected)}, got ${JSON.stringify(actual)}`;
}

function sessionCookieValue(setCookie) {
  const match = /^session=([^;]*)/.exec(setCookie ?? '');
  return match ? match[1] : '';
}

test('the contract has scenarios', () => {
  assert.ok(contract.scenarios.length > 0);
});

for (const scenario of contract.scenarios) {
  test(scenario.name, () => {
    const box = createMockBox({ sd: scenario.sd, spotify: scenario.spotify ?? true, bridge: scenario.bridge ?? false });
    let sessionToken = '';
    let authorizationState = ''; // of the last authorization URL, for '{state}'

    scenario.steps.forEach((step, index) => {
      if (step.boxEvent) {
        box.simulate(step.boxEvent, step);
        return;
      }
      const { request, response: expected } = step;
      const label = `step ${index + 1}: ${request.method} ${request.path}`;

      let cookie = '';
      if (request.session === 'invalid') cookie = 'session=ausgedacht';
      else if (request.session !== 'none' && sessionToken) cookie = `theme=dunkel; session=${sessionToken}`;
      let body = request.rawBody ?? '';
      if ('body' in request) body = JSON.stringify(request.body);
      if ('firmwareImage' in request) body = firmwareImage(request.firmwareImage);

      const path = request.path.replace('{state}', authorizationState);
      const actual = box.handle({ method: request.method, path, cookie, body });

      assert.equal(actual.status, expected.status, `${label}: status`);
      if ('body' in expected) {
        const why = mismatch(expected.body, actual.body, 'body');
        assert.equal(why, null, `${label}: ${why}`);
        if (typeof actual.body?.url === 'string') {
          authorizationState = /[?&]state=([^&]*)/.exec(actual.body.url)?.[1] ?? '';
        }
      } else {
        assert.equal(actual.body, undefined, `${label}: expected no body`);
      }

      assert.equal(actual.location, expected.location, `${label}: Location`);

      if (expected.authorizationUrl) {
        const [base, query = ''] = actual.body.url.split('?');
        assert.equal(base, expected.authorizationUrl.base, `${label}: authorization URL`);
        const why = mismatch(expected.authorizationUrl.query, Object.fromEntries(new URLSearchParams(query)), 'query');
        assert.equal(why, null, `${label}: ${why}`);
      }

      if (expected.session === 'set') {
        const token = sessionCookieValue(actual.setCookie);
        assert.ok(token, `${label}: expected a session cookie, got ${actual.setCookie}`);
        assert.match(actual.setCookie, /Max-Age=31536000/, label);
        sessionToken = token;
      } else if (expected.session === 'cleared') {
        assert.match(actual.setCookie ?? '', /^session=;/, label);
        assert.match(actual.setCookie, /Max-Age=0/, label);
      } else {
        assert.equal(actual.setCookie, undefined, `${label}: expected no Set-Cookie`);
      }
    });
  });
}
