/**
 * Spectator context line + oval map geometry for the AI-vs-AI demo (#1032/#1033).
 *
 * Pure presentation helpers: they read a MatchState snapshot and drained
 * MatchEvents and return strings/coordinates. They never import the sim,
 * never mutate state, and hold no hidden position cache. The line state below
 * stores only presentation strings/timers (never sim data), so feeding it
 * per-tick with a fixed dt is deterministic across capture fps.
 */
import { FIELD, type MatchEvent, type MatchState, type TeamId } from '../rules/types';

/**
 * Fixed oval-map transform: sim (x,z) metres -> canvas px.
 * Camera-independent: goal-to-goal axis x maps left->right across the box,
 * wing axis z maps top->bottom. (0,0) is always the box centre.
 */
export function ovalMapPoint(
  x: number,
  z: number,
  w: number,
  h: number,
  margin = 10,
): { px: number; py: number } {
  return {
    px: w / 2 + (x / FIELD.boundaryA) * (w / 2 - margin),
    py: h / 2 + (z / FIELD.boundaryB) * (h / 2 - margin),
  };
}

/** True when (x,z) lies inside (or on) the superellipse boundary. */
export function insideOval(x: number, z: number): boolean {
  const n = FIELD.shapeN;
  return Math.pow(Math.abs(x) / FIELD.boundaryA, n) + Math.pow(Math.abs(z) / FIELD.boundaryB, n) <= 1;
}

export interface SpectatorLineState {
  homeShort: string;
  awayShort: string;
  text: string;
  ttl: number;
}

function shortName(name: string): string {
  const first = (name.trim().split(/\s+/)[0] ?? name).toUpperCase();
  return first.slice(0, 10);
}

export function createSpectatorLineState(homeName: string, awayName: string): SpectatorLineState {
  return { homeShort: shortName(homeName), awayShort: shortName(awayName), text: '', ttl: 0 };
}

/**
 * Priority 1+2 of the single spectator line: period and restart phases.
 * Returns '' during open play and scoreCelebration (recent-event lines own
 * those moments). A free kick always reads "Free kick" here — a mark is
 * reported from the drained 'mark' event, never by mislabelling this phase.
 */
export function spectatorPhaseLabel(state: MatchState): string {
  switch (state.phase) {
    case 'quarterBreak': return 'Quarter break';
    case 'quarterEnd': return 'Quarter time';
    case 'matchEnd': return 'Full-time';
    case 'centreBallUp': return 'Centre bounce';
    case 'ballUp': return 'Ball-up';
    case 'throwIn': return 'Boundary throw-in';
    case 'kickIn': return 'Kick-in';
    case 'freeKick': return 'Free kick';
    default: return '';
  }
}

function eventLine(s: SpectatorLineState, ev: MatchEvent): { text: string; ttl: number } | null {
  const teamName = (team: TeamId | undefined): string =>
    team === 0 ? s.homeShort : team === 1 ? s.awayShort : '';
  switch (ev.type) {
    case 'goal': {
      const n = teamName(ev.team);
      return { text: n ? `Goal — ${n}` : 'Goal', ttl: 2.5 };
    }
    case 'behind': {
      const n = teamName(ev.team);
      return { text: n ? `Behind — ${n}` : 'Behind', ttl: 2.5 };
    }
    case 'mark': return { text: 'Mark', ttl: 2 };
    case 'freeKick': return { text: 'Free kick', ttl: 2 };
    case 'fiftyMetres': return { text: '50m penalty', ttl: 2 };
    default: return null; // tackle/stat/etc. never spam the spectator line
  }
}

/**
 * Advance the deduped single context line by one tick/frame.
 * `events` are this tick's drained MatchEvents (possibly empty); `dt` is the
 * same fixed step the sim just took (bridge) or the frame dt (live demo).
 * Returns the one string the HUD may draw ('' = draw nothing).
 */
export function stepSpectatorLine(
  s: SpectatorLineState,
  state: MatchState,
  events: readonly MatchEvent[],
  dt: number,
): string {
  s.ttl = Math.max(0, s.ttl - Math.max(0, dt));
  for (const ev of events) {
    const line = eventLine(s, ev);
    if (line) { s.text = line.text; s.ttl = line.ttl; }
  }
  const phase = spectatorPhaseLabel(state);
  if (phase) return phase;
  return s.ttl > 0 ? s.text : '';
}
