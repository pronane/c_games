/**
 * Practice: one skill at a time on an empty ground, with only the men the drill needs. It runs the real
 * match simulation, so what works here works in a match. No three.js, so it can be tested on its own.
 */
import type { GameAction } from '../input/mappings';
import { attackGoalX } from '../rules/field';
import { makeFreeKick } from '../rules/laws';
import type { MatchEvent, PlayerState } from '../rules/types';
import { launchKick } from '../sim/ball';
import { kickPowerFor } from '../sim/ai';
import type { MatchSim } from '../sim/match';

type Verdict = 'done' | 'again' | null;
type Key = (action: GameAction) => string;

interface Drill {
  id: string;
  title: string;
  ask(key: Key): string;
  /** Puts the men and the ball in place. Returns the player who is you. */
  setup(sim: MatchSim, d: Practice): PlayerState;
  check(sim: MatchSim, events: readonly MatchEvent[], d: Practice): Verdict;
}

/** After this long without managing it, the drill is set up again. */
const TRY_S = 25;
const PAUSE_S = 1.4;

const mate = (sim: MatchSim, k: number) => sim.state.players[k];
const rival = (sim: MatchSim, k: number) => sim.state.players.filter((p) => p.team === 1)[k];
const has = (events: readonly MatchEvent[], type: string, id?: number, text?: string) =>
  events.some((e) => e.type === type && (id === undefined || e.playerId === id) && (text === undefined || e.text === text));

function holding(sim: MatchSim, p: PlayerState): boolean {
  return sim.state.ball.mode === 'held' && sim.state.ball.holderId === p.id;
}

export const DRILLS: readonly Drill[] = [
  {
    id: 'run', title: 'RUN AND BOUNCE',
    ask: (key) => `Run 30 m with the ball: ${key('moveUp')} ${key('moveLeft')} ${key('moveDown')} ${key('moveRight')}, ${key('sprint')} to sprint. It must be bounced every 15 m: he does it himself, or press ${key('bounce')}`,
    setup(sim, d) {
      const you = d.place(mate(sim, 11), -20, 0, 0);
      sim.engine.giveBallTo(you.id);
      return you;
    },
    check: (sim, _events, d) => {
      const you = d.you;
      if (!holding(sim, you)) return 'again';
      return Math.hypot(you.x - d.from.x, you.z - d.from.z) > 30 ? 'done' : null;
    },
  },
  {
    id: 'handball', title: 'HANDBALL',
    ask: (key) => `Face your team-mate, the one with the ring, and press ${key('handball')}`,
    setup(sim, d) {
      const you = d.place(mate(sim, 11), 0, 0, 0);
      d.place(mate(sim, 8), 9, 3, Math.PI);
      sim.engine.giveBallTo(you.id);
      return you;
    },
    check: (sim, _events, d) => {
      if (d.did('handball') && holding(sim, mate(sim, 8))) return 'done';
      return d.did('kick') ? 'again' : null;
    },
  },
  {
    id: 'kick', title: 'KICK TO A MATE',
    ask: (key) => `Point at the man 28 m away and hold ${key('kick')}, then let go. Caught on the full from 15 m or more, it is a mark`,
    setup(sim, d) {
      const you = d.place(mate(sim, 11), -10, -8, 0);
      d.place(mate(sim, 13), 18, -4, Math.PI);
      sim.engine.giveBallTo(you.id);
      return you;
    },
    check: (sim, events, d) => {
      const him = mate(sim, 13);
      if (d.did('kick') && (has(events, 'mark', him.id) || holding(sim, him))) return 'done';
      return d.did('handball') ? 'again' : null;
    },
  },
  {
    id: 'mark', title: 'TAKE A MARK',
    ask: () => 'A kick is coming your way. Get under it and he goes up for it; let go of the stick and he runs to the spot himself',
    setup(sim, d) {
      const you = d.place(mate(sim, 11), 12, 4, Math.PI);
      const kicker = d.place(mate(sim, 5), -20, 0, 0);
      sim.engine.giveBallTo(kicker.id);
      sim.engine.onKick(kicker.id);
      const dx = 9 - kicker.x;
      const dz = 1 - kicker.z;
      const far = Math.hypot(dx, dz);
      launchKick(sim.state.ball, kicker.x, 1.15, kicker.z, dx / far, dz / far, kickPowerFor(far), 1, () => 0.5);
      return you;
    },
    check: (sim, events, d) => {
      if (has(events, 'mark', d.you.id)) return 'done';
      return sim.state.ball.mode === 'held' || sim.state.ball.bounced ? 'again' : null;
    },
  },
  {
    id: 'tackle', title: 'TACKLE',
    ask: (key) => `Run him down and press ${key('tackle')} when you are within 2 m`,
    setup(sim, d) {
      const you = d.place(mate(sim, 11), -9, 5, 0);
      const him = d.place(rival(sim, 11), 0, 0, 0);
      sim.engine.giveBallTo(him.id);
      return you;
    },
    check: (sim, events, d) => {
      if (has(events, 'tackle', d.you.id)) return 'done';
      rival(sim, 11).disposalWindup = null; // he only runs: there is nobody for him to kick to
      return sim.state.ball.mode === 'loose' ? 'again' : null;
    },
  },
  {
    id: 'ruck', title: 'WIN THE TAP',
    ask: (key) => `The umpire throws it up. Press ${key('tackle')} just as the ball starts to come down, and point where you want it tapped`,
    setup(sim, d) {
      const you = d.place(mate(sim, 10), -2.6, 0, 0);
      d.place(rival(sim, 10), 2.6, 0, Math.PI);
      d.place(mate(sim, 8), 0, 9, -Math.PI / 2);
      sim.engine.startBallUp(0, 0);
      return you;
    },
    check: (sim, events, d) => {
      if (has(events, 'stat', d.you.id, 'hitout')) return d.pressed('tackle') ? 'done' : 'again';
      return sim.state.phase === 'live' && !sim.ruck.on ? 'again' : null;
    },
  },
  {
    id: 'setShot', title: 'SET SHOT',
    ask: (key) => `Kick a goal: he walks back, hold ${key('kick')} to run him in, ${key('aimLeft')} and ${key('aimRight')} to aim, let go to kick`,
    setup(sim, d) {
      const you = d.place(mate(sim, 16), 40, 6, 0);
      sim.engine.awardFreeKick(makeFreeKick(0, you.id, attackGoalX(0, sim.state.ends) - 28, 5, 'mark', { isMark: true }));
      return you;
    },
    check: (sim, events, d) => {
      if (has(events, 'goal')) return 'done';
      if (sim.state.phase === 'scoreCelebration' || (d.did('kick') && sim.state.ball.mode === 'held')) return 'again';
      return sim.state.phase !== 'freeKick' && !d.did('kick') ? 'again' : null;
    },
  },
];

