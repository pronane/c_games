import { it, expect } from 'vitest';
import { createRequire } from 'node:module';
import { execFileSync } from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
const require = createRequire(import.meta.url);
type Annotation = { title: string; message: string };
const { encodePreview, decodePreviews, previewId } = require('../tools/preview_transport.cjs') as {
  encodePreview(id: string, bytes: Buffer): Annotation[];
  decodePreviews(a: Annotation[]): { images: { id: string; bytes: Buffer }[]; errors: { id: string; reason: string }[] };
  previewId(frameId: string, offset?: number): string;
};
function jpeg() {
  const data = Buffer.alloc(9000, 170);
  data[0] = 255; data[1] = 216; data[data.length - 2] = 255; data[data.length - 1] = 217;
  return data;
}
it('round-trips a preview through 4096-character-limited, out-of-order annotations', () => {
  const input = jpeg();
  const chunks = encodePreview('006', input);
  expect(chunks.length).toBeLessThanOrEqual(5);
  for (const part of chunks) expect(part.message.length).toBeLessThan(4096);
  const result = decodePreviews(chunks.reverse().map(a => ({ ...a, message: a.message.slice(0, 4096) })));
  expect(result.errors).toEqual([]);
  expect(result.images[0].bytes.equals(input)).toBe(true);
});
it('rejects missing, duplicate and truncated chunks rather than showing a grey partial JPEG', () => {
  const parts = encodePreview('000', jpeg());
  for (const bad of [parts.slice(1), [...parts, parts[0]], parts.map((p, i) => i ? p : { ...p, message: p.message.slice(0, 100) })]) {
    expect(decodePreviews(bad).images).toEqual([]);
    expect(decodePreviews(bad).errors).toHaveLength(1);
  }
});
it('rejects changed content even with an intact JPEG envelope', () => {
  const parts = encodePreview('012', jpeg());
  const changed = JSON.parse(parts[0].message);
  changed.data = changed.data.slice(0, 100) + 'AAAA' + changed.data.slice(104);
  parts[0].message = JSON.stringify(changed);
  expect(decodePreviews(parts).images).toEqual([]);
  expect(decodePreviews(parts).errors[0].reason).toContain('integrity');
});
it('refuses legacy unverified annotations and oversize publication', () => {
  expect(decodePreviews([{ title: 'GAMEPLAY_PREVIEW_000', message: jpeg().toString('base64').slice(0, 4096) }]).images).toEqual([]);
  expect(() => encodePreview('000', Buffer.alloc(10001))).toThrow();
});
it('keeps a second capture leg from overwriting the first (#694)', () => {
  // Both legs number their frames 000, 006, ... so the ids have to be moved apart.
  expect(previewId('000')).toBe('000');
  expect(previewId('000', 100)).toBe('100');
  expect(previewId('030', 100)).toBe('130');
  expect(() => previewId('000', 1000)).toThrow();
  expect(() => previewId('abc')).toThrow();
  // ... and the two legs' pictures decode as separate images, not one over the other.
  const match = encodePreview(previewId('006'), jpeg());
  const other = jpeg();
  other[100] ^= 1;   // different pixels, same JPEG envelope
  const ball = encodePreview(previewId('006', 100), other);
  const ids = decodePreviews([...match, ...ball]).images.map(i => i.id).sort();
  expect(ids).toEqual(['006', '106']);
});
it('publishes with and without --id-offset (the match leg has no offset)', () => {
  // The publication script is the only caller, so exercise it as the workflow does:
  // a plain invocation regressed once when the offset flag was added.
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'preview-'));
  const jpegPath = path.join(dir, 'preview-006.jpg');
  fs.writeFileSync(jpegPath, jpeg());
  fs.writeFileSync(path.join(dir, 'state-006.json'), JSON.stringify({ tick: 750, phase: 'live', worldBall: [1, 1, 1] }));
  const script = path.join(__dirname, '..', 'tools', 'publish_preview.mjs');
  const plain = execFileSync('node', [script, jpegPath], { encoding: 'utf8' });
  expect(plain).toContain('GAMEPLAY_PREVIEW_006_PART_0');
  expect(plain).toContain('GAMEPLAY_STATE_006');
  const offset = execFileSync('node', [script, '--id-offset', '100', jpegPath], { encoding: 'utf8' });
  expect(offset).toContain('GAMEPLAY_PREVIEW_106_PART_0');
  expect(offset).toContain('GAMEPLAY_STATE_106');
  fs.rmSync(dir, { recursive: true, force: true });
});
it('publishes a whole leg and reports what it published', () => {
  // The workflow's shell glob was silent when it matched nothing, so the leg
  // publication says its count in an annotation instead.
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'leg-'));
  for (const frame of ['000', '006']) fs.writeFileSync(path.join(dir, `preview-${frame}.jpg`), jpeg());
  const script = path.join(__dirname, '..', 'tools', 'publish_leg.mjs');
  const out = execFileSync('node', [script, '--id-offset', '100', dir], { encoding: 'utf8' });
  expect(out).toContain('GAMEPLAY_PREVIEW_100_PART_0');
  expect(out).toContain('GAMEPLAY_PREVIEW_106_PART_0');
  expect(out).toMatch(/title=CAPTURE_PUBLISH_leg-\w+::\{"published":2,"ids":\["100","106"\]/);
  // An empty leg reports zero rather than exiting silently.
  const empty = fs.mkdtempSync(path.join(os.tmpdir(), 'leg-'));
  expect(execFileSync('node', [script, empty], { encoding: 'utf8' })).toContain('"published":0');
  fs.rmSync(dir, { recursive: true, force: true });
  fs.rmSync(empty, { recursive: true, force: true });
});
