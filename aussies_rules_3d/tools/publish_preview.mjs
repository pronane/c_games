import fs from 'node:fs';
import path from 'node:path';
import transport from './preview_transport.cjs';
const args = process.argv.slice(2);
// --id-offset keeps two capture legs' previews apart: they are numbered 000, 006,
// ... per leg, and the annotation transport keys a picture by its id, so leg two
// would otherwise overwrite leg one's frames (#694).
const offsetIndex = args.indexOf('--id-offset');
const idOffset = offsetIndex >= 0 ? Number(args[offsetIndex + 1]) : 0;
const file = args.filter((a, i) => i !== offsetIndex && i !== offsetIndex + 1)[0];
try {
  if (!Number.isInteger(idOffset) || idOffset < 0) throw new Error('--id-offset must be a non-negative integer');
  const frameId = /^preview-(\d+)\.jpg$/.exec(path.basename(file ?? ''))?.[1];
  if (!frameId) throw new Error('Supply preview-NNN.jpg');
  const id = transport.previewId(frameId, idOffset);
  const stateFile = path.join(path.dirname(file), `state-${frameId}.json`);
  if (fs.existsSync(stateFile)) {
    const state = JSON.parse(fs.readFileSync(stateFile, 'utf8'));
    const context = Object.fromEntries(['tick', 'phase', 'mode', 'view', 'cameraOutsideBroadcastSide', 'worldBall', 'ballNdc', 'groundNdc', 'cameraPosition', 'heading', 'velocity', 'clip'].map(key => [key, state[key]]));
    console.log(`::notice title=GAMEPLAY_STATE_${id}::${JSON.stringify(context)}`);
  }
  for (const part of transport.encodePreview(id, fs.readFileSync(file))) console.log(`::notice title=${part.title}::${part.message}`);
} catch (error) {
  console.error(`::error::Preview publication failed: ${error.message}`);
  process.exitCode = 1;
}
