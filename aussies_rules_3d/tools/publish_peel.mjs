import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { publishPreview } from './publish_preview.mjs';
import { readPointBounce, summarisePeel } from './peel_report.mjs';

/**
 * Publish the frames either side of the contact, and nothing else (#694).
 *
 * The first peel capture published four frames 24 ticks apart, which bracketed the
 * bounce by 0.4 s on a 0.45 s flight: the frames showed an oval in the air and an oval
 * near the ground, and the peel itself lived entirely between two of them. This picks
 * the window by the contact the report finds, so the frames are the ones that can show
 * the deflection - the `before` frames leading into it and the `after` frames coming
 * out of it, on whatever spacing the capture used.
 *
 * The window is deliberately small: the annotation transport drops evidence silently
 * past a per-step budget (see the workflow), and the same run showed a nine-frame
 * window arriving as three and a half pictures. Four frames in four steps is what has
 * been observed to survive intact.
 *
 * Nothing here is a new source of truth: the window comes from `summarisePeel`, which
 * reads the capture's own state files.
 */
export function peelWindow(frames, contactTick, before, after, stride = 1) {
  for (const [name, count] of [['before', before], ['after', after]]) {
    if (!Number.isInteger(count) || count < 0) throw new Error(`${name} must be a non-negative integer`);
  }
  if (!Number.isInteger(stride) || stride < 1) throw new Error('stride must be a positive integer');
  const contact = frames.findIndex((frame) => frame.tick === contactTick);
  if (contact < 0) return [];
  const first = Math.max(0, contact - before);
  const last = Math.min(frames.length - 1, contact + after);
  const picked = [];
  for (let i = first; i <= last; i += stride) picked.push({ ...frames[i], offset: i - contact });
  return picked;
}

if (process.argv[1] && import.meta.url === pathToFileURL(path.resolve(process.argv[1])).href) {
  const args = process.argv.slice(2);
  const flagsWithValues = new Set(['--before', '--after', '--stride', '--id-offset', '--profile', '--slot']);
  const parsed = new Map();
  const positionals = [];
  for (let i = 0; i < args.length; i++) {
    if (flagsWithValues.has(args[i])) { parsed.set(args[i], args[i + 1]); i++; } else if (!args[i].startsWith('--')) positionals.push(args[i]);
  }
  const dir = positionals[0];
  const before = Number(parsed.get('--before') ?? 2);
  const after = Number(parsed.get('--after') ?? 1);
  const idOffset = Number(parsed.get('--id-offset') ?? 200);
  const stride = Number(parsed.get('--stride') ?? 1);
  const slot = parsed.has('--slot') ? Number(parsed.get('--slot')) : null;
  const list = parsed.has('--list');
  const profileFile = parsed.get('--profile')
    ?? path.join(path.dirname(fileURLToPath(import.meta.url)), '..', '..', 'shared', 'sports_core', 'params', 'ball_aussie_oval.txt');
  try {
    const report = summarisePeel(dir, readPointBounce(profileFile));
    if (!report.contact) {
      console.log(`::warning title=PEEL_WINDOW_${report.leg}::no contact found, so no window to publish`);
    } else {
      const window = peelWindow(report.framesTable, report.contact.tick, before, after, stride);
      const lines = window.map((frame) => ({
        id: String(idOffset + window.indexOf(frame)).padStart(3, '0'),
        frame: frame.index,
        tick: frame.tick,
        x: frame.x,
        y: frame.y,
        vy: frame.vy,
      }));
      if (list) {
        // The ids no longer spell a frame number, so the map has to be published
        // somewhere a reviewer will read it.
        console.log(`::notice title=PEEL_WINDOW_${report.leg}::${JSON.stringify({ contact: report.contact, window: lines }).slice(0, 3000)}`);
      } else {
        const chosen = slot === null ? window : window.filter((frame) => window.indexOf(frame) === slot);
        if (slot !== null && chosen.length === 0) throw new Error(`no frame at slot ${slot}`);
        for (const frame of chosen) {
          const file = path.join(dir, `preview-${frame.index}.jpg`);
          if (!fs.existsSync(file)) { console.log(`::warning title=PEEL_MISSING_${frame.index}::no preview written for frame ${frame.index}`); continue; }
          // Labelled by position in the window, so the ids do not move when the contact
          // frame does: 200 is always the first frame before the bounce shown here.
          publishPreview(file, idOffset, String(window.indexOf(frame)));
        }
      }
    }
  } catch (error) {
    console.log(`::error title=PEEL_WINDOW_${path.basename(String(dir))}::${String(error.message ?? error).slice(0, 500)}`);
    process.exitCode = 1;
  }
}
