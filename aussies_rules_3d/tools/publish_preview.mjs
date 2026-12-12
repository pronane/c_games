import fs from 'node:fs';
import path from 'node:path';
import { pathToFileURL } from 'node:url';
import transport from './preview_transport.cjs';

// The keys a reviewer needs to read a frame: where the ball is, where the camera is,
// which way the ball is going and which way it is turned.
const STATE_KEYS = [
  'tick', 'phase', 'mode', 'view', 'cameraOutsideBroadcastSide', 'worldBall', 'ballNdc',
  'groundNdc', 'cameraPosition', 'heading', 'velocity', 'tumble', 'ballSpin',
  'ballVelocity', 'ballProfile', 'traceDots', 'clip',
];

/**
 * Publish one `preview-NNN.jpg` as check-run annotations (#694).
 *
 * Exported because the peel leg publishes a *window* of frames around the contact
 * rather than a fixed few, and it has to print exactly the same shape of evidence as
 * the other legs rather than a second, subtly different copy of it.
 *
 * `frameId` overrides the id taken from the file name: the peel window is labelled by
 * its position in the window, so the ids stay 200..206 from run to run even when the
 * contact frame drifts.
 */
export function publishPreview(file, idOffset = 0, frameId) {
  if (!Number.isInteger(idOffset) || idOffset < 0) throw new Error('--id-offset must be a non-negative integer');
  const fromName = /^preview-(\d+)\.jpg$/.exec(path.basename(file ?? ''))?.[1];
  const sourceFrameId = frameId ?? fromName;
  if (!sourceFrameId) throw new Error('Supply preview-NNN.jpg');
  const id = transport.previewId(sourceFrameId, idOffset);
  const stateFile = path.join(path.dirname(file), `state-${fromName}.json`);
  if (fromName && fs.existsSync(stateFile)) {
    const state = JSON.parse(fs.readFileSync(stateFile, 'utf8'));
    const context = Object.fromEntries(STATE_KEYS.map(key => [key, state[key]]));
    console.log(`::notice title=GAMEPLAY_STATE_${id}::${JSON.stringify(context)}`);
  }
  for (const part of transport.encodePreview(id, fs.readFileSync(file))) {
    console.log(`::notice title=${part.title}::${part.message}`);
  }
  return id;
}

if (process.argv[1] && import.meta.url === pathToFileURL(path.resolve(process.argv[1])).href) {
  const args = process.argv.slice(2);
  // --id-offset keeps two capture legs' previews apart: they are numbered 000, 006,
  // ... per leg, and the annotation transport keys a picture by its id, so leg two
  // would otherwise overwrite leg one's frames (#694).
  const offsetIndex = args.indexOf('--id-offset');
  const idOffset = offsetIndex >= 0 ? Number(args[offsetIndex + 1]) : 0;
  // The frame path is the one argument that is a .jpg; with --id-offset present its
  // value is a number and must not be mistaken for the file.
  const file = args.find(a => a.endsWith('.jpg'));
  try {
    publishPreview(file, idOffset);
  } catch (error) {
    console.error(`::error::Preview publication failed: ${error.message}`);
    process.exitCode = 1;
  }
}
