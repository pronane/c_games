/**
 * Deterministic, headless #1007 telemetry adapter for Aussie Rules.
 *
 * The observer is attached to the authoritative MatchSim/aiIntentFor path.
 * This module never reruns a planner, consumes a second RNG stream, or infers
 * intent from displacement. It is imported by the standalone Vite SSR CLI and
 * by the contract tests; normal rendering does not import it.
 */
import { AFL_SETTINGS } from '../rules/types';
import type {
  MatchSettings,
  MatchState,
  PlayerState,
  TacticalDecisionObservation,
  TacticalIntentVector,
  TacticalPhysicsOwner,
} from '../rules/types';
import { captureIntent, isPressureFixture, pressureIntent, setupPressureFixture } from './captureScenario';
import { hashMatchState } from './fixedStep';
import { emptyHumanIntent, MatchSim } from './match';
import type { HumanIntent } from './match';

export interface SupportGeometryConfig {
  min_range_m: number;
  max_range_m: number;
  min_lane_clearance_m: number;
  min_receiver_space_m: number;
}

export interface AussieTelemetryOptions {
  seed: number;
  ticks: number;
  sampleEvery: number;
  scenario: string;
  commit: string;
  configuration: Record<string, unknown>;
  artifactHashes: Record<string, string>;
  toolHashes: Record<string, string>;
  support: SupportGeometryConfig;
}

interface CapturedDecision {
  command: TacticalIntentVector;
  observation: TacticalDecisionObservation;
}

interface CapturedTick {
  tick: number;
  decisions: Map<number, CapturedDecision[]>;
  physics: Map<number, { owner: TacticalPhysicsOwner; reason: string; tick: number }[]>;
}

interface OwnershipAudit {
  schema: 'arena-tactical-ownership-audit-v1';
  coverage: 'all_simulation_ticks';
  ticks_evaluated: number;
  evaluated_player_ticks: number;
  missing_owner_samples: number;
  multiple_owner_samples: number;
  multiple_decision_samples: number;
  decision_multiplicity_status: 'measured';
  violations: { tick: number; player_id: string; kind: string; owners: string[] }[];
  violation_examples_truncated: boolean;
}

interface ExecutedTrace {
  header: Record<string, unknown>;
  frames: Record<string, unknown>[];
  hashes: number[];
  finalState: string;
}

const TICK_HZ = 60;
const DT = 1 / TICK_HZ;

function finite(value: number, label: string): number {
  if (!Number.isFinite(value)) throw new Error(`non-finite telemetry value: ${label}`);
  return value;
}

function point(x: number, z: number, label: string): { x: number; z: number } {
  return { x: finite(x, `${label}.x`), z: finite(z, `${label}.z`) };
}

function distance(ax: number, az: number, bx: number, bz: number): number {
  return Math.hypot(ax - bx, az - bz);
}

function segmentDistance(
  px: number, pz: number, ax: number, az: number, bx: number, bz: number,
): number {
  const dx = bx - ax;
  const dz = bz - az;
  const length2 = dx * dx + dz * dz;
  if (length2 <= 1e-12) return distance(px, pz, ax, az);
  const t = Math.max(0, Math.min(1, ((px - ax) * dx + (pz - az) * dz) / length2));
  return distance(px, pz, ax + t * dx, az + t * dz);
}

function settingsFor(scenario: string, seed: number): MatchSettings {
  const known = ['open-play', 'human-open-play', 'short-match', 'centre-ball-up'].includes(scenario);
  if (!known && !isPressureFixture(scenario)) throw new Error(`unknown Aussie telemetry scenario: ${scenario}`);
  return {
    ...AFL_SETTINGS,
    seed,
    // The open-play preset mirrors tests/teamSpacing.spec.ts (60 seconds at
    // 60 Hz). Short-match is a separate rules/clock fixture, not spacing evidence.
    quarterSeconds: scenario === 'short-match' ? 5 : scenario === 'open-play' ? 180 : AFL_SETTINGS.quarterSeconds,
    quarters: scenario === 'short-match' ? 1 : AFL_SETTINGS.quarters,
    difficulty: 'afl',
  };
}

