import preact from '@preact/preset-vite';
import { defineConfig } from 'vite';

import { mockBox } from './mock/vite-plugin.js';

// `npm run dev` serves the Web App with the mock box under /api/.
// `npm run build` writes dist/, which the firmware build embeds in the app image.
export default defineConfig({
  plugins: [preact(), mockBox()],
  build: {
    modulePreload: { polyfill: false },
  },
});