export class Practice {
  index = 0;
  you!: PlayerState;
  from = { x: 0, z: 0 };
  /** Shown big when a drill is managed or missed; read once. */
  news: string | null = null;
  finished = false;
  private t = 0;
  private pause = 0;
  private next: Verdict = null;
  private done = new Set<string>();
  private keys = new Set<string>();

  constructor(readonly sim: MatchSim) {
    this.begin();
  }

  get drill(): Drill { return DRILLS[this.index]; }

  text(key: Key): string {
    return this.finished ? 'That is all of it. Pause and quit for a match, or keep kicking' : `${this.index + 1} / ${DRILLS.length}  ${this.drill.title} — ${this.drill.ask(key)}`;
  }

  /** You have kicked or handballed since the drill was set up. */
  did(what: 'kick' | 'handball'): boolean { return this.done.has(what); }
  pressed(what: 'tackle'): boolean { return this.keys.has(what); }

  /** Bring a man on for this drill. */
  place(p: PlayerState, x: number, z: number, facing: number): PlayerState {
    Object.assign(p, { x, z, y: 0, vx: 0, vz: 0, facing, onBench: false, down: false, tackleCooldown: 0, disposalWindup: null, stamina: 1 });
    return p;
  }

  private begin(): void {
    const s = this.sim.state;
    for (const p of s.players) Object.assign(p, { onBench: true, down: false, disposalWindup: null });
    s.phase = 'live';
    s.freeKick = null;
    s.celebration = null;
    Object.assign(s.ball, { mode: 'dead', holderId: null, vx: 0, vy: 0, vz: 0, bounced: false, touched: false, kickedById: null, lastDisposal: 'none' });
    this.t = 0;
    this.done.clear();
    this.keys.clear();
    this.you = this.drill.setup(this.sim, this);
    this.from = { x: this.you.x, z: this.you.z };
    this.sim.pickControlled(true);
  }

  /** After each tick of the match, with its events and whether tackle was pressed in it. */
  step(events: readonly MatchEvent[], tackle: boolean, dt: number): void {
    const clock = this.sim.state.clock;
    clock.secondsRemaining = this.sim.state.settings.quarterSeconds; // no siren in practice
    if (tackle) this.keys.add('tackle');
    for (const e of events) {
      if (e.type === 'stat' && e.playerId === this.you.id && (e.text === 'kick' || e.text === 'handball')) this.done.add(e.text);
    }
    if (this.pause > 0) {
      this.pause -= dt;
      if (this.pause > 0) return;
      if (this.next === 'done') {
        if (this.index === DRILLS.length - 1) this.finished = true;
        else this.index++;
      }
      this.next = null;
      this.begin();
      return;
    }
    this.t += dt;
    const verdict = this.drill.check(this.sim, events, this) ?? (this.t > TRY_S ? 'again' : null);
    if (!verdict) return;
    this.next = verdict;
    this.pause = verdict === 'done' && this.drill.id === 'setShot' ? 3 : PAUSE_S;
    this.news = verdict === 'done' ? 'WELL DONE' : 'TRY AGAIN';
  }
}