function inputFor(sim: MatchSim, scenario: string, tick: number): HumanIntent {
  if (isPressureFixture(scenario)) return pressureIntent(scenario, tick);
  if (scenario === 'human-open-play') return captureIntent(tick);
  // Exact input sequence used by the calibrated CPU spacing test. Attract mode
  // has no controlled player, so these inputs do not create a second AI stream.
  if (scenario === 'open-play') return tick % 2 === 0 ? emptyHumanIntent() : captureIntent(tick);
  void sim;
  return emptyHumanIntent();
}

function makeHeader(options: AussieTelemetryOptions, settings: MatchSettings, sim: MatchSim): Record<string, unknown> {
  const cpuVsCpu = sim.attract;
  return {
    schema: 'arena-match-telemetry-v1',
    sport: 'aussie',
    scenario: options.scenario,
    ruleset: 'AFL_2026',
    seed: options.seed,
    ticks: options.ticks,
    tick_hz: TICK_HZ,
    sample_hz: TICK_HZ / options.sampleEvery,
    expected_active_players: 36,
    expected_roster_players: 46,
    velocity_source: 'authoritative_simulation_velocity',
    intent_source: 'authoritative_decision_observer',
    geometry_source: 'recorded_positions',
    source_commit: options.commit,
    configuration: {
      ...options.configuration,
      cpu_vs_cpu: cpuVsCpu,
      attract: sim.attract,
      difficulty: sim.difficulty,
      human_team: cpuVsCpu ? null : sim.humanTeam,
      fixed_dt_seconds: DT,
      sample_every_ticks: options.sampleEvery,
      scenario_preset: options.scenario,
      input_script: options.scenario === 'open-play' ? 'teamSpacing-v1-alternating-empty-captureIntent'
        : options.scenario === 'human-open-play' ? 'captureIntent-v1'
          : isPressureFixture(options.scenario) ? `pressureIntent-v1:${options.scenario}` : 'zero-v1',
      calibration_source: options.scenario === 'open-play'
        ? 'tests/teamSpacing.spec.ts: 3600 ticks, 60 Hz, live samples every 30 ticks, seeds 11/42/123/0x5eed5eed'
        : null,
      match_settings: settings,
      pressure_fixture: isPressureFixture(options.scenario) ? 'src/sim/captureScenario.ts' : null,
    },
    artifact_hashes: options.artifactHashes,
    tool_hashes: options.toolHashes,
  };
}

function emptyOwnershipAudit(): OwnershipAudit {
  return {
    schema: 'arena-tactical-ownership-audit-v1', coverage: 'all_simulation_ticks',
    ticks_evaluated: 0, evaluated_player_ticks: 0, missing_owner_samples: 0,
    multiple_owner_samples: 0, multiple_decision_samples: 0,
    decision_multiplicity_status: 'measured', violations: [],
    violation_examples_truncated: false,
  };
}

function auditOwnershipTick(
  audit: OwnershipAudit, state: MatchState, captured: CapturedTick, tick: number,
): void {
  audit.ticks_evaluated += 1;
  for (const player of state.players) {
    if (player.onBench) continue;
    audit.evaluated_player_ticks += 1;
    const decisions = captured.decisions.get(player.id) ?? [];
    const owners = [...new Set(decisions.map((item) => item.observation.owner))];
    const kinds: string[] = [];
    if (decisions.length === 0 || owners.length === 0) kinds.push('missing_owner');
    if (owners.length > 1) kinds.push('multiple_owners');
    if (decisions.length > 1) kinds.push('multiple_decisions');
    for (const kind of kinds) {
      if (kind === 'missing_owner') audit.missing_owner_samples += 1;
      else if (kind === 'multiple_owners') audit.multiple_owner_samples += 1;
      else audit.multiple_decision_samples += 1;
      if (audit.violations.length < 50) {
        audit.violations.push({ tick, player_id: String(player.id), kind, owners });
      }
    }
  }
  audit.violation_examples_truncated =
    audit.missing_owner_samples + audit.multiple_owner_samples + audit.multiple_decision_samples >
    audit.violations.length;
}

