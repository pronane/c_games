import { createHash } from 'node:crypto';
import { execFileSync } from 'node:child_process';
import { readdir, readFile, stat, writeFile } from 'node:fs/promises';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const projectRoot = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const releaseDir = path.join(projectRoot, 'release');
const manifestPath = path.join(releaseDir, 'manifest.json');

async function measure(entryPath) {
  const entryStat = await stat(entryPath);
  if (entryStat.isFile()) {
    const bytes = await readFile(entryPath);
    return {
      path: path.relative(releaseDir, entryPath),
      kind: 'download',
      bytes: entryStat.size,
      sha256: createHash('sha256').update(bytes).digest('hex'),
    };
  }

  let bytes = 0;
  for (const entry of await readdir(entryPath, { withFileTypes: true })) {
    const childPath = path.join(entryPath, entry.name);
    bytes += entry.isDirectory() ? (await measure(childPath)).bytes : (await stat(childPath)).size;
  }
  return { path: path.relative(releaseDir, entryPath), kind: 'unpacked', bytes };
}

const entries = await readdir(releaseDir, { withFileTypes: true });
const packages = [];
for (const entry of entries) {
  if (
    entry.name === 'manifest.json' ||
    entry.name.startsWith('.') ||
    entry.name.endsWith('.blockmap') ||
    entry.name.endsWith('.yml')
  ) {
    continue;
  }
  packages.push(await measure(path.join(releaseDir, entry.name)));
}

if (packages.length === 0) {
  throw new Error('No packaged desktop artifacts found in release/.');
}

const manifest = {
  product: 'Aussie Rules 3D',
  version: JSON.parse(await readFile(path.join(projectRoot, 'package.json'), 'utf8')).version,
  sourceCommit:
    process.env.GITHUB_SHA ??
    execFileSync('git', ['rev-parse', 'HEAD'], { cwd: projectRoot, encoding: 'utf8' }).trim(),
  builtAt: new Date().toISOString(),
  builderHost: `${process.platform}-${process.arch}`,
  packages,
  packagedSmokeReport: null,
};

try {
  manifest.packagedSmokeReport = JSON.parse(
    await readFile(path.join(releaseDir, '.desktop-smoke-report.json'), 'utf8'),
  );
} catch (error) {
  if (error.code !== 'ENOENT') throw error;
  // A package can be measured before a smoke run; no smoke result is implied.
}

await writeFile(manifestPath, `${JSON.stringify(manifest, null, 2)}\n`);
console.log(`Wrote ${path.relative(projectRoot, manifestPath)}`);
console.log(JSON.stringify(packages, null, 2));
