import { spawn } from 'node:child_process';
import { setTimeout as delay } from 'node:timers/promises';
import { existsSync, readFileSync, rmSync } from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const projectRoot = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const releaseDir = path.join(projectRoot, 'release');
const executable =
  process.argv[2] ??
  (process.platform === 'win32'
    ? path.join(releaseDir, 'win-unpacked', 'Aussie Rules 3D.exe')
    : path.join(releaseDir, 'linux-unpacked', 'aussie-rules-3d'));
const reportPath = path.join(releaseDir, '.desktop-smoke-report.json');

if (!existsSync(executable)) {
  console.error(`Packaged executable not found: ${executable}`);
  console.error('Build the unpacked app with `npm run desktop:build`, or pass its executable path.');
  process.exit(1);
}

rmSync(reportPath, { force: true });
const args = [
  ...(process.platform === 'linux' ? ['--no-sandbox'] : []),
  `--desktop-smoke-report=${reportPath}`,
];
const child = spawn(executable, args, {
  cwd: projectRoot,
  stdio: 'ignore',
  windowsHide: true,
});
let exitCode;
child.on('exit', (code) => {
  exitCode = code;
});

const deadline = Date.now() + 90_000;
while (Date.now() < deadline && !existsSync(reportPath) && exitCode === undefined) {
  await delay(250);
}

if (!existsSync(reportPath)) {
  child.kill();
  throw new Error(
    exitCode === undefined
      ? 'Packaged app did not complete its smoke check within 90 seconds.'
      : `Packaged app exited (${exitCode}) without writing a smoke report.`,
  );
}

const report = JSON.parse(readFileSync(reportPath, 'utf8'));
console.log(JSON.stringify(report, null, 2));
if (!report.ok) {
  child.kill();
  process.exitCode = 1;
} else {
  const exitDeadline = Date.now() + 10_000;
  while (Date.now() < exitDeadline && exitCode === undefined) await delay(100);
  if (exitCode === undefined) {
    child.kill();
    throw new Error('Packaged app passed resource checks but did not shut down cleanly.');
  }
  if (exitCode !== 0) throw new Error(`Packaged app exited with code ${exitCode}.`);
  console.log(`Packaged app smoke check passed: ${executable}`);
}