function execute(options: AussieTelemetryOptions, capture: boolean): ExecutedTrace {
  if (!Number.isInteger(options.seed) || options.seed < 0 || options.seed > 0xffffffff) {
    throw new Error('seed must be an unsigned 32-bit integer');
  }
  if (!Number.isInteger(options.ticks) || options.ticks <= 0 ||
      !Number.isInteger(options.sampleEvery) || options.sampleEvery <= 0 ||
      options.sampleEvery > options.ticks) {
    throw new Error('ticks/sampleEvery must be positive integers and sampleEvery <= ticks');
  }
  const settings = settingsFor(options.scenario, options.seed);
  const sim = new MatchSim(settings, 'afl', 0);
  sim.attract = options.scenario !== 'human-open-play' && !isPressureFixture(options.scenario);
  let current: CapturedTick = { tick: 0, decisions: new Map(), physics: new Map() };
  const ownershipAudit = emptyOwnershipAudit();
  if (capture) {
    sim.decisionObserver = (playerId, command, observation) => {
      const decisions = current.decisions.get(playerId) ?? [];
      decisions.push({ command: { moveX: command.moveX, moveZ: command.moveZ }, observation });
      current.decisions.set(playerId, decisions);
    };
    sim.physicsObserver = (playerId, owner, reason) => {
      const owners = current.physics.get(playerId) ?? [];
      if (!owners.some((item) => item.owner === owner && item.reason === reason && item.tick === current.tick)) {
        owners.push({ owner, reason, tick: current.tick });
      }
      current.physics.set(playerId, owners);
    };
  }
  sim.start();
  if (isPressureFixture(options.scenario)) setupPressureFixture(sim, options.scenario);
  const header = makeHeader(options, settings, sim);
  const frames: Record<string, unknown>[] = [];
  const hashes = [hashMatchState(sim.state)];
  let previousPhase = 'initial';
  let previousPossession: string | null = null;

  for (let tick = 1; tick <= options.ticks; tick++) {
    // Preserve authoritative sim.start() placement observations (tick 0) in
    // the first sample, then isolate each subsequent simulation tick.
    if (tick === 1) current.tick = tick;
    else current = { tick, decisions: new Map(), physics: new Map() };
    const events = sim.update(DT, inputFor(sim, options.scenario, tick - 1));
    hashes.push(hashMatchState(sim.state));
    if (capture) auditOwnershipTick(ownershipAudit, sim.state, current, tick);
    if ((tick - 1) % options.sampleEvery !== 0) continue;
    if (!capture) continue;
    const state = sim.state;
    const ball = state.ball;
    for (const value of [ball.x, ball.y, ball.z, ball.vx, ball.vy, ball.vz]) {
      finite(value, `tick ${tick} ball`);
    }
    const possessionPlayer = ball.mode === 'held' && ball.holderId !== null
      ? state.players.find((p) => p.id === ball.holderId && !p.onBench) ?? null
      : null;
    const possessionId = possessionPlayer ? String(possessionPlayer.id) : null;
    const possessionTeam = possessionPlayer ? possessionPlayer.team : null;
    const phaseChanged = state.phase !== previousPhase;
    const possessionChanged = possessionId !== previousPossession;
    const transitions = [
      ...(phaseChanged ? ['phase'] : []),
      ...(possessionChanged ? ['possession'] : []),
    ];
    const players = state.players.map((player) => writePlayer(
      player, state.players, possessionPlayer?.id ?? null, tick, current, options.support,
    ));
    frames.push({
      type: 'sample',
      tick,
      time_seconds: tick * DT,
      phase: state.phase,
      transition_phase: transitions.length === 0 ? 'steady'
        : transitions.length === 1 ? `${transitions[0]}_change` : 'phase_and_possession_change',
      transition_types: transitions,
      previous_phase: previousPhase,
      previous_possession_player: previousPossession,
      event: events.length ? events.map((event) => event.type).join(',') : 'none',
      events,
      ball: {
        x: ball.x, y: ball.y, z: ball.z,
        vx: ball.vx, vy: ball.vy, vz: ball.vz,
        mode: ball.mode,
        possession_team: possessionTeam,
        possession_player: possessionId,
        in_flight: ball.mode === 'loose',
      },
      players,
    });
    previousPhase = state.phase;
    previousPossession = possessionId;
  }
  if (capture) header.ownership_audit = ownershipAudit;
  return { header, frames, hashes, finalState: JSON.stringify(sim.state) };
}

