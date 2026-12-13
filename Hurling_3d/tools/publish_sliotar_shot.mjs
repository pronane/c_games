import fs from 'node:fs';
import path from 'node:path';
import { publishPreview } from '../../aussies_rules_3d/tools/publish_preview.mjs';

/**
 * Publish the sliotar close-ups through check-run annotations (#704).
 *
 * The hurling game can now photograph its own ball (`--shot-ball`), but the capture
 * lives on a CI runner whose artifacts are a 302 to blob storage from anywhere this
 * review happens. The annotation transport is how a picture gets back out, and it has
 * exactly one implementation - `aussies_rules_3d/tools/publish_preview.mjs`, which
 * chunks a JPEG with a sha256 - so this wraps that rather than growing a second copy
 * of the wire format that could drift from the first.
 *
 *     node Hurling_3d/tools/publish_sliotar_shot.mjs build/sliotar-shots --id-offset 300
 *
 * Reads `preview-NNN.jpg` files, publishes them in order, and prints one summary
 * annotation naming every file with its size, so a reviewer can tell "no frame" from
 * "a frame that was dropped by the budget".
 */
const args = process.argv.slice(2);
const offsetAt = args.indexOf('--id-offset');
const idOffset = offsetAt >= 0 ? Number(args[offsetAt + 1]) : 300;
const dir = args.find((arg, i) => !arg.startsWith('--') && i !== offsetAt + 1);

try {
  if (!dir) throw new Error('usage: publish_sliotar_shot.mjs DIR [--id-offset N]');
  const files = fs.readdirSync(dir).filter((name) => /^preview-\d+\.jpg$/.test(name)).sort();
  if (files.length === 0) {
    // Not an error: the capture step is what decides whether there is a picture, and a
    // missing frame is a fact about the run, not a broken publisher.
    console.log(`::warning title=SLIOTAR_SHOTS::no preview-NNN.jpg in ${dir}`);
    process.exit(0);
  }
  const published = [];
  files.forEach((name, index) => {
    const file = path.join(dir, name);
    // Labelled by position, not by file number: the ids stay 300.. while the frame a
    // page shows the seam at may move from run to run.
    const id = publishPreview(file, idOffset, String(index));
    published.push(`${id}<-${name} (${fs.statSync(file).size} B)`);
  });
  console.log(`::notice title=SLIOTAR_SHOTS::${JSON.stringify({ frames: published }).slice(0, 3000)}`);
} catch (error) {
  console.log(`::error title=SLIOTAR_SHOTS::${String(error.message ?? error).slice(0, 500)}`);
  process.exitCode = 1;
}
