import { describe, it, expect } from 'vitest';
import { readFileSync } from 'node:fs';

const readText = (rel: string) => readFileSync(new URL(`../${rel}`, import.meta.url), 'utf8');
const readJson = (rel: string) => JSON.parse(readText(rel));

describe('current status & doc consistency (#505)', () => {
  it('authoritative status page matches the 49-clip / 1,707-row runtime and package deps', () => {
    const status = readText('docs/CURRENT_STATUS.md');
    const manifest = readJson('public/assets/afl_motion.json');
    const features = readJson('public/assets/afl_motion_features.json');
    const pkg = readJson('package.json');

    expect(manifest.clips).toHaveLength(49);
    expect(features.rows).toHaveLength(1707);
    expect(status).toContain('49 clips');
    expect(status).toContain('1,707');
    expect(status).toContain('52 joints');
    expect(status).toContain('0 vulnerabilities');
    expect(status).toContain(pkg.devDependencies.vitest);
    expect(status).toContain(pkg.devDependencies.electron);
    expect(status).toContain(pkg.dependencies.three);
  });

  it('README and INSTALL link CURRENT_STATUS.md and avoid superseded 32-clip / 86-test claims', () => {
    const readme = readText('README.md');
    const install = readText('INSTALL.md');

    expect(readme).toContain('docs/CURRENT_STATUS.md');
    expect(install).toContain('docs/CURRENT_STATUS.md');
    expect(readme).toContain('49 clips');
    expect(install).toContain('49-clip');
    expect(readme).not.toMatch(/\b86 (vitest )?tests\b/i);
    expect(install).not.toMatch(/\b86 tests\b/i);
    expect(readme).not.toContain('32 clips');
    expect(readme).not.toContain('32 shipped');
  });
});
