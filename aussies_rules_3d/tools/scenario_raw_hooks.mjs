/**
 * #924 scenario runner: resolve `*.txt?raw` imports (Vite's raw-text syntax used
 * by src/sim/ballParams.ts) to a module that default-exports the file contents,
 * so the headless CLI can import the unmodified game sim outside Vite/vitest.
 */
import fs from 'node:fs';
import { pathToFileURL, fileURLToPath } from 'node:url';

const RAW = /\.txt\?raw$/;

export async function resolve(specifier, context, next) {
  if (RAW.test(specifier)) {
    const abs = fileURLToPath(new URL(specifier, context.parentURL));
    return { url: pathToFileURL(abs).href + '?raw', shortCircuit: true };
  }
  return next(specifier, context);
}

export async function load(url, context, next) {
  if (url.includes('.txt?raw')) {
    const p = fileURLToPath(url.split('?')[0]);
    const text = fs.readFileSync(p, 'utf8');
    return { format: 'module', shortCircuit: true, source: `export default ${JSON.stringify(text)};` };
  }
  return next(url, context);
}
