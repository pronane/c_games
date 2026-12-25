/**
 * Aussie Rules 3D — core types for the laws engine.
 *
 * The rules engine is pure TypeScript (no rendering, no I/O) so it can be
 * tested headlessly and reused by the renderer, the AI and the test suite.
 * Laws implemented here follow the 2026 Laws of Australian Football.
 */

export type TeamId = 0 | 1; // 0 = home (attacks +x), 1 = away (attacks -x)

export type PlayerRole =
  | 'fullback'
  | 'keyDefender'
  | 'halfBack'
  | 'midfielder'
  | 'ruck'
  | 'halfForward'
  | 'keyForward'
  | 'fullForward';

export interface PlayerStats {
  speed: number; // 0..1
  strength: number;
  kicking: number;
  marking: number;
  tackling: number;
  endurance: number;
}

export interface DisposalWindup {
  kind: 'kick' | 'handball';
  remaining: number;
  duration: number;
  aimX: number;
  aimZ: number;
  power: number;
  /** A shot at goal, aimed and sprayed as one. */
  shot?: boolean;
  /** Set when the player pressed the button: what he asked for, carried out when boot or fist meets ball. */
  asked?: { charge: number; aimZ: number; targetId: number; setShot: boolean };
}

/**
 * How long the player's own disposals take to leave him, seconds. The leg is already drawn back while
 * he holds the kick, so a long press goes sooner after he lets go.
 */
export const PLAYER_HANDBALL_WINDUP_S = 0.16;
export function playerKickWindup(charge: number): number {
  return Math.max(0.08, 0.22 - 0.14 * Math.min(1, Math.max(0, charge)));
}

export const AI_DISPOSAL_WINDUP_S = {
  kick: 0.28,
  handball: 0.22,
} as const;

/** His place in the side; see `PlayerState.slot`. */
export const slotOf = (p: { id: number; slot?: number }): number => p.slot ?? p.id % 100;

export interface PlayerState {
  id: number;
  team: TeamId;
  number: number;
  name: string;
  role: PlayerRole;
  stats: PlayerStats;
  /** Metres run since last break — used for fatigue and interchange. */
  distanceRun: number;
  stamina: number; // 0..1
  /** Where he plays: 0..17 on the field, 18 and up on the bench. Changes hands at an interchange. */
  slot?: number;
  /** 0..1 sprint build-up — ramps while sprinting, decays otherwise. */
  sprintRamp: number;
  /** Seconds until this player may legally attempt another tackle. */
  tackleCooldown: number;
  /** Held, on the ground or getting up after a tackle: he takes no part until he is on his feet. */
  down?: boolean;
  /** Tackles he has lunged into and missed, for the drawing side to show each one. */
  missedTackles?: number;
  /** Tacklers he has pushed off with a straight arm. */
  fends?: number;
  /** The last one was with his left arm. */
  fendLeft?: boolean;
  /** Leaps he has made at a ball-up or throw-in, for the drawing side to show each one. */
  leaps?: number;
  /** Active AI disposal wind-up countdown until contact/release (#692). */
  disposalWindup?: DisposalWindup | null;
  /** Position on the field (x = goal-to-goal axis, z = wing axis), metres. */
  x: number;
  z: number;
  /** Height above ground (marks, jumps), metres. */
  y: number;
  vx: number;
  vy: number;
  vz: number;
  facing: number; // radians, 0 = +x
  onBench: boolean;
}

export type BallMode =
  | 'held' // carried by a player
  | 'loose' // free flight / bouncing
  | 'heldUmpire' // umpire has it (ball-up, restarts)
  | 'dead'; // goal/behind scored, between plays

export interface BallState {
  x: number;
  y: number;
  z: number;
  vx: number;
  vy: number;
  vz: number;
  spin: number;
  /**
   * #694: the orientation the ball is drawn in, radians in [0, 2pi) - the angle
   * between the Sherrin's long axis and the vertical. The simulation owns it: the
   * shared model advances it from the distance travelled, and reads it back for the
   * oval's frontal area and for the peel when it lands on a point. Identically zero
   * while the shipped profile is a sphere, which has no long axis to turn.
   *
   * It lives on the ball state because the drawn orientation has to survive a step.
   * Starting it from zero every step - which is what the renderer did while it kept
   * its own copy - would restart the drag area and the peel every frame.
   */
  tumble: number;
  mode: BallMode;
  /** Player currently holding the ball (when mode === 'held'). */
  holderId: number | null;
  /** Set when the ball is live from a kick (for marks / out on the full). */
  kickedById: number | null;
  kickedFromX: number;
  kickedFromZ: number;
  kickDistance: number; // air distance travelled since kick (untouched)
  kickedAt: number; // match time of the kick (s)
  touched: boolean; // touched in flight (cancels mark, changes OOB call)
  bounced: boolean; // hit the ground since the kick
  lastDisposal: 'kick' | 'handball' | 'none'; // for the 2026 last-disposal law
  handballedById: number | null;
}

