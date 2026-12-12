import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { publishPreview } from './publish_preview.mjs';
import { readPointBounce, summarisePeel } from './peel_report.mjs';

/**
 * Publish the frames either side of the contact, and nothing else (#694).
 *
 * The first peel capture published four frames 24 ticks apart, which bracketed the
 * bounce by 0.4 s on a 0.42 s flight: the frames showed an oval in the air and an oval
 * near the ground, and the peel itself lived entirely between two of them. This picks
 * the window by the contact the report finds, so the frames are the ones that can show
 * the deflection - `2 * radius + 1` consecutive frames, one simulation tick apart.
 *
 * Nothing here is a new source of truth: the window comes from `summarisePeel`, which
 * reads the capture's own state files.
 */
export function peelWindow(frames, contactTick, radius) {
  if (!Number.isInteger(radius) || radius < 0) throw new Error('radius must be a non-negative integer');
  const contact = frames.findIndex((frame) => frame.tick === contactTick);
  if (contact < 0) return [];
  const first = Math.max(0, contact - radius);
  const last = Math.min(frames.length - 1, contact + radius);
  return frames.slice(first, last + 1).map((frame, k) => ({ ...frame, offset: k - (contact - first) }));
}

if (process.argv[1] && import.meta.url === pathToFileURL(path.resolve(process.argv[1])).href) {
  const args = process.argv.slice(2);
  const flagsWithValues = new Set(['--radius', '--id-offset', '--profile']);
  const parsed = new Map();
  const positionals = [];
  for (let i = 0; i < args.length; i++) {
    if (flagsWithValues.has(args[i])) { parsed.set(args[i], args[i + 1]); i++; } else if (!args[i].startsWith('--')) positionals.push(args[i]);
  }
  const dir = positionals[0];
  const radius = Number(parsed.get('--radius') ?? 3);
  const idOffset = Number(parsed.get('--id-offset') ?? 200);
  const profileFile = parsed.get('--profile')
    ?? path.join(path.dirname(fileURLToPath(import.meta.url)), '..', '..', 'shared', 'sports_core', 'params', 'ball_aussie_oval.txt');
  try {
    const report = summarisePeel(dir, readPointBounce(profileFile));
    if (!report.contact) {
      console.log(`::warning title=PEEL_WINDOW_${report.leg}::no contact found, so no window to publish`);
    } else {
      const window = peelWindow(report.framesTable, report.contact.tick, radius);
      const published = [];
      for (const frame of window) {
        const file = path.join(dir, `preview-${frame.index}.jpg`);
        if (!fs.existsSync(file)) { published.push(`${frame.index}: no preview`); continue; }
        // Labelled by position in the window, so the ids do not move when the contact
        // frame does: 200 is always the first frame before the bounce shown here.
        const id = publishPreview(file, idOffset, String(frame.offset + radius));
        published.push(`${id}←frame ${frame.index} tick ${frame.tick} y=${frame.y?.toFixed(3)} vy=${frame.vy?.toFixed(2)}`);
      }
      console.log(`::notice title=PEEL_WINDOW_${report.leg}::${JSON.stringify({
        contact: report.contact, radius, published,
      }).slice(0, 3000)}`);
    }
  } catch (error) {
    console.log(`::error title=PEEL_WINDOW_${path.basename(String(dir))}::${String(error.message ?? error).slice(0, 500)}`);
    process.exitCode = 1;
  }
}
