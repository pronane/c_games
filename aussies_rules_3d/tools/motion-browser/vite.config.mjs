import { defineConfig } from 'vite';
import { fileURLToPath } from 'node:url';
const root = fileURLToPath(new URL('.', import.meta.url));
const wasm = process.env.MOTION_BROWSER_VARIANT === 'wasm';
export default defineConfig({ root, base: './', publicDir: false,
  define: { BENCH_WASM: JSON.stringify(wasm) },
  build: { target: 'es2022', outDir: `../../build/motion-browser/${wasm ? 'wasm' : 'ts'}`, emptyOutDir: true } });