export type PlayPhase =
  | 'preMatch'
  | 'quarterBreak'
  | 'centreBallUp' // umpire throwing ball up at centre (2026: no bounce)
  | 'ballUp' // around-the-ground stoppage restart
  | 'throwIn' // boundary throw-in
  | 'freeKick' // player about to take a free kick / mark
  | 'kickIn' // after a behind
  | 'live' // general play
  | 'scoreCelebration'
  | 'quarterEnd'
  | 'matchEnd';

export interface FreeKick {
  team: TeamId;
  takerId: number;
  x: number;
  z: number;
  reason: FreeKickReason;
  /** Set for 50m penalties: kick is advanced 50m toward goal. */
  fiftyMetres: boolean;
  /** The "mark" spot the nearest opponent must stand at. */
  markX: number;
  markZ: number;
  /** Seconds the taker has to bring the ball back into play (8s, 2026). */
  shotClock: number;
  isMark: boolean;
  isSetShot: boolean; // kick for goal situation (inside 50)
}

export type FreeKickReason =
  | 'mark'
  | 'holdingTheBall'
  | 'runningTooFar'
  | 'highTackle'
  | 'pushInTheBack'
  | 'holdingTheMan'
  | 'throwing'
  | 'trip'
  | 'kickInDanger'
  | 'charge'
  | 'outOnTheFull'
  | 'lastDisposalOOB'
  | 'deliberateOOB'
  | 'deliberateRushedBehind'
  | 'interferenceAfterMark' // 50m
  | 'protectedArea' // stand rule breach → 50m
  | 'thirdManUp'
  | 'ruckCrossedCentre'
  | 'kickInNotCleared'
  | 'advantage';

export interface MatchScore {
  goals: number;
  behinds: number;
}

export function totalPoints(s: MatchScore): number {
  return s.goals * 6 + s.behinds;
}

export function scoreString(s: MatchScore): string {
  return `${s.goals}.${s.behinds} (${totalPoints(s)})`;
}

export interface MatchSettings {
  /** Quarter length in seconds of playing time (AFL: 20 * 60). */
  quarterSeconds: number;
  /** Number of quarters (AFL: 4). */
  quarters: number;
  /** Interchange players per team (AFL 2026: 5). */
  interchange: number;
  /** Maximum interchange rotations per team (AFL: 75). */
  rotationCap: number;
  /** Seed for deterministic sims/tests. */
  seed: number;
  /** Difficulty scales AI reaction and accuracy. */
  difficulty: 'rookie' | 'club' | 'afl';
}

export const AFL_SETTINGS: MatchSettings = {
  quarterSeconds: 20 * 60,
  quarters: 4,
  interchange: 5,
  rotationCap: 75,
  seed: 1,
  difficulty: 'afl',
};

export interface MatchClock {
  quarter: number; // 1..4
  /** Seconds remaining in the quarter of playing time. */
  secondsRemaining: number;
  /** True while the ball is live and the clock runs. */
  running: boolean;
  /** Accumulated stoppage time (displayed as "time on"). */
  timeOn: number;
  /** The siren has gone, but a kick taken or awarded before it is still to be settled (Law 16.5). */
  siren?: boolean;
}

/** Who is in it after a goal. The clock is stopped, so it has no effect on play. */
export interface Celebration {
  scorerId: number;
  mates: number[];
  beaten: number[];
  /** Seconds since the goal. */
  t: number;
}

/** Which way the teams are playing: 1 when team 0 attacks +x, -1 when it attacks -x. They change ends each quarter. */
export type Ends = 1 | -1;

export interface MatchState {
  ends: Ends;
  settings: MatchSettings;
  clock: MatchClock;
  scores: [MatchScore, MatchScore];
  ball: BallState;
  players: PlayerState[];
  phase: PlayPhase;
  freeKick: FreeKick | null;
  /** Where the next restart (ball-up / throw-in / kick-in) happens. */
  restartX: number;
  restartZ: number;
  /** Rucks nominated for the next ball-up. */
  nominatedRucks: [number | null, number | null];
  /** Interchange rotations used. */
  rotations: [number, number];
  /** Last event list drained by the UI/audio layer each frame. */
  events: MatchEvent[];
  /** Set while a goal is being celebrated. */
  celebration?: Celebration | null;
  /** Winner at match end (null = draw or in progress). */
  winner: TeamId | null;
  /** Kick-in deadline (match-clock seconds), 8s rule. */
  setShotDeadline: number;
}

