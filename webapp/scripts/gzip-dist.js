// Replaces every file in dist/ with its gzipped version (name.gz). The box
// serves them with "Content-Encoding: gzip", which keeps the firmware small and
// transfers fast. Every browser the Web App targets accepts gzip.

import { readdirSync, readFileSync, statSync, unlinkSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { gzipSync } from 'node:zlib';

const dist = new URL('../dist', import.meta.url).pathname;

function gzipTree(dir) {
  for (const name of readdirSync(dir)) {
    const path = join(dir, name);
    if (statSync(path).isDirectory()) {
      gzipTree(path);
    } else if (!name.endsWith('.gz')) {
      writeFileSync(`${path}.gz`, gzipSync(readFileSync(path), { level: 9 }));
      unlinkSync(path);
    }
  }
}

gzipTree(dist);
