import { expect, it } from 'vitest';
import { scorecardInput, type MatchStats } from '../tools/match_stats';

const row: MatchStats = {
  seed: 42, seconds: 300, goals: 4, behinds: 3, shots: 9, shotsUnderPressure: 2,
  shotDistanceMean: 38, goalsByTeam: [2, 2], kicks: 20, handballs: 10, disposals: 30,
  marks: 8, tackles: 5, freeKicks: 2, ballUps: 4, throwIns: 3, instantRepeats: 0,
  longestRepeatRun: 0, heldLiveSeconds: 30, heldAnySeconds: 40, liveSeconds: 180,
};

it('emits versioned match rows, reproducible provenance, broadcast-facing rates, and explicit gaps', () => {
  const report = scorecardInput([row], 'a'.repeat(40), {
    seconds_per_match: 300, seed_start: 42, seed_stride: 1, match_count: 1,
  });
  expect(report.schema).toBe('arena-sport-match-stats-v1');
  expect(report.ruleset).toBe('AFL_2026');
  expect(report.source_commit).toBe('a'.repeat(40));
  expect(report.matches[0].values.kick_handball_ratio).toBe(2);
  expect(report.matches[0].values.goal_share_of_scores).toBe(4 / 7);
  expect(report.unmeasured_metrics).toContain('inside_50_entries');
});

it('represents denominator-dependent rates as missing rather than zero', () => {
  const empty = { ...row, handballs: 0, disposals: 0, kicks: 0, goals: 0, behinds: 0 };
  const report = scorecardInput([empty], 'a'.repeat(40), {
    seconds_per_match: 300, seed_start: 42, seed_stride: 1, match_count: 1,
  });
  expect(report.matches[0].values.kick_handball_ratio).toBeNull();
  expect(report.matches[0].values.tackles_per_disposal).toBeNull();
  expect(report.matches[0].values.goal_share_of_scores).toBeNull();
});