function writePlayer(
  player: PlayerState,
  roster: PlayerState[],
  carrierId: number | null,
  tick: number,
  captured: CapturedTick,
  support: SupportGeometryConfig,
): Record<string, unknown> {
  const id = String(player.id);
  const active = !player.onBench;
  for (const value of [player.x, player.z, player.vx, player.vz]) finite(value, `tick ${tick} player ${id}`);
  const decisions = captured.decisions.get(player.id) ?? [];
  const physics = captured.physics.get(player.id) ?? [];
  // Keep the latest sampled observation for the player fields, while the
  // all-tick audit and full owner array retain missing/multiple evidence.
  const decision: CapturedDecision | null = active && decisions.length
    ? decisions[decisions.length - 1] : null;
  const movementOwners = active
    ? [...new Set(decisions.map((item) => item.observation.owner))] : [];
  const observation: TacticalDecisionObservation = decision?.observation ?? {
    intent: active ? 'missing' : 'off_field',
    reason: active ? 'no authoritative decision recorded' : 'authoritative bench/inactive roster state',
    owner: 'restart',
    targetStatus: active ? 'missing' : 'not_applicable',
    assignmentStatus: active ? 'missing' : 'not_applicable',
  };
  const targetPlayer = observation.targetPlayerId === undefined ? null
    : roster.find((p) => p.id === observation.targetPlayerId) ?? null;
  if (observation.targetPlayerId !== undefined && !targetPlayer) {
    throw new Error(`tick ${tick} player ${id}: assigned player ${observation.targetPlayerId} is absent`);
  }
  if (observation.targetStatus === 'observed' && !observation.target) {
    throw new Error(`tick ${tick} player ${id}: observed target is absent`);
  }
  if (observation.targetStatus === 'direction_only' && !observation.aim) {
    throw new Error(`tick ${tick} player ${id}: direction-only aim is absent`);
  }
  const opponents = roster.filter((p) => !p.onBench && p.team !== player.team);
  let nearest: PlayerState | null = null;
  let nearestDistance = Infinity;
  for (const opponent of opponents) {
    const d = distance(player.x, player.z, opponent.x, opponent.z);
    if (d < nearestDistance || (d === nearestDistance && nearest && opponent.id < nearest.id)) {
      nearest = opponent;
      nearestDistance = d;
    }
  }
  const isCarrier = active && carrierId === player.id;
  const supportOptions = isCarrier ? roster.filter((mate) =>
    !mate.onBench && mate.team === player.team && mate.id !== player.id,
  ).map((mate) => {
    const d = distance(player.x, player.z, mate.x, mate.z);
    const lane = opponents.length ? Math.min(...opponents.map((opponent) => segmentDistance(
      opponent.x, opponent.z, player.x, player.z, mate.x, mate.z,
    ))) : null;
    const space = opponents.length ? Math.min(...opponents.map((opponent) =>
      distance(opponent.x, opponent.z, mate.x, mate.z))) : null;
    return {
      team: mate.team,
      id: String(mate.id),
      distance_m: d,
        lane_clearance_m: lane,
        receiver_space_m: space,
        unopposed: opponents.length === 0,
        useful: lane !== null && space !== null && d >= support.min_range_m && d <= support.max_range_m &&
        lane >= support.min_lane_clearance_m && space >= support.min_receiver_space_m,
    };
  }) : [];
  return {
    id,
    team: player.team,
    number: player.number,
    role: player.role,
    active,
    x: player.x,
    z: player.z,
    vx: player.vx,
    vz: player.vz,
    velocity_source: 'authoritative_simulation_velocity',
    has_possession: isCarrier,
    intent: observation.intent,
    reason: observation.reason,
    decision_tick: decision || !active ? tick : 0,
    decision_age_ticks: decision || !active ? 0 : tick,
    target_status: observation.targetStatus,
    target: observation.targetStatus === 'observed' && observation.target
      ? point(observation.target.x, observation.target.z, `tick ${tick} player ${id} target`) : null,
    aim: observation.targetStatus === 'direction_only' && observation.aim
      ? point(observation.aim.x, observation.aim.z, `tick ${tick} player ${id} aim`) : null,
    assignment_status: observation.assignmentStatus,
    target_player: targetPlayer && observation.assignmentStatus === 'observed'
      ? { team: targetPlayer.team, id: String(targetPlayer.id) } : null,
    movement_owners: movementOwners,
    decision_count: decisions.length,
    physics_owners: [...new Set(physics.map((item) => item.owner))],
    physics_observations: physics.map((item) => ({
      owner: item.owner, reason: item.reason, tick: item.tick,
    })),
    movement_command: decision ? point(
      decision.command.moveX, decision.command.moveZ, `tick ${tick} player ${id} command`,
    ) : null,
    nearest_opponent: nearest ? {
      team: nearest.team,
      id: String(nearest.id),
      distance_m: finite(nearestDistance, `tick ${tick} player ${id} nearest`),
    } : null,
    pressure: {
      nearest_opponent_m: nearest ? nearestDistance : null,
      opponents_within_5m: opponents.filter((p) => distance(player.x, player.z, p.x, p.z) <= 5).length,
      opponents_within_10m: opponents.filter((p) => distance(player.x, player.z, p.x, p.z) <= 10).length,
    },
    support_options_status: isCarrier ? 'observed' : 'not_applicable',
    support_options: supportOptions,
  };
}

