import { describe, it, expect } from 'vitest';
import { MatchSim, emptyHumanIntent } from '../src/sim/match';
import { AFL_SETTINGS } from '../src/rules/types';
import { formatInterchange } from '../src/rules/laws';
import { ReplayBuffer, ReplayDirector } from '../src/render/replayBuffer';
import { BroadcastDirector } from '../src/render/broadcastDirector';

describe('Broadcast presentation layer (#695)', () => {
  it('ReplayBuffer wraps cleanly and isolates snapshots from live MatchState mutations', () => {
    const sim = new MatchSim({ ...AFL_SETTINGS, seed: 42 });
    sim.start();
    const buf = new ReplayBuffer(40);
    for (let i = 0; i < 65; i++) {
      sim.update(1 / 60, emptyHumanIntent());
      buf.push(sim.state);
    }
    expect(buf.length).toBe(40);
    const frames = buf.orderedFrames();
    const savedBallX = frames[0].ball.x;
    sim.state.ball.x = 999;
    expect(frames[0].ball.x).toBe(savedBallX);
  });

  it('ReplayDirector cycles 3 angles at 0.5x without altering authoritative MatchSim outcomes', () => {
    const simA = new MatchSim({ ...AFL_SETTINGS, seed: 123 });
    simA.start();
    const buf = new ReplayBuffer(120);
    for (let i = 0; i < 90; i++) {
      simA.update(1 / 60, emptyHumanIntent());
      buf.push(simA.state);
    }
    const simB = new MatchSim({ ...AFL_SETTINGS, seed: 123 });
    simB.start();
    for (let i = 0; i < 90; i++) simB.update(1 / 60, emptyHumanIntent());

    const replay = new ReplayDirector();
    expect(replay.start(buf, 1.5, 60)).toBe(true);
    const seenCuts = new Set<string>();
    for (let t = 0; t < 360; t++) {
      const step = replay.step(1 / 60);
      if (!step) break;
      seenCuts.add(step.cutName);
      const pose = replay.computeCameraPose(step.frame, step.cutIndex, step.elapsed);
      expect(pose.fovy).toBeGreaterThan(25);
      if (step.finished) { replay.stop(); break; }
    }
    expect(seenCuts.size).toBeGreaterThanOrEqual(2);
    // Authoritative sim state was untouched by replay playback.
    for (let i = 0; i < 60; i++) {
      simA.update(1 / 60, emptyHumanIntent());
      simB.update(1 / 60, emptyHumanIntent());
    }
    expect(simA.state.ball).toEqual(simB.state.ball);
    expect(simA.state.scores).toEqual(simB.state.scores);
  });

  it('BroadcastDirector produces event-driven cuts, lower-thirds, and half-time summaries', () => {
    const sim = new MatchSim({ ...AFL_SETTINGS, seed: 42 });
    sim.start();
    const director = new BroadcastDirector();
    const teams = { homeName: 'Melbourne', awayName: 'Collingwood' };
    const kicker = sim.state.players[0];

    const goalRes = director.update(1 / 60, [
      { type: 'stat', playerId: kicker.id, team: 0, text: 'kick' },
      { type: 'goal', playerId: kicker.id, team: 0 },
    ], sim.state, teams);
    expect(goalRes.queueReplay).toBe(true);
    expect(director.recommendedMode).toBe('celebration');
    expect(director.lowerThird?.badge).toBe('GOAL');
    expect(director.lowerThird?.title).toContain(kicker.name);

    sim.state.clock.quarter = 2;
    director.update(1 / 60, [{ type: 'quarterEnd' }], sim.state, teams);
    expect(director.quarterSummary?.title).toBe('HALF TIME');
    expect(director.recommendedView).toBe('aerial');
  });

  it('keeps the card of the man who marked it, and says what a free kick was for', () => {
    const sim = new MatchSim({ ...AFL_SETTINGS, seed: 42 });
    sim.start();
    const director = new BroadcastDirector();
    const teams = { homeName: 'Home', awayName: 'Away' };
    const taker = sim.state.players[0];
    director.update(1 / 60, [
      { type: 'mark', playerId: taker.id, team: 0 },
      { type: 'freeKick', playerId: taker.id, team: 0, text: 'mark' },
    ], sim.state, teams);
    expect(director.lowerThird?.badge).toBe('MARK');
    expect(director.lowerThird?.title).toContain(taker.name);
    for (const [reason, says] of [
      ['lastDisposalOOB', 'LAST DISPOSAL'], ['pushInTheBack', 'PUSH IN THE BACK'], ['deliberateRushedBehind', 'RUSHED BEHIND'],
    ]) {
      director.update(1 / 60, [{ type: 'freeKick', playerId: taker.id, team: 0, text: reason }], sim.state, teams);
      expect(director.lowerThird?.badge).toBe('FREE KICK');
      expect(director.lowerThird?.subtitle).toContain(says);
    }
    director.update(1 / 60, [{ type: 'centreBallUp' }], sim.state, teams);
    expect(director.lowerThird?.title).toBe('CENTRE BALL-UP');
  });

  it('the siren folds into the score card that beat it and never replaces it', () => {
    const sim = new MatchSim({ ...AFL_SETTINGS, seed: 7 });
    sim.start();
    const director = new BroadcastDirector();
    const teams = { homeName: 'Melbourne', awayName: 'Collingwood' };
    const kicker = sim.state.players[0];
    sim.state.clock.secondsRemaining = 0;
    director.update(1 / 60, [
      { type: 'goal', playerId: kicker.id, team: 0 },
      { type: 'siren', text: 'score' },
    ], sim.state, teams);
    // The score is the story: the card keeps its badge and gains the context.
    expect(director.lowerThird?.badge).toBe('GOAL');
    expect(director.lowerThird?.subtitle).toContain('AFTER THE SIREN');
  });

  it('a mid-quarter score gets no siren card - the event is not news until time expires', () => {
    const sim = new MatchSim({ ...AFL_SETTINGS, seed: 8 });
    sim.start();
    const director = new BroadcastDirector();
    const teams = { homeName: 'Melbourne', awayName: 'Collingwood' };
    sim.state.clock.secondsRemaining = 300;
    director.update(1 / 60, [{ type: 'siren', text: 'score' }], sim.state, teams);
    expect(director.lowerThird).toBeNull();
  });

  it('the final siren gets its own card beside the quarter summary', () => {
    const sim = new MatchSim({ ...AFL_SETTINGS, seed: 9 });
    sim.start();
    const director = new BroadcastDirector();
    const teams = { homeName: 'Melbourne', awayName: 'Collingwood' };
    sim.state.clock.quarter = 4;
    director.update(1 / 60, [
      { type: 'quarterEnd', text: 'Q4' },
      { type: 'siren', text: 'final' },
    ], sim.state, teams);
    expect(director.quarterSummary?.title).toBe('FULL TIME');
    expect(director.lowerThird?.badge).toBe('SIREN');
    expect(director.lowerThird?.title).toBe('THE FINAL SIREN');
  });

  it('the interchange counter reads in broadcast language, home first', () => {
    expect(formatInterchange([32, 28])).toBe('IC 32 · 28');
    expect(formatInterchange([0, 0])).toBe('IC 0 · 0');
  });
});
