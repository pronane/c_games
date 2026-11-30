import { it, expect } from 'vitest';
import { framingEvidence } from '../tools/framing_evidence.mjs';
it('retains failing and successful framing evidence with explanatory invalid poses', () => {
  const rows = ['noise', 'AB_CAMSTAT frames=2 ball_in=0', 'AB_PLAY {}', 'AB_CAM_INVALID {"near":0.5}', 'AB_CAMSTAT frames=2 ball_in=100'];
  expect(framingEvidence(rows.join('\n'))).toEqual({ totalLines: 4, truncated: false, lines: rows.slice(1) });
});
it('bounds evidence and explicitly reports truncation', () => {
  const result = framingEvidence(Array(100).fill('AB_CAMSTAT '+ 'x'.repeat(3000)).join('\n'));
  expect(result.totalLines).toBe(100); expect(result.truncated).toBe(true);
  expect(result.lines).toHaveLength(80); expect(result.lines[0].length).toBe(2400);
});
