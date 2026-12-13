// Draws the home-screen icons into public/: the box's LED ring, white on the
// app's green, without transparency (iOS fills transparency with black).
// Run once after changing the design: `node scripts/make-icons.js`. The PNGs
// are committed, so the build needs no image tools.

import { writeFileSync } from 'node:fs';
import { deflateSync } from 'node:zlib';

const BACKGROUND = [0x2f, 0x5d, 0x50];
const RING = [0xff, 0xff, 0xff];
const DOT = [0xf2, 0xc1, 0x4e];

const CRC_TABLE = Array.from({ length: 256 }, (_, n) => {
  let c = n;
  for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
  return c >>> 0;
});

function crc32(bytes) {
  let c = 0xffffffff;
  for (const b of bytes) c = CRC_TABLE[(c ^ b) & 0xff] ^ (c >>> 8);
  return (c ^ 0xffffffff) >>> 0;
}

function chunk(type, data) {
  const length = Buffer.alloc(4);
  length.writeUInt32BE(data.length);
  const body = Buffer.concat([Buffer.from(type, 'ascii'), data]);
  const crc = Buffer.alloc(4);
  crc.writeUInt32BE(crc32(body));
  return Buffer.concat([length, body, crc]);
}

// Coverage of a pixel by a shape, sampled 4x4 for smooth edges.
function coverage(x, y, inside) {
  let hits = 0;
  for (let i = 0; i < 4; i++) for (let j = 0; j < 4; j++) if (inside(x + (i + 0.5) / 4, y + (j + 0.5) / 4)) hits++;
  return hits / 16;
}

function icon(size) {
  const c = size / 2;
  const ringOuter = size * 0.34;
  const ringInner = size * 0.25;
  const dot = size * 0.07;
  const rows = [];
  for (let y = 0; y < size; y++) {
    const row = Buffer.alloc(1 + size * 3); // filter byte 0, then RGB
    for (let x = 0; x < size; x++) {
      const ring = coverage(x, y, (px, py) => {
        const r = Math.hypot(px - c, py - c);
        return r <= ringOuter && r >= ringInner;
      });
      const head = coverage(x, y, (px, py) => Math.hypot(px - c, py - (c - (ringOuter + ringInner) / 2)) <= dot);
      for (let k = 0; k < 3; k++) {
        let v = BACKGROUND[k] * (1 - ring) + RING[k] * ring;
        v = v * (1 - head) + DOT[k] * head;
        row[1 + x * 3 + k] = Math.round(v);
      }
    }
    rows.push(row);
  }
  const header = Buffer.alloc(13);
  header.writeUInt32BE(size, 0);
  header.writeUInt32BE(size, 4);
  header[8] = 8; // bit depth
  header[9] = 2; // RGB
  return Buffer.concat([
    Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]),
    chunk('IHDR', header),
    chunk('IDAT', deflateSync(Buffer.concat(rows), { level: 9 })),
    chunk('IEND', Buffer.alloc(0)),
  ]);
}

const publicDir = new URL('../public/', import.meta.url);
writeFileSync(new URL('apple-touch-icon.png', publicDir), icon(180));
writeFileSync(new URL('icon-192.png', publicDir), icon(192));
writeFileSync(new URL('icon-512.png', publicDir), icon(512));
