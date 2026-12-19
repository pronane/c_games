#!/usr/bin/env node
/** Standalone deterministic Aussie tactical telemetry exporter (#1007). */
import { createHash } from 'node:crypto';
import { execFileSync } from 'node:child_process';
import { mkdirSync, readFileSync, writeFileSync } from 'node:fs';
import { dirname, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { createServer } from 'vite';

const appRoot = resolve(dirname(fileURLToPath(import.meta.url)), '..');
const repoRoot = resolve(appRoot, '..');

function usage() {
  return 'usage: node tools/tactical_telemetry.mjs --seed N --ticks N --sample-every N --scenario NAME --commit SHA --out PATH [--meta-out PATH] [--allow-dirty-diagnostic]';
}

function parseArgs(argv) {
  const options = {
    seed: 11,
    ticks: 3600,
    sampleEvery: 30,
    scenario: 'open-play',
    commit: '',
    out: '',
    metaOut: '',
    allowDirty: false,
  };
  for (let i = 0; i < argv.length; i++) {
    const arg = argv[i];
    const take = () => {
      if (i + 1 >= argv.length) throw new Error(`missing value after ${arg}\n${usage()}`);
      return argv[++i];
    };
    if (arg === '--seed') options.seed = Number(take());
    else if (arg === '--ticks') options.ticks = Number(take());
    else if (arg === '--sample-every') options.sampleEvery = Number(take());
    else if (arg === '--scenario') options.scenario = take();
    else if (arg === '--commit') options.commit = take();
    else if (arg === '--out') options.out = take();
    else if (arg === '--meta-out') options.metaOut = take();
    else if (arg === '--allow-dirty-diagnostic') options.allowDirty = true;
    else if (arg === '--help' || arg === '-h') return null;
    else throw new Error(`unknown argument ${arg}\n${usage()}`);
  }
  if (!options.out) throw new Error(`--out is required\n${usage()}`);
  return options;
}

function sha256(bytes) {
  return createHash('sha256').update(bytes).digest('hex');
}

function fileHash(path) {
  return sha256(readFileSync(path));
}

function worktreeIdentity() {
  const commit = execFileSync('git', ['rev-parse', 'HEAD'], { cwd: repoRoot, encoding: 'utf8' }).trim();
  const status = execFileSync('git', ['status', '--porcelain=v1'], { cwd: repoRoot, encoding: 'utf8' });
  const trackedPatch = execFileSync('git', ['diff', '--binary', 'HEAD'], { cwd: repoRoot, maxBuffer: 128 * 1024 * 1024 });
  const untrackedPaths = execFileSync('git', ['ls-files', '--others', '--exclude-standard', '-z'], { cwd: repoRoot, encoding: 'utf8' })
    .split('\0').filter(Boolean).sort();
  const untracked = untrackedPaths.map((path) => ({
    path,
    sha256: fileHash(resolve(repoRoot, path)),
  }));
  const patchIdentity = JSON.stringify({
    tracked_patch_sha256: sha256(trackedPatch),
    untracked,
  });
  return {
    commit,
    dirty: status.length > 0,
    patchSha256: sha256(patchIdentity),
    trackedPatchSha256: sha256(trackedPatch),
    untracked,
  };
}

const options = parseArgs(process.argv.slice(2));
if (!options) {
  console.log(usage());
  process.exit(0);
}

let server;
try {
  if (!/^[0-9a-f]{40}$/.test(options.commit)) {
    throw new Error('--commit must be the exact 40-character source commit');
  }
  const identity = worktreeIdentity();
  if (identity.commit !== options.commit) {
    throw new Error(`--commit ${options.commit} does not match HEAD ${identity.commit}`);
  }
  if (identity.dirty && !options.allowDirty) {
    throw new Error('worktree is dirty; commit --allow-dirty-diagnostic only for non-acceptance diagnostics');
  }
  const thresholdsPath = resolve(repoRoot, 'shared/gameplay_acceptance/thresholds.json');
  const thresholdsRaw = readFileSync(thresholdsPath);
  const thresholds = JSON.parse(thresholdsRaw.toString('utf8'));
  const support = thresholds.sports.aussie.support;
  const packageJson = JSON.parse(readFileSync(resolve(appRoot, 'package.json'), 'utf8'));
  const artifactPaths = [
    'src/sim/tacticalTelemetryExporter.ts',
    'src/sim/match.ts',
    'src/sim/ai.ts',
    'src/sim/teamPlan.ts',
    'src/sim/captureScenario.ts',
    'src/sim/fixedStep.ts',
    'src/rules/engine.ts',
    'src/rules/types.ts',
  ];
  const toolPaths = [
    'package.json',
    'package-lock.json',
    'vite.config.ts',
    'tools/tactical_telemetry.mjs',
  ];
  const artifactHashes = Object.fromEntries(artifactPaths.map((path) => [path, fileHash(resolve(appRoot, path))]));
  const toolHashes = Object.fromEntries(toolPaths.map((path) => [path, fileHash(resolve(appRoot, path))]));
  toolHashes['shared/gameplay_acceptance/thresholds.json'] = sha256(thresholdsRaw);
  const configuration = {
    build_system: 'vite-ssr-middlewaremode-no-listener',
    platform: {
      os: process.platform,
      arch: process.arch,
      node: process.version,
    },
    tools: {
      node: process.version,
      vite: packageJson.devDependencies.vite,
      vitest: packageJson.devDependencies.vitest,
      typescript: packageJson.devDependencies.typescript,
    },
    provenance: {
      source_commit: identity.commit,
      worktree_dirty: identity.dirty,
      worktree_verified_clean: !identity.dirty,
      worktree_patch_sha256: identity.patchSha256,
      tracked_patch_sha256: identity.trackedPatchSha256,
      untracked_files: identity.untracked,
      diagnostic_only: identity.dirty,
    },
  };
  server = await createServer({
    root: appRoot,
    configFile: resolve(appRoot, 'vite.config.ts'),
    server: { middlewareMode: true },
    appType: 'custom',
    logLevel: 'error',
  });
  const exporter = await server.ssrLoadModule('/src/sim/tacticalTelemetryExporter.ts');
  const result = exporter.runAussieTelemetry({
    seed: options.seed,
    ticks: options.ticks,
    sampleEvery: options.sampleEvery,
    scenario: options.scenario,
    commit: options.commit,
    configuration,
    artifactHashes,
    toolHashes,
    support: {
      min_range_m: support.min_range_m,
      max_range_m: support.max_range_m,
      min_lane_clearance_m: support.min_lane_clearance_m,
      min_receiver_space_m: support.min_receiver_space_m,
    },
  });
  mkdirSync(dirname(resolve(options.out)), { recursive: true });
  writeFileSync(options.out, result.text);
  const metadata = {
    sport: 'aussie',
    scenario: options.scenario,
    seed: options.seed,
    out: resolve(options.out),
    bytes: Buffer.byteLength(result.text),
    telemetry_sha256: sha256(result.text),
    final_state_sha256: sha256(result.final_state_sha256_input),
    repeatability: result.repeatability,
    diagnostic_only: identity.dirty,
  };
  if (options.metaOut) {
    mkdirSync(dirname(resolve(options.metaOut)), { recursive: true });
    writeFileSync(options.metaOut, `${JSON.stringify(metadata, null, 2)}\n`);
  }
  console.log(JSON.stringify(metadata, null, 2));
} catch (error) {
  console.error(`aussie-tactical-telemetry: FAIL: ${error instanceof Error ? error.message : String(error)}`);
  process.exitCode = 1;
} finally {
  if (server) await server.close();
}