export interface AussieTelemetryResult {
  text: string;
  repeatability: Record<string, unknown>;
  final_state_sha256_input: string;
}

/** Run twice with capture and once without; any divergence fails closed. */
export function runAussieTelemetry(options: AussieTelemetryOptions): AussieTelemetryResult {
  const first = execute(options, true);
  const second = execute(options, true);
  const uncaptured = execute(options, false);
  const firstPayload = JSON.stringify({ header: first.header, frames: first.frames });
  const secondPayload = JSON.stringify({ header: second.header, frames: second.frames });
  const repeatable = firstPayload === secondPayload;
  const hashesEqual = JSON.stringify(first.hashes) === JSON.stringify(uncaptured.hashes) &&
    JSON.stringify(second.hashes) === JSON.stringify(uncaptured.hashes);
  const finalStateEqual = first.finalState === uncaptured.finalState && second.finalState === uncaptured.finalState;
  if (!repeatable || !hashesEqual || !finalStateEqual) {
    throw new Error(`telemetry observation changed or repeated simulation state: repeatable=${repeatable} hashesEqual=${hashesEqual} finalStateEqual=${finalStateEqual}`);
  }
  const repeatability = {
    captured_runs: 2,
    uncaptured_runs: 1,
    captured_traces_identical: repeatable,
    per_tick_state_hashes_equal_to_uncaptured: hashesEqual,
    final_state_exactly_equal_to_uncaptured: finalStateEqual,
    state_hash: 'FNV-1a over authoritative MatchState JSON (hashMatchState)',
    compared_hash_count: first.hashes.length,
  };
  const header = { ...first.header, repeatability };
  const lines = [JSON.stringify(header), ...first.frames.map((frame) => JSON.stringify(frame))];
  return {
    text: `${lines.join('\n')}\n`,
    repeatability,
    final_state_sha256_input: first.finalState,
  };
}
