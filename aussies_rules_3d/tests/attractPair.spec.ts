import { it, expect } from 'vitest';
import { mkdtempSync, mkdirSync, writeFileSync, rmSync, readFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { spawnSync } from 'node:child_process';
const check = (mutate: (dir: string) => void = () => {}) => {
  const root = mkdtempSync(join(tmpdir(), 'attract-pair-'));
  try {
    for (const leg of ['original', 'lod']) {
      const dir = join(root, leg); mkdirSync(dir);
      const frames = Array.from({ length: 36 }, (_, i) => {
        const tick = (i + 1) * 30, state = `state-${i}.json`;
        writeFileSync(join(dir, state), JSON.stringify({ scenario: 'attract', tick, simulationSeconds: tick/60,
          seed: 0x5eed5eed, phase: 'live', view: ['broadcast','aerial','wing'][Math.floor(tick/540)%3],
          worldBall: [1,2,3], ballNdc: [0,0,0.9], cameraPosition: [0,20,80], fov: 46 }));
        return { state };
      });
      writeFileSync(join(dir,'recording.json'), JSON.stringify({ complete: true, ticksPerFrame: 30, frames }));
    }
    mutate(join(root,'lod'));
    return spawnSync(process.execPath, ['tools/check_attract_pair.mjs', join(root,'original'), join(root,'lod')], { encoding: 'utf8' });
  } finally { rmSync(root, { recursive: true, force: true }); }
};
const changeState = (dir: string, key: string, value: unknown) => {
  const p = join(dir, 'state-0.json'); const s = JSON.parse(readFileSync(p,'utf8'));
  s[key] = value; writeFileSync(p, JSON.stringify(s));
};
it('accepts identical complete fixed-tick passages', () => { expect(check().status).toBe(0); });
it('rejects incomplete captures and shifted ticks', () => {
  expect(check(dir => writeFileSync(join(dir,'recording.json'), JSON.stringify({ complete: false }))).status).not.toBe(0);
  expect(check(dir => changeState(dir,'tick',31)).status).not.toBe(0);
});
it('rejects changed camera/seed, invalid projection and wrong view timing', () => {
  for (const [key, value] of [['cameraPosition',[0,21,80]],['seed',42],['ballNdc',[null,0,0]],['view','wing']] as const)
    expect(check(dir => changeState(dir,key,value)).status).not.toBe(0);
});

it('reports exact first differing field and source values without relaxing equality', () => {
  const r=check(dir=>changeState(dir,'fov',46.00000000001));
  expect(r.status).not.toBe(0);
  expect(r.stdout).toContain('Attract pair first difference');
  expect(r.stdout).toContain('"key":"fov"');
  expect(r.stdout).toContain('46.00000000001');
});

it('summarizes all frames and fields while retaining strict rejection', () => {
  const r=check(dir=>{
    changeState(dir,'ballNdc',[1e-18,0,0.9]);
    const p=join(dir,'state-35.json');const s=JSON.parse(readFileSync(p,'utf8'));
    s.cameraPosition=[0,25,80];writeFileSync(p,JSON.stringify(s));
  });
  expect(r.status).not.toBe(0);
  expect(r.stdout).toContain('"differingFrames":2');
  expect(r.stdout).toContain('"maxAbsoluteDelta":5');
  expect(r.stdout).toContain('"tick":1080');
});

it('rejects partial expanded camera evidence instead of dropping it',()=>{
  expect(check(dir=>changeState(dir,'cameraProjection',Array(16).fill(0))).status).not.toBe(0);
});