/** Observation-only tactical telemetry contracts (#1007).
 * These types are not match state and are never consumed by rules or physics.
 * A missing destination or assignment must remain explicit, never inferred
 * from a player's displacement.
 */
export type TacticalTargetStatus = 'observed' | 'direction_only' | 'not_applicable' | 'missing';
export type TacticalAssignmentStatus = 'observed' | 'not_applicable' | 'unavailable' | 'missing';
export type TacticalMovementOwner =
  | 'formation' | 'chaser' | 'support' | 'marking' | 'carrier' | 'restart'
  | 'shared_ai' | 'human' | 'other_ai';
export type TacticalPhysicsOwner =
  | 'contact' | 'restart_placement' | 'discipline' | 'boundary_clamp' | 'other_physics';

export interface TacticalPoint { x: number; z: number }
export interface TacticalIntentVector { moveX: number; moveZ: number }
export interface TacticalDecisionObservation {
  intent: string;
  reason: string;
  owner: TacticalMovementOwner;
  targetStatus: TacticalTargetStatus;
  target?: TacticalPoint;
  aim?: TacticalPoint;
  targetPlayerId?: number;
  assignmentStatus: TacticalAssignmentStatus;
}
export type TacticalDecisionObserver = (
  playerId: number,
  command: TacticalIntentVector,
  observation: TacticalDecisionObservation,
) => void;
export type TacticalPhysicsObserver = (
  playerId: number,
  owner: TacticalPhysicsOwner,
  reason: string,
) => void;

export type MatchEventType =
  | 'goal'
  | 'behind'
  | 'mark'
  | 'freeKick'
  | 'fiftyMetres'
  | 'ballUp'
  | 'throwIn'
  | 'kickIn'
  | 'centreBallUp'
  | 'quarterEnd'
  | 'matchEnd'
  | 'siren'
  | 'hold'
  | 'tackle'
  | 'smother'
  | 'touch'
  | 'playOn'
  | 'outOnTheFull'
  | 'lastDisposal'
  | 'stat';

export interface MatchEvent {
  type: MatchEventType;
  team?: TeamId;
  playerId?: number;
  x?: number;
  z?: number;
  text?: string;
  points?: number;
}

/** Field geometry constants (metres). MCG-scale oval. */
export const FIELD = {
  /** Superellipse exponent for the boundary shape. */
  shapeN: 2.4,
  /** Boundary semi-axes: x = goal-to-goal, z = wing to wing. */
  boundaryA: 85.5,
  boundaryB: 73.0,
  /** Goal line distance from centre along x. The behind posts stand on the boundary line, as at a real ground. */
  goalLineX: 85.0,
  /** Half-distance between the goal posts (6.4 m apart). */
  goalPostHalf: 3.2,
  /** Behind posts sit 6.4 m outside the goal posts. */
  behindPostHalf: 9.6,
  /** Goal post and behind post heights (metres). */
  goalPostHeight: 9.6,
  behindPostHeight: 6.0,
  /** Padded post radius and collision tolerance (metres). */
  postRadius: 0.16,
  postCollisionHalfWidth: 0.45,
  /** Maximum vertical spoil reach on the goal line (metres). */
  spoilReachHeight: 2.85,
  /** Goal square depth (9 m) and half width (= goal post half). */
  goalSquareDepth: 9.0,
  /** 50 metre arc radius (from the centre of the goal line). */
  arcRadius: 50.0,
  /** Centre square is 50 m x 50 m. */
  centreSquareHalf: 25.0,
  /** Centre circle radius (ruck line at centre ball-ups). */
  centreCircleRadius: 10.0,
  /** Kick must travel at least this far untouched to be a mark. */
  markMinDistance: 15.0,
  /** Run-with-ball distance before a bounce/touch-down is required. */
  runBounceMetres: 15.0,
  /** Protected area around the mark (2026 stand rule: 5 m). */
  protectedAreaMetres: 5.0,
  /** Seconds allowed to bring the ball back into play (mark/free/kick-in). */
  restartSeconds: 8.0,
  /** Seconds allowed for a set shot at goal. */
  setShotSeconds: 30.0,
};
