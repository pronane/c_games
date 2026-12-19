/**
 * #831 match-metrics A/B harness (Aussie Rules leg).
 *
 * Runs seeded CPU-vs-CPU matches (attract mode, fixed 60 Hz step) in each
 * tactical-AI mode and collects the match metrics the outcome-trained
 * variants are gated on: possession ticks, scoring (goals/behinds), tackles
 * and turnovers won. The report is deterministic: run-to-run identity is
 * asserted, and the exact report text is pinned against
 * tests/data/ai_match_ab.json.
 *
 * Regenerate the pinned golden (development only):
 *   AI_MATCH_AB_WRITE=1 npx vitest run tests/aiMatchAb.spec.ts
 */
import { readFileSync, writeFileSync, existsSync } from 'node:fs';
import { join } from 'node:path';
import { describe, expect, it } from 'vitest';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';
import { configureAiMl, loadAai, AiMlMode } from '../src/sim/ai_intent_ml';
import { MatchSettings } from '../src/rules/types';

const MODES: AiMlMode[] = ['rule', 'learned', 'hybrid'];
const MATCHES = process.env.AI_MATCH_AB_MATCHES ? parseInt(process.env.AI_MATCH_AB_MATCHES, 10) : 4;
const TICKS = 3600; // 60 s of 60 Hz fixed step
const SEED_BASE = process.env.AI_MATCH_AB_SEED_BASE ? parseInt(process.env.AI_MATCH_AB_SEED_BASE, 10) : 3822;

interface Stats { poss: [number, number]; goals: [number, number]; behinds: [number, number]; tackles: [number, number]; turnovers: [number, number]; }

function emptyStats(): Stats {
  return { poss: [0, 0], goals: [0, 0], behinds: [0, 0], tackles: [0, 0], turnovers: [0, 0] };
}

function runMode(model: ReturnType<typeof loadAai> | null, mode: AiMlMode): Stats {
  configureAiMl(mode === 'rule' ? null : model, mode);
  const out = emptyStats();
  for (let m = 0; m < MATCHES; m++) {
    const settings: MatchSettings = {
      quarterSeconds: 60, quarters: 1, interchange: 5, rotationCap: 75,
      seed: SEED_BASE + m * 7919, difficulty: 'afl',
    };
    const sim = new MatchSim(settings);
    sim.attract = true;
    sim.start();
    let lastHolderTeam: number | null = null;
    let prevTackles = 0;
    for (let t = 0; t < TICKS; t++) {
      const s = sim.state;
      sim.update(1 / 60, emptyHumanIntent());
      /* Tackles are global in sim.diagnostics; attribute each landing to the
       * carrier's opponent (the tackler's team) — derived, documented. */
      if (sim.diagnostics.tackles > prevTackles) {
        const conceded = lastHolderTeam;
        if (conceded === 0 || conceded === 1) out.tackles[1 - conceded]++;
        prevTackles = sim.diagnostics.tackles;
      }
      const holderId = s.ball.holderId;
      const holder = holderId === null ? null : s.players.find((p) => p.id === holderId);
      const team = holder ? holder.team : null;
      if (team === 0 || team === 1) {
        out.poss[team]++;
        if (lastHolderTeam !== null && lastHolderTeam !== team) out.turnovers[team]++;
      }
      lastHolderTeam = team;
    }
    const s = sim.state;
    out.goals[0] += s.scores[0].goals;
    out.goals[1] += s.scores[1].goals;
    out.behinds[0] += s.scores[0].behinds;
    out.behinds[1] += s.scores[1].behinds;
  }
  configureAiMl(null, 'rule');
  return out;
}

function renderJson(stats: Record<AiMlMode, Stats>): string {
  const rows = MODES.map((m) => {
    const s = stats[m];
    return `    "${m}": {"poss": [${s.poss[0]}, ${s.poss[1]}], "goals": [${s.goals[0]}, ${s.goals[1]}], "behinds": [${s.behinds[0]}, ${s.behinds[1]}], "tackles": [${s.tackles[0]}, ${s.tackles[1]}], "turnovers_won": [${s.turnovers[0]}, ${s.turnovers[1]}]}`;
  });
  return `{\n  "sport": "aussie",\n  "seed_base": ${SEED_BASE},\n  "matches": ${MATCHES},\n  "ticks_per_match": ${TICKS},\n  "modes": {\n${rows.join(',\n')}\n  }\n}\n`;
}

const goldenPath = join(__dirname, 'data/ai_match_ab.json');
const outcomeMode = process.env.AI_MATCH_AB_OUTCOME === '1';
const modelFile = outcomeMode
  ? '../../shared/sports_core/models/tactical_outcome_v1.aai'
  : '../../shared/sports_core/models/tactical_v1.aai';
const modelBytes = new Uint8Array(readFileSync(join(__dirname, modelFile)));
const model = loadAai(modelBytes);

describe('ai_match_ab (Aussie leg)', () => {
  it('produces the pinned match-metrics report and is run-to-run identical', () => {
    const stats = {} as Record<AiMlMode, Stats>;
    const stats2 = {} as Record<AiMlMode, Stats>;
    for (const m of MODES) {
      stats[m] = runMode(model, m);
      stats2[m] = runMode(model, m); // determinism leg
    }
    const report = renderJson(stats);
    expect(renderJson(stats2)).toBe(report);
    if (process.env.AI_MATCH_AB_WRITE === '1') {
      writeFileSync(goldenPath, report);
    }
    if (outcomeMode) {
      // gate evidence leg: measured report for the outcome model, no golden
      const outName = process.env.AI_MATCH_AB_OUT || 'ai_match_ab_outcome_aussie.json';
      writeFileSync(join(__dirname, 'data', outName), report);
      expect(existsSync(join(__dirname, 'data', outName))).toBe(true);
    } else {
      expect(existsSync(goldenPath)).toBe(true);
      expect(report).toBe(readFileSync(goldenPath, 'utf8'));
    }
  }, 600_000);
});
