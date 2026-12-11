import fs from 'node:fs';
import path from 'node:path';

/**
 * Publish a capture leg's outcome as a check annotation (#694).
 *
 * The reason this exists: a capture leg that dies after one frame is invisible
 * from outside the run. Its `recording.json` explaining why, and its console log,
 * both live in the artifact - and an artifact download 302s to a blob host that
 * not every reviewing environment can reach. Annotations are served by
 * `api.github.com`, so they are readable from anywhere that can read the PR.
 *
 * So the leg says why it stopped, in the one place a reviewer can always see.
 */
const dir = process.argv[2];
const leg = path.basename(String(dir ?? '').replace(/\/+$/, '')) || 'capture';
const MAX = 3000;

function readJson(file) {
  try {
    return JSON.parse(fs.readFileSync(file, 'utf8'));
  } catch {
    return null;
  }
}

function tail(text, limit = MAX) {
  const trimmed = String(text ?? '').trim();
  return trimmed.length <= limit ? trimmed : `…${trimmed.slice(-limit)}`;
}

if (!dir || !fs.existsSync(dir)) {
  console.log(`::warning title=CAPTURE_OUTCOME_${leg}::capture directory missing: ${dir}`);
  process.exit(0);
}

const recording = readJson(path.join(dir, 'recording.json'));
const frames = Number(recording?.frames?.length ?? 0);
const expected = Number(recording?.expectedFrames ?? 0);
const complete = recording?.complete === true;

const files = fs.readdirSync(dir);
const previews = files.filter((f) => /^preview-\d+\.jpg$/.test(f)).sort();
const summary = JSON.stringify({
  leg,
  complete,
  frames,
  expectedFrames: expected,
  // Named on purpose: a leg can capture every frame and still publish no preview,
  // which looks identical to a leg that never ran if all you can see is annotations.
  previews,
  exitReason: recording?.exitReason ?? 'no recording.json',
  wallSeconds: recording?.wallSeconds ?? null,
});
console.log(`::${complete ? 'notice' : 'warning'} title=CAPTURE_OUTCOME_${leg}::${summary.slice(0, MAX)}`);

if (!complete) {
  // The console log is where the thrown error lands; quote its tail rather than
  // making a reviewer go and find an artifact they may not be able to download.
  const logFile = path.join(dir, 'console.log');
  if (fs.existsSync(logFile)) {
    const lines = fs.readFileSync(logFile, 'utf8').split('\n').filter((l) => l.trim());
    console.log(`::warning title=CAPTURE_LOG_${leg}::${tail(lines.slice(-8).join(' | '))}`);
  }
  const stack = path.join(dir, 'electron.log');
  if (fs.existsSync(stack)) {
    const lines = fs.readFileSync(stack, 'utf8').split('\n').filter((l) => /error|failed|throw/i.test(l));
    if (lines.length) console.log(`::warning title=CAPTURE_ELECTRON_${leg}::${tail(lines.slice(-6).join(' | '))}`);
  }
}
