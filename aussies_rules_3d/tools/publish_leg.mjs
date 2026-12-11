import fs from 'node:fs';
import path from 'node:path';
import { execFileSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import transport from './preview_transport.cjs';

/**
 * Publish every preview a capture leg wrote, and say what it published (#694).
 *
 * The workflow used to glob the leg's directory in shell. When a leg captured all
 * its frames and published nothing, the step still exited 0 and there was no way
 * to tell from the annotations whether the glob matched nothing or the files were
 * never written - the step log lives in a run whose logs are not always reachable.
 * So this prints a single notice: how many files the directory had, how many were
 * published, and the ids used.
 */
const here = path.dirname(fileURLToPath(import.meta.url));
const args = process.argv.slice(2);
const offsetIndex = args.indexOf('--id-offset');
const idOffset = offsetIndex >= 0 ? Number(args[offsetIndex + 1]) : 0;
const dir = args.find((a, i) => (offsetIndex < 0 || i !== offsetIndex + 1) && !a.startsWith('--'));
const leg = path.basename(String(dir ?? '').replace(/\/+$/, '')) || 'capture';

const report = (published, ids, detail = {}) => {
  console.log(`::notice title=CAPTURE_PUBLISH_${leg}::${JSON.stringify({ published, ids, ...detail }).slice(0, 3000)}`);
};

if (!dir || !fs.existsSync(dir)) {
  report(0, [], { error: `capture directory missing: ${dir}` });
  process.exit(0);
}

const files = fs.readdirSync(dir).filter((f) => /^preview-\d+\.jpg$/.test(f)).sort();
const ids = [];
const failures = [];
for (const file of files) {
  try {
    const out = execFileSync('node', [path.join(here, 'publish_preview.mjs'), '--id-offset', String(idOffset), path.join(dir, file)], { encoding: 'utf8' });
    process.stdout.write(out);
    ids.push(transport.previewId(/^preview-(\d+)\.jpg$/.exec(file)[1], idOffset));
  } catch (err) {
    failures.push({ file, error: String(err?.stderr ?? err?.message ?? err).slice(0, 300) });
  }
}
report(ids.length, ids, failures.length ? { failures } : {});
