import fs from 'node:fs';
import path from 'node:path';

/**
 * What the peel did, next to the frames that show it (#694).
 *
 * The frames are the evidence for "does it look right"; this is the arithmetic that
 * says what "right" means for that particular landing - the tumble at contact, the
 * peel angle the model derives from it, and the velocity either side. Without it a
 * reviewer has to guess whether a deflection is the peel or a bounce.
 *
 * Reads the same `state-NNN.json` files the capture writes; no renderer, no GPU.
 */

/** `point_bounce` from the profile a capture leg ran with. */
export function readPointBounce(file) {
  const text = fs.readFileSync(file, 'utf8');
  const match = /^\s*point_bounce\s*=\s*([0-9.]+)/m.exec(text);
  if (!match) throw new Error(`${file}: point_bounce not found`);
  return Number(match[1]);
}

const byIndex = (a, b) => a.index.localeCompare(b.index);

export function summarisePeel(dir, pointBounce) {
  const states = fs.readdirSync(dir)
    .filter((name) => /^state-\d+\.json$/.test(name))
    .sort()
    .map((name) => ({ index: name.slice(6, 9), ...JSON.parse(fs.readFileSync(path.join(dir, name), 'utf8')) }));
  if (states.length < 2) throw new Error('need at least two captured states');

  const frames = states.map((state) => ({
    index: state.index,
    tick: state.tick,
    // x as well as y: the peel is a sideways push, so the path it leaves is the
    // evidence, and a table with only heights cannot show one.
    x: state.worldBall?.[0] ?? null,
    y: state.worldBall?.[1] ?? null,
    vx: state.ballVelocity?.[0] ?? null,
    vy: state.ballVelocity?.[1] ?? null,
    tumble: state.tumble ?? null,
  })).sort(byIndex);

  // Contact is the first frame where a falling ball stops falling: it either
  // rebounds (vy turns positive) or is absorbed (vy reaches zero). A descending
  // frame on its own is just a descending ball, so height is not used to infer it.
  let contact = -1;
  for (let i = 1; i < frames.length; i++) {
    const before = frames[i - 1];
    const now = frames[i];
    if (before.vy === null || now.vy === null) continue;
    if (before.vy < 0 && now.vy >= 0) {
      contact = i;
      break;
    }
  }

  const profile = states[0].ballProfile ?? 'unknown';
  if (contact < 0) {
    return { leg: path.basename(dir), frames: frames.length, profile, contact: null, framesTable: frames };
  }
  const before = frames[contact - 1];
  const after = frames[contact];
  // The model's own rule: phi = point_bounce * sin(2 * tumble) at contact.
  const tumble = before.tumble ?? 0;
  const peelRad = pointBounce * Math.sin(2 * tumble);
  return {
    leg: path.basename(dir),
    frames: frames.length,
    profile,
    contact: {
      tick: after.tick,
      y: after.y,
      tumbleAtContact: tumble,
      peelRadians: Number(peelRad.toFixed(4)),
      peelDegrees: Number(((peelRad * 180) / Math.PI).toFixed(1)),
      vyBefore: before.vy,
      vyAfter: after.vy,
      vxBefore: before.vx,
      vxAfter: after.vx,
    },
    framesTable: frames,
  };
}

if (process.argv[1] && import.meta.url.endsWith(path.basename(process.argv[1]))) {
  const dir = process.argv[2];
  const profileFile = process.argv[3]
    ?? path.join(path.dirname(new URL(import.meta.url).pathname), '..', '..', 'shared', 'sports_core', 'params', 'ball_aussie_oval.txt');
  try {
    const report = summarisePeel(dir, readPointBounce(profileFile));
    if (!report.contact) {
      console.log(`::warning title=PEEL_CONTACT_${report.leg}::no contact found in ${report.frames} frames (profile ${report.profile})`);
    } else {
      const { framesTable, ...summary } = report;
      console.log(`::notice title=PEEL_CONTACT_${report.leg}::${JSON.stringify(summary).slice(0, 3000)}`);
      // The frames around the contact, not all of them: a leg captures 90 and an
      // annotation holds 3000 characters, so a whole-leg table would be cut off in
      // exactly the place that matters.
      const near = framesTable.filter((f) => Math.abs(f.tick - report.contact.tick) <= 16);
      const table = near
        .map((f) => `${f.index} t=${f.tick} x=${f.x?.toFixed(3)} y=${f.y?.toFixed(3)} vx=${f.vx?.toFixed(2)} vy=${f.vy?.toFixed(2)} tumble=${f.tumble?.toFixed(3)}`)
        .join(' | ');
      console.log(`::notice title=PEEL_FRAMES_${report.leg}::${table.slice(0, 3000)}`);
    }
  } catch (error) {
    console.log(`::error title=PEEL_REPORT_${path.basename(String(dir))}::${String(error.message ?? error).slice(0, 500)}`);
    process.exitCode = 1;
  }
}
