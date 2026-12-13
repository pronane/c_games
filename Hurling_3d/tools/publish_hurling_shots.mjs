import fs from 'node:fs';
import path from 'node:path';
import { publishPreview } from '../../aussies_rules_3d/tools/publish_preview.mjs';

/**
 * Publish a hurling capture leg's frames through check-run annotations (#704, #705).
 *
 * The hurling game can now photograph its own ball (`--shot-ball`), but the capture
 * lives on a CI runner whose artifacts are a 302 to blob storage from anywhere this
 * review happens. The annotation transport is how a picture gets back out, and it has
 * exactly one implementation - `aussies_rules_3d/tools/publish_preview.mjs`, which
 * chunks a JPEG with a sha256 - so this wraps that rather than growing a second copy
 * of the wire format that could drift from the first.
 *
 *     node Hurling_3d/tools/publish_hurling_shots.mjs build/sliotar-shots --id-offset 300 --label SLIOTAR_SHOTS
 *
 * Reads `preview-NNN.jpg` files, publishes them in order, and prints one summary
 * annotation naming every file with its size, so a reviewer can tell "no frame" from
 * "a frame that was dropped by the budget". The label names the leg, because two legs
 * publish different pictures and the summary is how a reviewer knows which is which.
 */
const args = process.argv.slice(2);
const offsetAt = args.indexOf('--id-offset');
const labelAt = args.indexOf('--label');
const idOffset = offsetAt >= 0 ? Number(args[offsetAt + 1]) : 300;
const label = labelAt >= 0 ? String(args[labelAt + 1]) : 'SLIOTAR_SHOTS';
const consumed = new Set([offsetAt + 1, labelAt + 1]);
const dir = args.find((arg, i) => !arg.startsWith('--') && !consumed.has(i));

try {
  if (!dir) throw new Error('usage: publish_hurling_shots.mjs DIR [--id-offset N] [--label NAME]');
  const files = fs.readdirSync(dir).filter((name) => /^preview-\d+\.jpg$/.test(name)).sort();
  if (files.length === 0) {
    // Not an error: the capture step is what decides whether there is a picture, and a
    // missing frame is a fact about the run, not a broken publisher.
    console.log(`::warning title=${label}::no preview-NNN.jpg in ${dir}`);
    process.exit(0);
  }
  // The summary goes first, not last. A step has a fixed annotation budget and GitHub
  // keeps the ones it saw first: the previous run published four frames, the tail was
  // dropped, and the summary - the one line that would have said so - went with it.
  const planned = files.map((name, index) => ({ name, index, size: fs.statSync(path.join(dir, name)).size }));
  console.log(`::notice title=${label}::${JSON.stringify({
    frames: planned.map((f) => `${idOffset + f.index}<-${f.name} (${f.size} B)`),
  }).slice(0, 3000)}`);
  planned.forEach(({ name, index }) => {
    // Labelled by position, not by file number: the ids stay 300.. while the frame a
    // page shows the seam at may move from run to run.
    publishPreview(path.join(dir, name), idOffset, String(index));
  });
} catch (error) {
  console.log(`::error title=${label}::${String(error.message ?? error).slice(0, 500)}`);
  process.exitCode = 1;
}
