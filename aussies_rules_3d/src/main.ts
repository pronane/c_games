import { createStadiumCutaway } from './render/stadiumCutaway';
import { resizeViewport } from './render/viewport';
import { createCanopyCapture } from './render/canopyCapture';
import { isAerialFixture, setupAerialFixture, aerialObservation } from './sim/aerialFixture';
import { summarizeTiming, TIMING_FRAMES, TIMING_WARMUP, type TimingSample } from './render/liveTiming';
import { captureVisibilityLine } from './render/captureVisibility';
import { MotionProbe } from './render/motionProbe';
import { MODEL_FORWARD } from './sim/locomotion';
import { BallReadability } from './render/ballReadability';
import { BallTrace } from './render/ballTrace';
import { ballCloseupPose } from './render/ballCloseup';
import BALL_RENDER from './render/ballRender.json';
import { ReleaseVisual } from './render/releaseVisual';
import { gameSpeed } from './sim/gameSpeed';
import { WatchedMatch } from './render/watchedMatch';
import { Officials } from './render/officials';
import {
  captureIntent, isPressureFixture, setupPressureFixture, pressureIntent,
  isBallFixture, setupBallPeelFixture,
} from './sim/captureScenario';
import { BALL_PROFILES, setBallParams } from './sim/ball';
/**
 * Aussie Rules 3D — entry point and game loop.
 *
 * Fixed-timestep simulation (60 Hz, shared/sports_core/FIXED_STEP.md),
 * variable-rate rendering, broadcast camera, synthesized audio, HUD and
 * menus — playable with keyboard, gamepad or touch on any device.
 */
import * as THREE from 'three';
import { GLTFLoader } from 'three/addons/loaders/GLTFLoader.js';
import { loadMotionAssets, type MotionAssets } from './render/motionBinding';
import { MatchSim, HumanIntent, emptyHumanIntent } from './sim/match';
import { buildRecordConfig, type AussieRecordConfig } from './recording/config';
import { Sha256 } from './recording/sha256';
import { formatAussieTickLine, formatAussieEventLine, TRACE_HASH_SCOPE_NOTE } from './recording/trace';
import { SPORTS_FIXED_DT, sportsSimFrame, sportsSimOverloadLine } from './sim/fixedStep';
import type { PlayerState } from './rules/types';
import { GOAL_CELEBRATION_S, RulesEngine } from './rules/engine';
import { attackDir } from './rules/field';
import { AFL_SETTINGS, FIELD, MatchEvent, MatchSettings, scoreString } from './rules/types';
import { BroadcastCamera } from './render/camera';
import {
  createSpectatorCardState, createSpectatorLineState, spectatorPhaseLabel, stepSpectatorCard, stepSpectatorLine,
  type SpectatorCardState, type SpectatorCardView, type SpectatorLineState,
} from './render/spectatorContext';
import { nextSpectatorPref, spectatorAnchor, type SpectatorPref } from './render/spectatorCamera';
import { demoPresentationMode } from './render/demoPresentation';
import { ReplayBuffer, ReplayDirector } from './render/replayBuffer';
import { BroadcastDirector } from './render/broadcastDirector';
import { createWorld, drawScoreboard, updateLedScorebug, World } from './render/scene';
import {
  createPlayerViews,
  getPlayerContactBoneWorldPos,
  syncPlayerViews,
  syncReplayPlayerViews,
  kickDrop,
  triggerSpoil,
  triggerOneShot,
  triggerTackle,
  markStyle,
  PlayerView,
  Teams,
  SWITCH_FLASH_TIME,
} from './render/players';
import { InputManager } from './input/input';
import { InputFrame, type GameAction } from './input/mappings';
import { REBINDABLE, keyLabel, keysFor, parseKeyMap, rebind } from './input/bindings';
import { DRILLS, Practice } from './modes/practice';
import { SAVED_CONTROLS, SETTINGS_KEY, applySettings, readSettings, type SettingControl } from './ui/savedSettings';
import { MatchAudio } from './audio/audio';
import { LOD_DISTANCES, pickLodQuality, resolveGraphicsProfile, type LodQuality } from './render/lod';
import { parseTimeOfDay } from './render/scene';
import { GpuFrameHarness } from './render/gpuHarness';
import {
  SeasonState,
  addCustomClubToSeason,
  computeLadder,
  createFictionalClub,
  createSeason,
  deserializeSeason,
  ladderPercentage,
  nextUserFixture,
  recordSeasonMatch,
  serializeSeason,
} from './modes/season';
import type { GuernseyPattern } from './render/guernsey';

/**
 * A/B capture mode for the CI visual workflow (?ab=1, optional ?lod=ultra|high|performance):
 * fixed attract seed so two runs are frame-comparable, hides menu overlays so frames
 * show unobstructed attract play, and logs AB_STATS renderer counters to the console
 * every couple of seconds (captured by the CI console log). No effect otherwise.
 */
const AB_PARAMS = typeof window !== 'undefined' ? new URLSearchParams(window.location.search) : null;
const AB_MODE = !!AB_PARAMS?.has('ab');
const AB_LOD = AB_PARAMS?.get('lod');
const AB_MATCH = AB_MODE && AB_PARAMS?.get('scenario') === 'match';
const GPU_HARNESS = typeof window !== 'undefined' && new URLSearchParams(window.location.search).has('gpuHarness');
const AB_FIXTURE = AB_PARAMS?.get('fixture') ?? '';
const AB_MANUAL = AB_MODE && AB_PARAMS?.get('drive') === 'manual';
/** #1030: opt-in deterministic AI-vs-AI match recorder bridge; inert unless recordMatch=1 with ?ab=1&drive=manual. */
const RECORD_MATCH_MODE = AB_MODE && AB_PARAMS?.get('recordMatch') === '1';
/**
 * `?ab=1&ball=oval` steps the ball with the oval profile (#694).
 *
 * Capture-only, and load-bearing for the question of whether to switch the shipped
 * ball at all: the peel is a property of an oval, so there is no way to photograph it
 * with a sphere. Nothing outside a capture sets this, and the shipped default is
 * pinned by test.
 */
const AB_BALL = AB_MODE ? AB_PARAMS?.get('ball') ?? '' : '';

/** One stored seed for a live match. The sim then reads only that seed. */
let matchSeedSerial = 0x822;
function freshMatchSeed(): number {
  const webCrypto = globalThis.crypto;
  if (webCrypto?.getRandomValues) {
    const buf = new Uint32Array(1);
    webCrypto.getRandomValues(buf);
    const seed = buf[0] >>> 0;
    if (seed !== 0) return seed;
  }
  matchSeedSerial = (matchSeedSerial + 0x9e3779b9) >>> 0;
  return (Date.now() ^ matchSeedSerial) >>> 0 || 1;
}
/**
 * `?ab=1&ballcam=1` puts the capture camera 2.4 m from the ball, side-on to its
 * travel (#694). Broadcast framing renders a 175 mm ball at about two pixels, so
 * "does the oval read, does the spin read" cannot be answered from the match
 * capture at all; this leg exists to answer it. Capture-only: the flag is read
 * once, nothing in normal play sets it, and the physics is untouched - the same
 * simulation, the same ball, a different camera.
 */
const AB_BALLCAM = AB_MODE && AB_PARAMS?.get('ballcam') === '1';
/**
 * `?ab=1&trace=1` draws a dotted trail of where the ball has been (#694).
 *
 * The peel is a twelve-degree deflection on a ball doing five metres a second: over the
 * capture window it moves the ball about four centimetres, which no still picture can
 * carry. The trail is the one thing the deflection changes, so it is drawn for the legs
 * that have to show a path rather than a pose. Capture-only and off by default: it is a
 * review instrument, not part of how the game looks.
 */
const AB_TRACE = AB_MODE && AB_PARAMS?.get('trace') === '1';
const LIVE_TIMING = !AB_MODE && AB_PARAMS?.get('liveTiming') === '1';
import { Hud, Menus, CLUBS, $, createTouchButtons } from './ui/ui';

type GamePhase = 'menu' | 'playing' | 'paused' | 'ended';

const FREE_KICK_TEXT: Record<string, string> = {
  mark: 'MARK!',
  holdingTheBall: 'HOLDING THE BALL!',
  runningTooFar: 'RUNNING TOO FAR!',
  highTackle: 'HIGH TACKLE!',
  pushInTheBack: 'PUSH IN THE BACK!',
  holdingTheMan: 'HOLDING THE MAN!',
  throwing: 'THROWING!',
  trip: 'TRIP!',
  kickInDanger: 'KICK IN DANGER!',
  charge: 'CHARGE!',
  outOnTheFull: 'OUT ON THE FULL!',
  lastDisposalOOB: 'LAST DISPOSAL',
  deliberateOOB: 'DELIBERATE OUT OF BOUNDS!',
  deliberateRushedBehind: 'DELIBERATE RUSHED BEHIND!',
  interferenceAfterMark: '50m PENALTY!',
  protectedArea: '50m PENALTY!',
  thirdManUp: 'THIRD MAN UP!',
  ruckCrossedCentre: 'RUCK FOUL!',
  kickInNotCleared: 'NOT CLEARED — FREE KICK!',
  advantage: 'PLAY ON!',
};

class Game {
  phase: GamePhase = 'menu';
  world!: World;
  sim: MatchSim | null = null;
  views = new Map<number, PlayerView>();
  ballMesh!: THREE.Group;
  private ballReadability!: BallReadability;
  private releaseVisual = new ReleaseVisual();
  private watched = new WatchedMatch();
  private officials: Officials | null = null;
  private pendingContact: { playerId: number; kind: 'kick' | 'handball' | 'catch' | 'pickup' } | null = null;
  private prevBallY = 0.15;
  /** Who had the ball going into the current tick. */
  private prevHolderId: number | null = null;
  private captureTick = 0;
  private menuHistory: { ticks: number; view: string; position: number[] } | null = null;
  private stadiumCutaway?: ReturnType<typeof createStadiumCutaway>;
  private updateStadiumCutaway = () => {
    if (!this.stadiumCutaway || !this.sim || (AB_MODE && AB_PARAMS?.get('cutaway') === 'off')) return;
    const ball = this.sim.state.ball;
    const player = this.sim.controlled();
    this.stadiumCutawayMeshes = this.stadiumCutaway(this.world.camera,
      [ball, ...(player ? [{x: player.x, y: 1, z: player.z}] : [])]);
  };
  private stadiumCutawayMeshes: string[] = [];
  private canopyCapture?: ReturnType<typeof createCanopyCapture>;
  private capturePresentationReady = false;
  private captureEvents: { tick: number; type: string; playerId?: number; text?: string }[] = [];
  private motionProbe = new MotionProbe();
  ballShadow!: THREE.Mesh<THREE.CircleGeometry, THREE.MeshBasicMaterial>;
  /** Capture-only ball trail (#694); null unless the URL asks for it. */
  private ballTrace: BallTrace | null = null;
  broadcast!: BroadcastCamera;
  private replayBuffer = new ReplayBuffer(300);
  private replayDirector = new ReplayDirector();
  private broadcastDirector = new BroadcastDirector();
  private userCameraOverride = false;
  private season: SeasonState = this.loadSeason();
  private activeSeasonFixtureId: string | null = null;
  input = new InputManager($('game'));
  audio = new MatchAudio();
  /** Graphics quality tier — drives the squad LOD switch distances. */
  lodQuality: LodQuality = pickLodQuality(AB_LOD ?? 'high');
  hud = new Hud();
  menus = new Menus();
  teams: Teams = {
    home: { ...CLUBS[0] },
    away: { ...CLUBS[1] },
  };
  settings: MatchSettings = {
    ...AFL_SETTINGS,
    quarterSeconds: 300,
    difficulty: 'afl',
    seed: 1,
  };
  private accum = 0;
  private simDroppedSteps = 0;
  private simDroppedSeconds = 0;
  private dropResumeDt = false;
  private lastTime = 0;
  private celebrationTimer = 0;
  private sirenSounded = false;
  private practice: Practice | null = null;
  private waiting: HumanIntent | null = null;
  /** The action whose new key is being waited for on the controls screen. */
  private rebinding: GameAction | null = null;
  private scoreboardTimer = 0;
  private touchButtons = new Map<string, HTMLElement>();
  private playerGltf: Awaited<ReturnType<GLTFLoader['loadAsync']>> | null = null;
  private motionAssets: MotionAssets | null = null;
  private menuFocusIndex = 0;
  private menuFocusedScreen = '';
  private menuNavDir = 0;
  private menuSideDir = 0;
  private menuConfirmDown = false;
  private menuBackDown = false;
  private showMarkers = true;
  private hintTimer = 0;
  private fpsEma = 1 / 60;
  private abLastLog = 0;
  private timingFrames = 0;
  private timingSamples: TimingSample[] = [];
  private timingAsset = '';
  private abFrameTimes: number[] = [];
  private gpuHarness: GpuFrameHarness | null = GPU_HARNESS ? new GpuFrameHarness('high') : null;
  // camera subject visibility accounting (AB mode — framing regression tripwire)
  private abCamFrames = 0;
  private abCamBallIn = 0;
  private abCamPlayerIn = 0;
  private abCamPlayerFrames = 0;
  private abCamBallMax = 0;
  private abCamPlayerMax = 0;
  private abCamLastLog = 0;
  // attract mode — AI vs AI behind the title menu
  private demoSim: MatchSim | null = null;
  private demoViews = new Map<number, PlayerView>();
  private demoAccum = 0;
  private demoTime = 0;
  private spectatorLine: SpectatorLineState | null = null;
  private spectatorLineText = '';
  private spectatorCard: SpectatorCardState | null = null;
  private spectatorCardView: SpectatorCardView | null = null;
  private spectatorPref: SpectatorPref = 'auto';
  private spectatorHudOn = false;
  private spectatorMenuAttract = AB_PARAMS?.get('attract') === '1';
  /** Full-screen AI-vs-AI watch: menus hidden, live-match camera and HUD on. */
  private watchingDemo = AB_PARAMS?.get('watch') === '1' || (AB_MODE && !AB_MANUAL && !AB_MATCH && AB_PARAMS?.get('attract') !== '1');
  private menuCamT = 0;
  // pass-assist target rings + switch flash
  private lastSwitchCount = 0;
  private switchFlashId = -1;
  private switchFlashT = 0;

  async boot(): Promise<void> {
    if (AB_MODE) console.log('AB_BOOT world');
    this.menus.setLoading(0.1, 'Building the Melbourne arena…');
    this.world = await createWorld($('game') as HTMLCanvasElement);
    this.stadiumCutaway = createStadiumCutaway(this.world.stadium);
    if (AB_MANUAL) this.canopyCapture = createCanopyCapture(this.world.stadium);
    this.broadcast = new BroadcastCamera(this.world.camera);

    this.menus.setLoading(0.45, 'Rigging the players…');
    const loader = new GLTFLoader();
    try {
      // Built by tools/build_afl_player.py on a networked machine — preferred when present
      this.playerGltf = await loader.loadAsync('./assets/afl_player.glb');
      if (LIVE_TIMING) this.timingAsset = 'afl_player.glb';
      console.info('AFL player asset loaded (afl_player.glb)');
    } catch {
      this.playerGltf = await loader.loadAsync('./assets/gaelic_player.glb');
      if (LIVE_TIMING) this.timingAsset = 'gaelic_player.glb';
      console.info('afl_player.glb not built yet — using gaelic_player.glb');
    }
    if (AB_MODE) console.log('AB_BOOT player loaded');
    this.motionAssets = await loadMotionAssets();
    if (AB_MODE) console.log(`AB_BOOT motion=${!!this.motionAssets}`);
    this.menus.setLoading(0.75, 'Inflating the Sherrin…');
    const ballGltf = await loader.loadAsync('./assets/ball.glb');
    this.ballMesh = ballGltf.scene;
    // The GLB is already the 280 mm profile. Scale lives in ballRender.json
    // (1) because the asset contract measures the drawn ball with that number.
    this.ballMesh.scale.setScalar(BALL_RENDER.scale);
    this.world.scene.add(this.ballMesh);
    this.ballReadability = new BallReadability(this.world.scene, this.ballMesh, this.world.timeOfDay);
    if (AB_TRACE) {
      this.ballTrace = new BallTrace(this.world.scene);
      console.log('AB_BALL_TRACE on (capture only)');
    }
    // soft blob under the ball — reads at broadcast distance, survives flight
    const cnv = document.createElement('canvas');
    cnv.width = 64;
    cnv.height = 64;
    const g2d = cnv.getContext('2d')!;
    const grad = g2d.createRadialGradient(32, 32, 2, 32, 32, 32);
    grad.addColorStop(0, 'rgba(0,0,0,0.6)');
    grad.addColorStop(0.7, 'rgba(0,0,0,0.25)');
    grad.addColorStop(1, 'rgba(0,0,0,0)');
    g2d.fillStyle = grad;
    g2d.fillRect(0, 0, 64, 64);
    const ballShadowTex = new THREE.CanvasTexture(cnv);
    this.ballShadow = new THREE.Mesh(
      new THREE.CircleGeometry(0.42, 16),
      new THREE.MeshBasicMaterial({ map: ballShadowTex, transparent: true, depthWrite: false })
    );
    this.ballShadow.rotation.x = -Math.PI / 2;
    this.ballShadow.position.y = 0.022;
    this.ballShadow.renderOrder = 1;
    this.world.scene.add(this.ballShadow);

    if (AB_MODE) console.log('AB_BOOT assets loaded');
    this.menus.setLoading(0.95, 'Ready.');
    this.setupMenus();
    this.setupTouch();
    this.startAttract();
    this.menus.show('title');
    if (AB_MATCH || LIVE_TIMING) {
      const history = AB_PARAMS?.get('menu_ticks');
      if (history !== null && history !== undefined) {
        if (!AB_MANUAL || !AB_MATCH || !['0','600','1200'].includes(history))
          throw new Error('Invalid manual menu history');
        const ticks = Number(history);
        for (let i = 0; i < ticks; i++) {
          this.captureTick++;
          this.stepAttract(1 / 60);
        }
        if (ticks) this.menuHistory = { ticks, view: this.broadcast.view,
          position: this.world.camera.position.toArray() };
      }
      this.startMatch();
      if (AB_BALL === 'oval') {
        setBallParams(BALL_PROFILES.oval);
        console.log('AB_BALL_PROFILE oval (capture only; the shipped ball is a sphere)');
      }
      if (AB_MATCH && isPressureFixture(AB_FIXTURE)) setupPressureFixture(this.sim!, AB_FIXTURE);
      if (AB_MATCH && isAerialFixture(AB_FIXTURE)) setupAerialFixture(this.sim!, AB_FIXTURE);
      if (AB_MATCH && isBallFixture(AB_FIXTURE)) {
        setupBallPeelFixture(this.sim!);
        // The trail belongs to the drop, not to whatever ran before it.
        this.ballTrace?.clear();
      }
    }
    if (AB_MODE) {
      // capture the unobstructed attract demo (deterministic — see AB_PARAMS)
      document.querySelectorAll('.screen').forEach((el) => el.classList.add('hidden'));
      if (RECORD_MATCH_MODE) this.installMatchRecordingBridge();
    }
    if (this.watchingDemo && !AB_MATCH && !RECORD_MATCH_MODE) this.startWatchDemo(this.spectatorMenuAttract);

    // mouse-wheel zoom on the broadcast cam (auto-recentres after 3 s)
    ($('game') as HTMLCanvasElement).addEventListener(
      'wheel',
      (e: WheelEvent) => {
        e.preventDefault();
        this.broadcast.addZoom(e.deltaY > 0 ? 0.11 : -0.11);
      },
      { passive: false }
    );

    window.addEventListener('resize', () => this.onResize());
    document.addEventListener('visibilitychange', () => {
      if (document.hidden && this.phase === 'playing') this.pause();
    });

    // PWA: allow installing the game on any device
    if ('serviceWorker' in navigator) {
      navigator.serviceWorker.register('./sw.js').catch(() => undefined);
    }

    // Live gamepad status in the Controls screen
    const refreshPadStatus = () => this.updateGamepadStatus();
    window.addEventListener('gamepadconnected', refreshPadStatus);
    window.addEventListener('gamepaddisconnected', refreshPadStatus);
    window.setInterval(refreshPadStatus, 1500);
    refreshPadStatus();

    if (AB_MANUAL) {
      // CI owns simulation progress, not SwiftShader's wall-clock frame rate.
      Object.assign(window, { __advanceCapture: (ticks: number) => {
        if (!Number.isInteger(ticks) || ticks < 1 || ticks > 600) throw new Error('Invalid capture tick count');
        if (!AB_MATCH) {
          for (let i = 0; i < ticks; i++) {
            this.captureTick++;
            this.stepAttract(1 / 60);
          }
          this.ballReadability.update(this.ballMesh, this.world.camera, this.world.renderer.domElement.clientHeight, true);
          this.updateStadiumCutaway();
          if (this.world.post) this.world.post.render(); else this.world.renderer.render(this.world.scene, this.world.camera);
          const b = this.demoSim!.state.ball;
          const ballNdc = new THREE.Vector3(b.x, Math.max(b.y, 0.15), b.z).project(this.world.camera);
          console.log(captureVisibilityLine(ballNdc.toArray(), null));
          const state = { scenario: 'attract', tick: this.captureTick, simulationSeconds: this.captureTick / 60,
            seed: 0x5eed5eed, phase: this.demoSim!.state.phase, view: this.broadcast.view,
            worldBall: [b.x, b.y, b.z], ballNdc: ballNdc.toArray(),
            cameraPosition: this.world.camera.position.toArray(),
          cameraQuaternion: this.world.camera.quaternion.toArray(),
          cameraLens: [this.world.camera.aspect, this.world.camera.near, this.world.camera.far, this.world.camera.zoom],
          viewport: [window.innerWidth, window.innerHeight, window.devicePixelRatio,
            this.world.renderer.domElement.width, this.world.renderer.domElement.height,
            this.world.renderer.domElement.clientWidth, this.world.renderer.domElement.clientHeight],
          cameraProjection: this.world.camera.projectionMatrix.toArray(),
          cameraWorldInverse: this.world.camera.matrixWorldInverse.toArray(),
          stadiumCutawayMeshes: this.stadiumCutawayMeshes,
          canopy: this.canopyCapture?.(this.world.camera, b, this.captureTick), fov: this.world.camera.fov,
            camera: { ...this.broadcast.diagnostics } };
          console.log(`CAPTURE_STATE ${JSON.stringify(state)}`);
          return state;
        }
        for (let i = 0; i < Math.min(600, Math.max(0, ticks)); i++) this.stepMatch(1 / 60);
        this.ballReadability.update(this.ballMesh, this.world.camera, this.world.renderer.domElement.clientHeight, true);
        this.updateStadiumCutaway();
        if (this.world.post) this.world.post.render(); else this.world.renderer.render(this.world.scene, this.world.camera);
        const cp = this.sim?.controlled();
        const b = this.sim!.state.ball;
        const crowd5 = this.sim!.state.players.filter(p => !p.onBench && Math.hypot(p.x - b.x, p.z - b.z) < 5).length;
        const ballNdc = new THREE.Vector3(b.x, b.y, b.z).project(this.world.camera);
        const groundNdc = new THREE.Vector3(b.x, 0.15, b.z).project(this.world.camera);
        // RAF is intentionally idle in manual capture. Measure each frame here,
        // after its actual render, so visibility telemetry cannot disappear.
        if (this.broadcast.mode !== 'celebration') {
          const playerNdc = cp ? new THREE.Vector3(cp.x, 1 + (cp.y ?? 0), cp.z).project(this.world.camera) : null;
          console.log(captureVisibilityLine(ballNdc.toArray(), playerNdc?.toArray() ?? null));
        }
        const state = { fixture: AB_FIXTURE || 'match', simulationSeconds: this.captureTick / 60,
          menuHistory: this.menuHistory,
          aerial: isAerialFixture(AB_FIXTURE) ? aerialObservation(this.sim!, this.captureTick) : null,
          events: this.captureEvents.slice(),
          possession: { holderId: b.holderId, mode: b.mode },
          tackleFunnel: this.sim!.tackleProbe.snapshot(),
          view: this.broadcast.view,
          cameraOutsideBroadcastSide: this.broadcast.mode !== 'broadcast' || this.broadcast.view !== 'broadcast' || this.world.camera.position.z >= FIELD.boundaryB + 8,
          groundNdc: [groundNdc.x, groundNdc.y, groundNdc.z],
          worldBall: [b.x, b.y, b.z], ballNdc: [ballNdc.x, ballNdc.y, ballNdc.z],
          cameraPosition: this.world.camera.position.toArray(),
          cameraQuaternion: this.world.camera.quaternion.toArray(),
          cameraLens: [this.world.camera.aspect, this.world.camera.near, this.world.camera.far, this.world.camera.zoom],
          viewport: [window.innerWidth, window.innerHeight, window.devicePixelRatio,
            this.world.renderer.domElement.width, this.world.renderer.domElement.height,
            this.world.renderer.domElement.clientWidth, this.world.renderer.domElement.clientHeight],
          cameraProjection: this.world.camera.projectionMatrix.toArray(),
          cameraWorldInverse: this.world.camera.matrixWorldInverse.toArray(),
          stadiumCutawayMeshes: this.stadiumCutawayMeshes,
          canopy: this.canopyCapture?.(this.world.camera, b, this.captureTick),
          tracePose: cp && this.views.get(cp.id) ? {
            pose_drawn: this.views.get(cp.id)!.root.visible,
            actor_pos: this.views.get(cp.id)!.root.getWorldPosition(new THREE.Vector3()).toArray(),
            prop_pos: this.ballMesh.getWorldPosition(new THREE.Vector3()).toArray(),
            joints: {}, // No sampled bone/contact observations in this slice.
          } : null,
          motion: this.motionProbe.snapshot(), team: this.sim!.teamDiagnostics,
          motionLoaded: cp ? !!this.views.get(cp.id)?.motion : false,
          clip: cp ? this.views.get(cp.id)?.motion?.state.currentClipId ?? null : null,
          modelYaw: cp ? this.views.get(cp.id)?.root.rotation.y : null,
          mode: this.broadcast.mode, tick: this.captureTick, seed: this.settings.seed, phase: this.sim!.state.phase,
          ballMinorPixels: this.ballReadability.minorPixels,
          heading: cp?.facing, velocity: cp ? [cp.vx, cp.vz] : null,
          // #694: the orientation the ball is drawn in, published with the frame so a
          // reviewer can tell a still ball from a spinning one without guessing - and
          // the ball's velocity, which is what the peel changes at contact.
          tumble: b.tumble, ballSpin: b.spin,
          ballVelocity: [b.vx, b.vy, b.vz],
          ballProfile: AB_BALL || 'shipped',
          // How much path the frame is showing, so nobody has to guess whether the
          // trail was on or just too short to see (#694).
          traceDots: this.ballTrace?.length ?? 0, crowd5,
          camera: { ...this.broadcast.diagnostics }, sim: this.sim!.diagnostics };
        console.log(`CAPTURE_STATE ${JSON.stringify(state)}`);
        return state;
      } });
    }

    this.lastTime = performance.now();
    requestAnimationFrame((t) => this.frame(t));
  }

  // ------------------------------------------------------------------ menus

  private saveSettings(): void {
    try {
      localStorage.setItem(SETTINGS_KEY, JSON.stringify(readSettings((id) => document.getElementById(id) as SettingControl | null)));
    } catch { /* private window: play on with this visit's choices */ }
  }

  /** The keyboard column of the controls screen: every action with its key, each of which can be changed. */
  private setupKeys(): void {
    const stored = (value?: string | null): string | null => {
      try {
        if (value === undefined) return localStorage.getItem(KEYS_KEY);
        if (value === null) localStorage.removeItem(KEYS_KEY); else localStorage.setItem(KEYS_KEY, value);
      } catch { /* not kept */ }
      return null;
    };
    this.input.keyMap = parseKeyMap(stored());
    const list = $('key-list');
    const status = $('key-status');
    const draw = () => {
      list.textContent = '';
      for (const { action, label } of REBINDABLE) {
        const li = document.createElement('li');
        const b = document.createElement('button');
        b.className = 'key';
        b.textContent = this.rebinding === action ? 'press a key' : keysFor(this.input.keyMap, action).map(keyLabel).join(' / ');
        b.setAttribute('aria-label', `${label}: ${b.textContent}. Change key`);
        b.addEventListener('click', () => {
          this.rebinding = action;
          status.textContent = `Press the new key for “${label}”. Esc keeps the old one.`;
          draw();
        });
        li.append(b, ` ${label}`);
        list.appendChild(li);
      }
    };
    window.addEventListener('keydown', (e) => {
      const action = this.rebinding;
      if (!action) return;
      e.preventDefault();
      e.stopImmediatePropagation();
      if (e.repeat) return;
      const name = REBINDABLE.find((r) => r.action === action)!.label;
      const map = e.code === 'Escape' ? null : rebind(this.input.keyMap, action, e.code);
      if (map) {
        this.input.keyMap = map;
        stored(JSON.stringify(map));
        status.textContent = `${name} is now ${keyLabel(e.code)}.`;
      } else {
        status.textContent = e.code === 'Escape' ? '' : `${keyLabel(e.code)} is kept for the menus.`;
      }
      // After this key is up, so it does not also press something.
      window.addEventListener('keyup', () => { this.rebinding = null; draw(); }, { once: true });
    }, true);
    $('btn-keys-reset').addEventListener('click', () => {
      this.input.keyMap = parseKeyMap(null);
      stored(null);
      status.textContent = 'Back to the standard keys.';
      draw();
    });
    draw();
  }

  private setupMenus(): void {
    const selHome = $('sel-home') as HTMLSelectElement;
    const selAway = $('sel-away') as HTMLSelectElement;
    for (let i = 0; i < CLUBS.length; i++) {
      for (const sel of [selHome, selAway]) {
        const opt = document.createElement('option');
        opt.value = String(i);
        opt.textContent = CLUBS[i].name;
        sel.appendChild(opt);
      }
    }
    selHome.value = '0';
    selAway.value = '1';
    const control = (id: string) => document.getElementById(id) as SettingControl | null;
    if (!AB_MODE && !LIVE_TIMING) {
      try {
        applySettings(localStorage.getItem(SETTINGS_KEY), control);
      } catch { /* no storage: the usual settings */ }
      this.applyGraphicsQuality(($('sel-graphics') as HTMLSelectElement).value);
      const asked = new URLSearchParams(window.location.search).get('tod');
      if (!asked) this.applyTimeOfDay(($('sel-tod') as HTMLSelectElement).value);
      for (const id of SAVED_CONTROLS) document.getElementById(id)?.addEventListener('change', () => this.saveSettings());
    }
    this.setupKeys();

    $('btn-play').addEventListener('click', () => {
      this.activeSeasonFixtureId = null;
      this.startMatch();
    });
    $('btn-watch').addEventListener('click', () => this.startWatchDemo(false));
    $('btn-attract').addEventListener('click', () => this.startWatchDemo(true));
    $('btn-practice').addEventListener('click', () => {
      this.activeSeasonFixtureId = null;
      this.startMatch();
      this.practice = new Practice(this.sim!);
      this.hud.callout('PRACTICE', DRILLS[0].title);
    });
    $('btn-season').addEventListener('click', () => {
      this.refreshSeasonScreen();
      this.menus.show('season');
    });
    $('btn-season-back').addEventListener('click', () => this.menus.show('title'));
    $('btn-create-club').addEventListener('click', () => {
      const name = (document.getElementById('club-name') as HTMLInputElement | null)?.value ?? 'Southern Cross Rovers';
      const primary = (document.getElementById('club-primary') as HTMLInputElement | null)?.value ?? '#0b2545';
      const secondary = (document.getElementById('club-secondary') as HTMLInputElement | null)?.value ?? '#ffd23f';
      const pattern = ((document.getElementById('club-pattern') as HTMLSelectElement | null)?.value as GuernseyPattern) ?? 'sash';
      const club = createFictionalClub({ name, primary, secondary, pattern });
      this.season = addCustomClubToSeason(this.season, club, 0);
      this.saveSeason();
      this.refreshSeasonScreen();
    });
    $('btn-season-reset').addEventListener('click', () => {
      const mode = ((document.getElementById('season-mode') as HTMLSelectElement | null)?.value as 'league' | 'knockout') ?? 'league';
      this.season = createSeason({ mode, userClubId: this.season.userClubId, clubs: this.season.clubs });
      this.saveSeason();
      this.refreshSeasonScreen();
    });
    $('btn-season-play').addEventListener('click', () => this.startSeasonMatch());
    $('btn-settings').addEventListener('click', () => this.menus.show('settings'));
    // graphics quality applies live — pixelRatio, shadows, and LOD distances
    ($('sel-graphics') as HTMLSelectElement).addEventListener('change', (e) => {
      this.applyGraphicsQuality((e.target as HTMLSelectElement).value);
    });
    const selTod = $('sel-tod') as HTMLSelectElement | null;
    if (selTod) {
      selTod.addEventListener('change', (e) => this.applyTimeOfDay((e.target as HTMLSelectElement).value));
      // initialise from URL param so captures can set ?tod=golden
      const urlTod = typeof window !== 'undefined' ? new URLSearchParams(window.location.search).get('tod') : null;
      if (urlTod) selTod.value = urlTod;
    } else {
      // no UI yet — still honour URL param via world
      const urlTod = typeof window !== 'undefined' ? new URLSearchParams(window.location.search).get('tod') : null;
      if (urlTod && this.world) this.applyTimeOfDay(urlTod);
    }
    $('btn-controls').addEventListener('click', () => this.menus.show('controls'));
    $('btn-settings-back').addEventListener('click', () => this.menus.show('title'));
    $('btn-controls-back').addEventListener('click', () => {
      this.menus.show(this.phase === 'paused' ? 'pause' : 'title');
    });
    $('btn-pause-controls').addEventListener('click', () => this.menus.show('controls'));
    $('btn-resume').addEventListener('click', () => this.resume());
    $('btn-quit').addEventListener('click', () => this.quitToMenu());
    $('btn-rematch').addEventListener('click', () => this.startMatch());
    $('btn-end-menu').addEventListener('click', () => this.quitToMenu());
  }

  private setupTouch(): void {
    const ui = $('touch-ui');
    this.touchButtons = createTouchButtons(ui);
    if (this.input.isTouchDevice) {
      ui.classList.remove('hidden');
    }
  }

  startMatch(teamOverride?: Teams): void {
    for (const v of this.demoViews.values()) this.world.scene.remove(v.root);
    this.demoViews.clear();
    this.demoSim = null;
    const hi = Number(( $('sel-home') as HTMLSelectElement).value) || 0;
    const ai = Number(( $('sel-away') as HTMLSelectElement).value) || 1;
    this.teams.home = teamOverride ? { ...teamOverride.home } : { ...CLUBS[hi] };
    this.teams.away = teamOverride ? { ...teamOverride.away } : { ...CLUBS[ai] };
    this.settings.difficulty = (($('sel-difficulty') as HTMLSelectElement).value as MatchSettings['difficulty']) ?? 'afl';
    this.settings.quarterSeconds = Number(( $('sel-quarters') as HTMLSelectElement).value) || 300;
    this.settings.seed = (AB_MODE || LIVE_TIMING) ? 0x5eed5eed : freshMatchSeed();
    console.info(`aussie match seed ${this.settings.seed.toString(16)}`);
    this.applyGraphicsQuality(($('sel-graphics') as HTMLSelectElement | null)?.value);
    this.audio.setEnabled(($('chk-sound') as HTMLInputElement).checked);
    this.audio.init();
    this.audio.resume();

    this.practice = null;
    this.sim = new MatchSim(this.settings, this.settings.difficulty, 0);
    this.sim.start();

    // player views
    for (const v of this.views.values()) {
      this.world.scene.remove(v.root);
    }
    this.views = createPlayerViews(this.playerGltf!, this.sim.state, this.teams, this.motionAssets);
    for (const v of this.views.values()) this.world.scene.add(v.root);
    this.bringOfficials(this.teams);

    this.hud.show();
    this.hud.setHint(
      this.input.isTouchDevice
        ? 'Left: stick · Right: KICK / HAND / TACKLE'
        : 'WASD move · Space kick · E handpass (target ring) · F tackle · Q switch · C camera · wheel zoom · V markers · Esc pause'
    );
    this.menus.hideAll();
    this.phase = 'playing';
    this.accum = 0;
    this.simDroppedSteps = 0;
    this.simDroppedSeconds = 0;
    this.hud.setSimDebug('');
    this.captureTick = 0;
    this.motionProbe = new MotionProbe();
    this.celebrationTimer = 0;
    this.sirenSounded = false;
    this.userCameraOverride = false;
    this.replayBuffer.clear();
    this.replayDirector.stop();
    this.releaseVisual.reset();
    this.pendingContact = null;
    this.prevBallY = this.sim.state.ball.y;
    this.replayDirector.cancelPending();
    this.broadcastDirector.reset();
    this.hud.setBroadcastOverlay({ replayLabel: null, lowerThird: null, quarterSummary: null });
    this.broadcast.beginMatch();
    this.redrawScoreboards();
  }

  private sampleMotionProbe(sim: MatchSim, views: Map<number, PlayerView>, dt: number, tick: number): void {
    for (const player of sim.state.players) {
      if (player.onBench) {
        this.motionProbe.resetPlayer(player.id);
        continue;
      }
      const view = views.get(player.id);
      if (!view) {
        this.motionProbe.resetPlayer(player.id);
        continue;
      }
      view.root.updateMatrixWorld(true);
      const forward = new THREE.Vector3(...MODEL_FORWARD).applyQuaternion(view.root.getWorldQuaternion(new THREE.Quaternion()));
      const feet = (['foot_l', 'foot_r'] as const).flatMap((name, i) => {
        const bone = view.root.getObjectByName(name);
        if (!bone) return [];
        const p = bone.getWorldPosition(new THREE.Vector3());
        const contact = i === 0 ? view.motion?.footPlantedLeft : view.motion?.footPlantedRight;
        return [{
          side: i === 0 ? 'left' as const : 'right' as const,
          x: p.x,
          y: p.y,
          z: p.z,
          contact: !!contact,
        }];
      });
      const root = view.root.getWorldPosition(new THREE.Vector3());
      this.motionProbe.observe(player.id, { x: player.vx, z: player.vz }, forward, feet, dt, {
        root: { x: root.x, y: root.y, z: root.z },
        tick,
        phase: sim.state.phase,
        clipId: view.motion?.state.currentClipId || null,
      });
    }
  }

  /**
   * #1030 deterministic AI-vs-AI match recording bridge (`window.__matchRecording`).
   * Installed ONLY when URL has ab=1&recordMatch=1 (the driver also passes drive=manual so RAF is idle).
   * Leaves `stepAttract`, `startAttract`, `__advanceCapture` and `scenario=match` untouched for other callers.
   * Sim steps `MatchSim.update(SPORTS_FIXED_DT, emptyHumanIntent())` at exactly 60 Hz per sim tick with
   * `attract = true` set BEFORE `sim.start()` so `controlledId` is -1 and all 36 on-field players run
   * normal `aiIntentFor` decisions (same path `stepAttract` uses, never `stepMatch`'s scripted AB intents).
   * Game clock settings use shipped `AFL_SETTINGS` (20:00 quarter length; clock speed never altered).
   * Trace hashes fold per SIM TICK (never per render frame) so they are independent of capture fps and wall load.
   */
  private installMatchRecordingBridge(): void {
    const host = this;
    interface ActiveRec {
      cfg: AussieRecordConfig;
      sim: MatchSim;
      ticksPerFrame: number;
      simTicks: number;
      capturedFrames: number;
      simHash: Sha256;
      eventHash: Sha256;
      simLines: string[];
      eventLines: string[];
      frameLines: string[];
      clockRunSec: number;
      firstLiveTick: number;
      onFieldTicksSum: number;
      rendererStr: string;
      mode: 'software' | 'gpu';
      lineState: SpectatorLineState;
      lineText: string;
      cardState: SpectatorCardState;
      card: SpectatorCardView | null;
    }
    let active: ActiveRec | null = null;

    const syncPresentation = (sim: MatchSim, frameDt: number, views: Map<number, PlayerView>, line = '', card: SpectatorCardView | null = null): void => {
      const viewCam = active ? active.cfg.cameraView : host.broadcast.view;
      host.broadcast.setMode('broadcast');
      const st = sim.state;
      const b = st.ball;
      syncPlayerViews(views, st, frameDt, false, -1, false, undefined, undefined, host.world.camera, LOD_DISTANCES[host.lodQuality]);
      host.sampleMotionProbe(sim, views, frameDt, active?.simTicks ?? 0);
      host.watched.drawBall(host.ballMesh, host.ballReadability, st, views, frameDt);
      host.officials?.draw(frameDt, host.ballMesh, host.world.camera, LOD_DISTANCES[host.lodQuality]);
      const drawn = host.ballMesh.position;
      host.ballShadow.position.set(drawn.x, 0.022, drawn.z);
      const air = Math.max(0, drawn.y - 0.11);
      host.ballShadow.material.opacity = Math.max(0.06, 0.5 - air * 0.045);
      host.ballShadow.scale.setScalar(1 + air * 0.08);
      if (viewCam === 'broadcast') {
        host.broadcast.view = 'broadcast';
        host.broadcast.updateSpectator(frameDt, st, 'auto');
      } else {
        host.broadcast.view = viewCam;
        host.broadcast.update(frameDt, st, null);
      }
      host.world.update(frameDt, b);
      host.scoreboardTimer -= frameDt;
      if (host.scoreboardTimer <= 0) {
        host.drawBoardsFor(sim, host.teamsForDemo());
        host.scoreboardTimer = 4;
      }
      // Spectator scorebug + clean oval map + one deduped context line (#1032).
      // Manual bridge views (wing/behind/aerial/tactical) share the clean HUD
      // with their own camera so their pixels genuinely differ from broadcast.
      host.hud.updateSpectator(frameDt, st, host.teamsForDemo().home.name, host.teamsForDemo().away.name, card ? spectatorPhaseLabel(st) : line);
      host.hud.drawRadar(st, -1, true);
      host.hud.setBroadcastOverlay({ replayLabel: null, lowerThird: card, quarterSummary: null });
      host.updateSpectatorCutaway(sim);
      host.ballReadability.update(host.ballMesh, host.world.camera, host.world.renderer.domElement.clientHeight, true);
    };

    const api = {
      setup(cfgRaw: Record<string, unknown>): Record<string, unknown> {
        const parsed = buildRecordConfig(cfgRaw);
        if (!parsed.ok) return { ok: false, errors: parsed.errors };
        const cfg = parsed.config;

        for (const v of host.demoViews.values()) host.world.scene.remove(v.root);
        host.demoViews.clear();
        for (const v of host.views.values()) host.world.scene.remove(v.root);
        host.views.clear();
        host.sim = null;
        host.demoSim = null;
        host.motionProbe = new MotionProbe();
        host.phase = 'menu';
        // Menus stay hidden; TV scorebar + radar HUD are shown inside the unedited MP4.
        document.querySelectorAll('.screen').forEach((el) => el.classList.add('hidden'));
        for (const id of ['touch-ui', 'playerTag', 'hint', 'offscreen', 'offtarget', 'simDebug']) {
          document.getElementById(id)?.classList.add('hidden');
        }
        document.getElementById('callout')?.classList.remove('show');
        document.getElementById('subcallout')?.classList.remove('show');
        host.hud.show();
        host.hud.setSimDebug('');

        const teams = { home: { ...CLUBS[0] }, away: { ...CLUBS[1] } };
        // Shipped AFL_SETTINGS (including quarterSeconds; clock speed never altered).
        const sim = new MatchSim({ ...AFL_SETTINGS, difficulty: 'afl', seed: cfg.seed }, 'afl', 0);
        sim.attract = true;
        sim.start();
        host.demoSim = sim;

        const views = createPlayerViews(host.playerGltf!, sim.state, teams, host.motionAssets);
        host.demoViews = views;
        host.bringOfficials(host.teamsForDemo());
        for (const v of views.values()) host.world.scene.add(v.root);

        host.broadcast.setMode('broadcast');
        host.broadcast.view = cfg.cameraView;
        host.world.renderer.setPixelRatio(1);
        resizeViewport(host.world.camera, host.world.renderer, cfg.width, cfg.height);
        if (host.world.post) host.world.post.setSize(cfg.width, cfg.height);
        host.scoreboardTimer = 0;

        const gl = host.world.renderer.getContext();
        const dbg = gl.getExtension('WEBGL_debug_renderer_info');
        const rendererStr = String(dbg ? gl.getParameter(dbg.UNMASKED_RENDERER_WEBGL) : gl.getParameter(gl.RENDERER));
        const mode: 'software' | 'gpu' = /swiftshader|llvmpipe|softpipe|software/i.test(rendererStr) ? 'software' : 'gpu';

        active = {
          cfg, sim, ticksPerFrame: 60 / cfg.fps,
          simTicks: 0, capturedFrames: 0,
          simHash: new Sha256(), eventHash: new Sha256(),
          simLines: [], eventLines: [], frameLines: [],
          clockRunSec: 0, firstLiveTick: -1, onFieldTicksSum: 0,
          rendererStr, mode,
          lineState: createSpectatorLineState(teams.home.name, teams.away.name), lineText: '',
          cardState: createSpectatorCardState(teams.home.name, teams.away.name), card: null,
        };
        syncPresentation(sim, SPORTS_FIXED_DT, views);
        if (host.world.post) host.world.post.render(); else host.world.renderer.render(host.world.scene, host.world.camera);
        return {
          ok: true, seed: cfg.seed, fps: cfg.fps, ticksPerFrame: 60 / cfg.fps,
          targetTicks: cfg.targetTicks, width: cfg.width, height: cfg.height,
          cameraView: cfg.cameraView, renderer: rendererStr, mode,
          canvasWidth: host.world.renderer.domElement.width,
          canvasHeight: host.world.renderer.domElement.height,
          quarterSecondsSetting: sim.state.settings.quarterSeconds,
          teams: [teams.home.name, teams.away.name],
        };
      },

      /** Advance `ticksPerFrame` (or remaining) 60Hz sim ticks, folding traces per tick, then update view once. */
      advanceFrame(): Record<string, unknown> {
        if (!active) return { ok: false, error: 'recording bridge not set up' };
        const a = active;
        if (a.simTicks < a.cfg.targetTicks) {
          const nTicks = Math.min(a.ticksPerFrame, a.cfg.targetTicks - a.simTicks);
          const empty = emptyHumanIntent();
          for (let k = 0; k < nTicks; k++) {
            const prevClock = a.sim.state.clock.secondsRemaining;
            const prevQuarter = a.sim.state.clock.quarter;
            // MatchSim.update() drains and RETURNS this tick's MatchEvent[] (state.events is cleared inside update).
            host.watched.before(a.sim.state);
            const events = a.sim.update(SPORTS_FIXED_DT, empty);
            host.watched.after(a.sim.state, events, host.demoViews);
            host.crowdReacts(events);
            host.officials?.step(a.sim.state, a.sim.engine.restartIn, events, SPORTS_FIXED_DT);
            a.simTicks++;
            const s = a.sim.state;
            const clockNow = s.clock;
            if (a.firstLiveTick < 0 && s.phase === 'live') a.firstLiveTick = a.simTicks;
            a.onFieldTicksSum += s.players.reduce((acc, pl) => acc + (pl.onBench ? 0 : 1), 0);
            if (clockNow.quarter === prevQuarter && prevClock >= clockNow.secondsRemaining &&
                prevClock - clockNow.secondsRemaining < 1) {
              a.clockRunSec += prevClock - clockNow.secondsRemaining;
            }
            const g: [number, number] = [s.scores[0].goals, s.scores[1].goals];
            const bh: [number, number] = [s.scores[0].behinds, s.scores[1].behinds];
            const line = formatAussieTickLine(a.simTicks, s);
            a.simLines.push(line);
            a.simHash.update(line + '\n');
            for (const ev of events) {
              const eline = formatAussieEventLine(a.simTicks, ev, g, bh);
              a.eventLines.push(eline);
              a.eventHash.update(eline + '\n');
            }
            a.lineText = stepSpectatorLine(a.lineState, a.sim.state, events, SPORTS_FIXED_DT);
            a.card = stepSpectatorCard(a.cardState, a.sim.state, events, SPORTS_FIXED_DT);
          }
          const frameDt = nTicks * SPORTS_FIXED_DT;
          syncPresentation(a.sim, frameDt, host.demoViews, a.lineText, a.card);
          if (host.world.post) host.world.post.render(); else host.world.renderer.render(host.world.scene, host.world.camera);
          const st = a.sim.state;
          const b = st.ball;
          const cam = host.world.camera;
          a.capturedFrames++;
          // #1007 slice 4: capture-side visibility + camera-jump evidence per frame.
          const ballNdc = new THREE.Vector3(b.x, b.y, b.z).project(cam);
          const camDir = new THREE.Vector3();
          cam.getWorldDirection(camDir);
          const camToBall = Math.hypot(b.x - cam.position.x, b.y - cam.position.y, b.z - cam.position.z);
          const camTarget = [
            Number((cam.position.x + camDir.x * camToBall).toFixed(3)),
            Number((cam.position.y + camDir.y * camToBall).toFixed(3)),
            Number((cam.position.z + camDir.z * camToBall).toFixed(3)),
          ];
          let playersOnField = 0, playersVisible = 0;
          for (const p of st.players) {
            if (p.onBench) continue;
            playersOnField++;
            const ndc = new THREE.Vector3(p.x, 1 + (p.y ?? 0), p.z).project(cam);
            if (Number.isFinite(ndc.x) && Math.abs(ndc.z) <= 1 && Math.abs(ndc.x) <= 0.78 && Math.abs(ndc.y) <= 0.78) playersVisible++;
          }
          const rig = host.broadcast.diagnostics;
          a.frameLines.push(JSON.stringify({
            frame: a.capturedFrames - 1, tick: a.simTicks, simTime: Number((a.simTicks / 60).toFixed(6)),
            quarter: st.clock.quarter, clock: Number(st.clock.secondsRemaining.toFixed(3)), phase: st.phase,
            goals: [st.scores[0].goals, st.scores[1].goals],
            behinds: [st.scores[0].behinds, st.scores[1].behinds],
            ball: [Number(b.x.toFixed(3)), Number(b.y.toFixed(3)), Number(b.z.toFixed(3))],
            ballNdc: [Number(ballNdc.x.toFixed(4)), Number(ballNdc.y.toFixed(4)), Number(ballNdc.z.toFixed(4))],
            camPos: [Number(cam.position.x.toFixed(3)), Number(cam.position.y.toFixed(3)), Number(cam.position.z.toFixed(3))],
            camTarget,
            fovy: Number(cam.fov.toFixed(3)),
            playersOnField, playersVisible,
            camera: {
              landingVisible: !!rig.landingVisible,
              contextVisible: rig.contextVisible | 0,
              contextPlayers: rig.contextPlayers | 0,
              emergencyCorrections: rig.emergencyCorrections | 0,
              playerExcluded: !!rig.playerExcluded,
            },
            view: host.broadcast.view,
            motion: host.motionProbe.snapshot(),
          }));
        }
        return {
          ok: true, simTicks: a.simTicks, targetTicks: a.cfg.targetTicks,
          capturedFrames: a.capturedFrames, ticksPerFrame: a.ticksPerFrame,
          done: a.simTicks >= a.cfg.targetTicks,
        };
      },

      finish(): Record<string, unknown> {
        if (!active) return { ok: false, error: 'recording bridge not set up' };
        const a = active;
        const st = a.sim.state;
        const onField = st.players.filter(p => !p.onBench).length;
        return {
          ok: true, seed: a.cfg.seed, fps: a.cfg.fps, width: a.cfg.width, height: a.cfg.height,
          cameraView: a.cfg.cameraView,
          simTicks: a.simTicks, requestedSimTicks: a.cfg.targetTicks, capturedFrames: a.capturedFrames,
          ticksPerFrame: a.ticksPerFrame, simTraceSha256: a.simHash.hex(), eventTraceSha256: a.eventHash.hex(),
          simTraceText: a.simLines.length ? a.simLines.join('\n') + '\n' : '',
          eventTraceText: a.eventLines.length ? a.eventLines.join('\n') + '\n' : '',
          frameTraceText: a.frameLines.length ? a.frameLines.join('\n') + '\n' : '',
          matchClockRunningSeconds: Number(a.clockRunSec.toFixed(4)),
          firstLiveTick: a.firstLiveTick,
          meanOnFieldPlayers: a.simTicks > 0 ? a.onFieldTicksSum / a.simTicks : 0,
          quarter: st.clock.quarter, clockSecondsRemaining: Number(st.clock.secondsRemaining.toFixed(3)),
          onFieldCount: onField, phase: st.phase, phaseScoreHome: st.scores[0], phaseScoreAway: st.scores[1],
          quarterSecondsSetting: st.settings.quarterSeconds,
          teams: [host.teamsForDemo().home.name, host.teamsForDemo().away.name],
          motionProbe: host.motionProbe.snapshot(),
          renderer: a.rendererStr, mode: a.mode, traceHashScopeNote: TRACE_HASH_SCOPE_NOTE,
        };
      },
    };
    (window as unknown as Record<string, unknown>).__matchRecording = api;
  }

  // -------------------------------------------------------- attract mode

  private startAttract(): void {
    for (const v of this.demoViews.values()) this.world.scene.remove(v.root);
    this.demoViews.clear();
    const seed = AB_MODE ? 0x5eed5eed : 0xA77AC701;
    const sim = new MatchSim(
      { ...AFL_SETTINGS, quarterSeconds: 300, difficulty: 'afl', seed },
      'afl',
      0
    );
    sim.attract = true;
    sim.start();
    this.demoSim = sim;
    this.demoAccum = 0;
    this.demoTime = 0;
    this.menuCamT = 0;
    this.spectatorLine = null;
    this.spectatorLineText = '';
    this.spectatorCard = null;
    this.spectatorCardView = null;
    this.spectatorHudOn = false;
    this.demoViews = createPlayerViews(
      this.playerGltf!, sim.state,
      { home: { ...CLUBS[0] }, away: { ...CLUBS[1] } },
      this.motionAssets
    );
    for (const v of this.demoViews.values()) this.world.scene.add(v.root);
    this.bringOfficials(this.teamsForDemo());
  }

  /** Umpires and bench staff for the match about to be shown. Fixed captures stay as they were framed. */
  private bringOfficials(teams: Teams): void {
    const worn = (t: Teams['home']) => [t.primary, t.secondary];
    this.world.crowd?.wear(worn(teams.home), worn(teams.away));
    this.officials ??= new Officials(this.world.scene);
    if (AB_MATCH) this.officials.end();
    else this.officials.begin(this.playerGltf!, this.motionAssets, this.lodQuality !== 'performance');
  }

  /** Run the AI-vs-AI match behind the menu and sweep broadcast cameras over it. */
  private stepAttract(dt: number): void {
    const sim = this.demoSim;
    if (!sim) return;
    const empty = emptyHumanIntent();
    const budget = sportsSimFrame(this.demoAccum, dt, false);
    this.demoAccum = budget.accumulator;
    this.noteSimOverload(budget.droppedSteps, budget.droppedSeconds, sportsSimOverloadLine(budget));
    for (let i = 0; i < budget.steps; i++) {
      this.watched.before(sim.state);
      const events = sim.update(SPORTS_FIXED_DT, empty);
      this.watched.after(sim.state, events, this.demoViews);
        this.crowdReacts(events);
      this.officials?.step(sim.state, sim.engine.restartIn, events, SPORTS_FIXED_DT);
    }
    this.demoTime += dt;
    if (sim.state.phase === 'matchEnd' || this.demoTime > 110) {
      this.startAttract();
      return;
    }
    // cinematic sweep: broadcast → aerial → wing, 9 s each
    this.menuCamT = AB_MANUAL ? this.captureTick / 60 : this.menuCamT + dt;
    const CYCLE: Array<'broadcast' | 'aerial' | 'wing'> = ['broadcast', 'aerial', 'wing'];
    this.broadcast.view = CYCLE[Math.floor(this.menuCamT / 9) % CYCLE.length];
    const b = sim.state.ball;
    syncPlayerViews(this.demoViews, sim.state, dt, false, -1, false, undefined, undefined, this.world.camera, LOD_DISTANCES[this.lodQuality], 0, this.demoAccum);
    this.watched.drawBall(this.ballMesh, this.ballReadability, sim.state, this.demoViews, dt);
    this.carryBallOn(sim.state.ball, this.demoAccum);
    this.officials?.draw(dt, this.ballMesh, this.world.camera, LOD_DISTANCES[this.lodQuality], this.demoAccum);
    const drawn = this.ballMesh.position;
    this.ballShadow.position.set(drawn.x, 0.022, drawn.z);
    const air = Math.max(0, drawn.y - 0.11);
    this.ballShadow.material.opacity = Math.max(0.06, 0.5 - air * 0.045);
    this.ballShadow.scale.setScalar(1 + air * 0.08);
    this.broadcast.update(dt, sim.state, null);
    this.world.update(dt, b);
    this.scoreboardTimer -= dt;
    if (this.scoreboardTimer <= 0) {
      this.drawBoardsFor(sim, this.teamsForDemo());
      this.scoreboardTimer = 4;
    }
  }

  /** Live-match spectator demo (#1032): default AI-vs-AI presentation.
    * Stadium fly-around is only `?attract=1`, the Stadium Attract menu item,
    * or the locked manual attract capture. */
  private spectatorDemoActive(): boolean {
    if (this.phase !== 'menu' || RECORD_MATCH_MODE || AB_MATCH) return false;
    return demoPresentationMode({
      attractQuery: this.spectatorMenuAttract,
      abManualAttractCapture: AB_MANUAL && !AB_MATCH && !RECORD_MATCH_MODE,
    }) === 'spectator';
  }

  /** Hide the title and watch the live AI-vs-AI match, or the explicit stadium fly-around. */
  private startWatchDemo(attract: boolean): void {
    this.watchingDemo = true;
    this.spectatorMenuAttract = attract;
    this.menus.hideAll();
    if (!this.demoSim) this.startAttract();
    if (!attract) {
      this.hud.show();
      this.spectatorHudOn = true;
    } else {
      this.hud.hide();
      this.spectatorHudOn = false;
    }
  }

  private updateSpectatorCutaway(sim: MatchSim): void {
    if (!this.stadiumCutaway || (AB_MODE && AB_PARAMS?.get('cutaway') === 'off')) return;
    const b = sim.state.ball;
    const anchor = spectatorAnchor(sim.state);
    const targets = [{ x: b.x, y: b.y, z: b.z }];
    if (Math.abs(anchor.x - b.x) > 0.01 || Math.abs(anchor.z - b.z) > 0.01) {
      targets.push({ x: anchor.x, y: 0.5, z: anchor.z });
    }
    this.stadiumCutawayMeshes = this.stadiumCutaway(this.world.camera, targets);
  }

  private stepSpectator(dt: number): void {
    const sim = this.demoSim;
    if (!sim) return;
    if (!this.spectatorLine) {
      const teams = this.teamsForDemo();
      this.spectatorLine = createSpectatorLineState(teams.home.name, teams.away.name);
      this.spectatorLineText = '';
      this.spectatorCard = createSpectatorCardState(teams.home.name, teams.away.name);
      this.spectatorCardView = null;
    }
    const showHud = this.watchingDemo || AB_MODE;
    if (showHud && !this.spectatorHudOn) {
      this.hud.show();
      this.spectatorHudOn = true;
    }
    const empty = emptyHumanIntent();
    const budget = sportsSimFrame(this.demoAccum, dt, false);
    this.demoAccum = budget.accumulator;
    this.noteSimOverload(budget.droppedSteps, budget.droppedSeconds, sportsSimOverloadLine(budget));
    if (budget.steps > 0) {
      for (let i = 0; i < budget.steps; i++) {
        this.watched.before(sim.state);
        const events = sim.update(SPORTS_FIXED_DT, empty);
        this.watched.after(sim.state, events, this.demoViews);
        this.crowdReacts(events);
        this.officials?.step(sim.state, sim.engine.restartIn, events, SPORTS_FIXED_DT);
        this.spectatorLineText = stepSpectatorLine(this.spectatorLine, sim.state, events, SPORTS_FIXED_DT);
        if (this.spectatorCard) this.spectatorCardView = stepSpectatorCard(this.spectatorCard, sim.state, events, SPORTS_FIXED_DT);
      }
    } else {
      this.spectatorLineText = stepSpectatorLine(this.spectatorLine, sim.state, [], dt);
      if (this.spectatorCard) this.spectatorCardView = stepSpectatorCard(this.spectatorCard, sim.state, [], dt);
    }
    this.demoTime += dt;
    if (sim.state.phase === 'matchEnd') {
      this.startAttract();
      return;
    }
    const st = sim.state;
    const b = st.ball;
    syncPlayerViews(this.demoViews, st, dt, false, -1, false, undefined, undefined, this.world.camera, LOD_DISTANCES[this.lodQuality], 0, this.demoAccum);
    this.watched.drawBall(this.ballMesh, this.ballReadability, sim.state, this.demoViews, dt);
    this.carryBallOn(sim.state.ball, this.demoAccum);
    this.officials?.draw(dt, this.ballMesh, this.world.camera, LOD_DISTANCES[this.lodQuality], this.demoAccum);
    const drawn = this.ballMesh.position;
    this.ballShadow.position.set(drawn.x, 0.022, drawn.z);
    const air = Math.max(0, drawn.y - 0.11);
    this.ballShadow.material.opacity = Math.max(0.06, 0.5 - air * 0.045);
    this.ballShadow.scale.setScalar(1 + air * 0.08);
    this.broadcast.updateSpectator(dt, st, this.spectatorPref);
    this.world.update(dt, b);
    this.scoreboardTimer -= dt;
    if (this.scoreboardTimer <= 0) {
      this.drawBoardsFor(sim, this.teamsForDemo());
      this.scoreboardTimer = 2;
    }
    if (showHud) {
      const teams = this.teamsForDemo();
      const shownLine = this.spectatorCardView ? spectatorPhaseLabel(st) : this.spectatorLineText;
      this.hud.updateSpectator(dt, st, teams.home.name, teams.away.name, shownLine);
      this.hud.drawRadar(st, -1, true);
      this.hud.setBroadcastOverlay({ replayLabel: null, lowerThird: this.spectatorCardView, quarterSummary: null });
    }
    this.updateSpectatorCutaway(sim);
  }

  private teamsForDemo(): Teams {
    return { home: { ...CLUBS[0] }, away: { ...CLUBS[1] } };
  }

  /** Scoreboards with an explicit match — used by the attract demo. */
  private drawBoardsFor(sim: MatchSim, teams: Teams): void {
    const s = sim.state;
    for (const screen of this.world.screens) {
      drawScoreboard(
        screen,
        teams.home.name,
        teams.away.name,
        scoreString(s.scores[0]),
        scoreString(s.scores[1]),
        s.clock.quarter,
        `${Math.floor(s.clock.secondsRemaining / 60)}:${String(Math.floor(s.clock.secondsRemaining % 60)).padStart(2, '0')}`
      );
    }
    updateLedScorebug(
      this.world.led,
      teams.home.name,
      teams.away.name,
      scoreString(s.scores[0]),
      scoreString(s.scores[1]),
      s.clock.quarter,
      `Q${s.clock.quarter} ${Math.floor(s.clock.secondsRemaining / 60)}:${String(Math.floor(s.clock.secondsRemaining % 60)).padStart(2, '0')}`
    );
  }

  /** White ring that shrinks around whichever player control just moved to. */
  private updateSwitchFlash(sim: MatchSim, dt: number): void {
    if (sim.switchCount !== this.lastSwitchCount) {
      this.lastSwitchCount = sim.switchCount;
      this.switchFlashT = SWITCH_FLASH_TIME;
      this.switchFlashId = sim.controlledId;
    }
    if (this.switchFlashT > 0) this.switchFlashT = Math.max(0, this.switchFlashT - dt);
  }

  /** Edge arrow that points at your player when he leaves the frame. */
  private updateOffscreenArrow(p: PlayerState | null, id: 'offscreen' | 'offtarget' = 'offscreen', label = `#${p?.number}`): void {
    const el = document.getElementById(id);
    if (!el) return;
    if (!p) {
      el.classList.add('hidden');
      return;
    }
    const cam = this.world.camera;
    const v = new THREE.Vector3(p.x, 1.6, p.z);
    v.project(cam);
    const W = window.innerWidth;
    const H = window.innerHeight;
    const behind = v.z > 1;
    const margin = 60;
    const sx = behind ? -v.x : v.x;
    const sy = behind ? v.y : -v.y;
    const len = Math.hypot(sx, sy) || 1;
    const dx = sx / len;
    const dy = sy / len;
    const onScreen =
      !behind &&
      ((v.x * 0.5 + 0.5) * W) >= margin &&
      ((v.x * 0.5 + 0.5) * W) <= W - margin &&
      ((-v.y * 0.5 + 0.5) * H) >= margin &&
      ((-v.y * 0.5 + 0.5) * H) <= H - margin;
    if (onScreen) {
      el.classList.add('hidden');
      return;
    }
    const tx = dx >= 0.001 ? (W - margin - W / 2) / dx : dx <= -0.001 ? (margin - W / 2) / dx : Infinity;
    const ty = dy >= 0.001 ? (H - margin - H / 2) / dy : dy <= -0.001 ? (margin - H / 2) / dy : Infinity;
    const t = Math.min(tx, ty);
    el.style.left = `${W / 2 + dx * t}px`;
    el.style.top = `${H / 2 + dy * t}px`;
    const arrow = document.getElementById(`${id}Arrow`);
    if (arrow) arrow.style.transform = `rotate(${Math.atan2(dy, dx) + Math.PI / 2}rad)`;
    const num = document.getElementById(`${id}Num`);
    if (num) num.textContent = label;
    el.classList.remove('hidden');
  }

  // ------------------------------------------------------- gamepad in menus

  /** A line in the Controls screen showing whether a pad is seen (Windows often needs one button press first). */
  private updateGamepadStatus(): void {
    const el = document.getElementById('gamepad-status');
    if (!el) return;
    const pads = this.input.connectedPads();
    if (pads.length > 0) {
      el.textContent = `● Controller detected: ${pads[0].id}`;
      el.classList.add('ok');
    } else {
      el.textContent = 'No controller detected — press any button on your gamepad, then re-open this screen';
      el.classList.remove('ok');
    }
  }

  /** Everything on a screen that can be chosen, settings as well as buttons. */
  private menuButtons(screen: HTMLElement): HTMLElement[] {
    return Array.from(screen.querySelectorAll<HTMLElement>('button, select, input[type=checkbox]'))
      .filter((b) => !(b as HTMLButtonElement).disabled && b.offsetParent !== null);
  }

  /** Activate the focused menu button, or A=select / B=back / Start=resume semantics for gamepads. */
  private updateMenuInput(frame: InputFrame): void {
    const cur = this.menus.current;
    if (cur === 'loading') return;
    const screen = document.getElementById(`screen-${cur}`);
    if (!screen || screen.classList.contains('hidden')) return;

    if (this.rebinding) return; // the next key is a new binding, not a menu choice
    if (this.menuFocusedScreen !== cur) {
      this.menuFocusedScreen = cur;
      this.menuNavDir = 0;
      // drop focus rings left behind on previously-shown screens
      document.querySelectorAll('.screen .focused').forEach((el) => el.classList.remove('focused'));
      const buttons = this.menuButtons(screen);
      const primary = buttons.findIndex((b) => b.classList.contains('primary'));
      this.menuFocusIndex = primary >= 0 ? primary : 0;
    }

    const buttons = this.menuButtons(screen);
    if (buttons.length === 0) return;
    this.menuFocusIndex = Math.min(this.menuFocusIndex, buttons.length - 1);

    // vertical navigation (arrows / W,S / d-pad / left stick), edge-triggered
    const nav = Math.abs(frame.moveZ) > 0.5 ? Math.sign(frame.moveZ) : 0;
    if (nav !== 0 && this.menuNavDir === 0) {
      this.menuFocusIndex = (this.menuFocusIndex + nav + buttons.length) % buttons.length;
    }
    this.menuNavDir = nav;

    // left and right change the setting that has the focus
    const side = Math.abs(frame.moveX) > 0.5 && nav === 0 ? Math.sign(frame.moveX) : 0;
    const on = buttons[this.menuFocusIndex];
    if (side !== 0 && this.menuSideDir === 0 && on instanceof HTMLSelectElement) {
      on.selectedIndex = (on.selectedIndex + side + on.options.length) % on.options.length;
      on.dispatchEvent(new Event('change', { bubbles: true }));
    }
    this.menuSideDir = side;

    for (let i = 0; i < buttons.length; i++) {
      buttons[i].classList.toggle('focused', i === this.menuFocusIndex);
    }
    if (nav !== 0) on?.scrollIntoView({ block: 'nearest' });

    // A / Cross is the 'kick' action and B / Circle is 'handball' — inside a
    // menu they mean select / back instead. Both rising edges (plus Enter and
    // Back/Select) activate accordingly.
    const confirmNow = frame.confirm || frame.kickHeld;
    const confirmEdge = confirmNow && !this.menuConfirmDown;
    this.menuConfirmDown = confirmNow;
    const backNow = frame.back || frame.handball;
    const backEdge = backNow && !this.menuBackDown;
    this.menuBackDown = backNow;

    if (confirmEdge) {
      buttons[this.menuFocusIndex]?.click();
      return;
    }
    if (frame.pause && cur === 'pause') {
      this.resume();
      return;
    }
    if (backEdge) {
      const back =
        cur === 'settings' ? 'btn-settings-back'
        : cur === 'controls' ? 'btn-controls-back'
        : cur === 'season' ? 'btn-season-back'
        : cur === 'pause' ? 'btn-resume'
        : cur === 'end' ? 'btn-end-menu'
        : null;
      if (back) document.getElementById(back)?.click();
    }
  }

  /** Chosen on the settings screen; captures and timing runs keep to real time. */
  private get speed(): number {
    return AB_MATCH || LIVE_TIMING ? 1 : gameSpeed((document.getElementById('sel-speed') as HTMLSelectElement | null)?.value);
  }

  /** Draw a loose ball as far on as the players are drawn. */
  private carryBallOn(b: { mode: string; vx: number; vy: number; vz: number }, ahead: number): void {
    if (b.mode !== 'loose') return;
    this.ballMesh.position.x += b.vx * ahead;
    this.ballMesh.position.y = Math.max(0.1, this.ballMesh.position.y + b.vy * ahead);
    this.ballMesh.position.z += b.vz * ahead;
  }

  /** Back to live play: nobody carries on with a move from the replay. */
  private endReplay(): void {
    this.replayDirector.stop();
    for (const v of this.views.values()) v.motion?.follow(null);
    this.officials?.release();
  }

  private noteSimOverload(droppedSteps: number, droppedSeconds: number, line: string | null): void {
    if (droppedSteps <= 0) return;
    this.simDroppedSteps += droppedSteps;
    this.simDroppedSeconds += droppedSeconds;
    if (line) console.warn(line);
    // A developer's note: on screen only when asked for, always in the console.
    if (AB_PARAMS?.has('debug')) this.hud.setSimDebug(`sim drop ${this.simDroppedSteps} ticks (${this.simDroppedSeconds.toFixed(2)}s)`);
  }

  pause(): void {
    if (this.phase !== 'playing') return;
    this.phase = 'paused';
    this.menus.show('pause');
  }

  resume(): void {
    if (this.phase !== 'paused') return;
    this.phase = 'playing';
    this.menus.hideAll();
    this.audio.resume();
    this.dropResumeDt = true;
  }

  quitToMenu(): void {
    this.phase = 'menu';
    this.sim = null;
    for (const v of this.views.values()) this.world.scene.remove(v.root);
    this.views.clear();
    this.hud.hide();
    this.watchingDemo = false;
    this.spectatorMenuAttract = AB_PARAMS?.get('attract') === '1';
    this.startAttract();
    this.menus.show('title');
  }

  // ------------------------------------------------------------------ loop

  private frame(now: number): void {
    requestAnimationFrame((t) => this.frame(t));
    // Manual capture owns rendering after the initial readiness frame. The RAF
    // loop must not keep rasterising unchanged multi-million-triangle scenes
    // between explicit capture requests on software renderers.
    if (AB_MANUAL && this.capturePresentationReady) return;
    const timing = LIVE_TIMING && this.phase === 'playing' && this.timingSamples.length < TIMING_FRAMES
      ? { update: 0, pose: 0, renderSubmit: 0, frameWork: 0, rafInterval: now - this.lastTime } : undefined;
    const frameStart = timing ? performance.now() : 0;
    let wallDt = Math.max(1e-4, (now - this.lastTime) / 1000);
    if (this.dropResumeDt) {
      wallDt = SPORTS_FIXED_DT;
      this.dropResumeDt = false;
    }
    // AB capture feeds a fixed 30 Hz frame clock through the same 60 Hz budget.
    const dt = AB_MATCH ? 1 / 30 : wallDt;
    this.lastTime = now;

    if (this.phase === 'playing' && this.sim) {
      if (!AB_MANUAL) this.stepMatch(dt * this.speed, timing);
    } else {
      // menu-like phase: controller/keyboard navigation for the visible screen
      const menuFrame = this.input.poll(0);
      if (this.watchingDemo && (menuFrame.pause || menuFrame.back)) {
        this.quitToMenu();
      } else {
        if (this.spectatorDemoActive() && menuFrame.camera) {
          this.spectatorPref = nextSpectatorPref(this.spectatorPref);
        }
        this.updateMenuInput(menuFrame);
      }
    }
    if (this.phase === 'menu' && !AB_MANUAL) {
      if (this.spectatorDemoActive()) this.stepSpectator(dt * this.speed);
      else this.stepAttract(dt * this.speed);
    }

    this.ballReadability.update(this.ballMesh, this.world.camera,
      this.world.renderer.domElement.clientHeight, this.phase === 'playing' || this.phase === 'menu');
    if (!this.spectatorDemoActive()) this.updateStadiumCutaway();
    const renderStart = timing ? performance.now() : 0;
    if (this.world.post) this.world.post.render(); else this.world.renderer.render(this.world.scene, this.world.camera);
    if (this.gpuHarness) {
      this.gpuHarness.tier = this.lodQuality;
      this.gpuHarness.record(wallDt * 1000, this.world.renderer);
      this.gpuHarness.maybeLog(now, this.world.renderer, LOD_DISTANCES[this.lodQuality], false);
    }
    if (timing && this.phase === 'playing' && this.sim) {
      const end = performance.now();
      timing.renderSubmit = end - renderStart;
      timing.frameWork = end - frameStart;
      const players = this.sim.state.players.filter(player => !player.onBench).length;
      if (players !== 36) throw new Error(`Live timing requires 36 on-field players, got ${players}`);
      if (++this.timingFrames > TIMING_WARMUP) this.timingSamples.push(timing);
      Object.assign(window, { __liveTimingProgress: {
        frames: this.timingFrames, warmup: TIMING_WARMUP,
        samples: this.timingSamples.length, expectedSamples: TIMING_FRAMES,
        players, asset: this.timingAsset,
      } });
      if (this.timingSamples.length === TIMING_FRAMES) {
        const canvas = this.world.renderer.domElement;
        Object.assign(window, { __liveTiming: {
          schema: 'afl-live-timing-v1', settings: this.settings, players, asset: this.timingAsset,
          resolution: [canvas.width, canvas.height], lod: this.lodQuality, warmup: TIMING_WARMUP,
          gpuMs: null, ms: summarizeTiming(this.timingSamples), samples: this.timingSamples,
        } });
      }
    }
    if (AB_MODE) Object.assign(window, { __captureReady: true });
    if (AB_MANUAL) this.capturePresentationReady = true;
    if (AB_MODE) {
      this.fpsEma += ((1 / wallDt) - this.fpsEma) * 0.05;
      this.abFrameTimes.push(wallDt);
      if (this.abFrameTimes.length > 240) this.abFrameTimes.shift();
      // camera visibility: is the ball / your man inside the safe NDC box?
      {
        const camSim = this.sim ?? this.demoSim;
        const camBall = camSim?.state.ball ?? null;
        if (camBall && this.broadcast.mode !== 'celebration') {
          const cam = this.world.camera;
          const ndcOf = (x: number, y: number, z: number) => {
            const v = new THREE.Vector3(x, y, z).project(cam);
            return Number.isFinite(v.x) && Number.isFinite(v.y) && v.z >= -1 && v.z <= 1 ? v : null;
          };
          this.abCamFrames++;
          const bn = ndcOf(camBall.x, Math.max(camBall.y, 0.15), camBall.z);
          if (bn && Math.abs(bn.x) <= 0.78 && Math.abs(bn.y) <= 0.78) this.abCamBallIn++;
          if (bn) this.abCamBallMax = Math.max(this.abCamBallMax, Math.abs(bn.x), Math.abs(bn.y));
          else {
            // A depth-invalid/nonfinite projection must not look like perfect
            // centring (max=0). Keep the failure and its first pose per window.
            if (this.abCamBallMax !== 999) console.log(`AB_CAM_INVALID ${JSON.stringify({
              phase: this.phase, mode: this.broadcast.mode, view: this.broadcast.view,
              ball: [camBall.x, camBall.y, camBall.z], camera: cam.position.toArray(),
              rotation: cam.quaternion.toArray(), fov: cam.fov, aspect: cam.aspect,
              near: cam.near, far: cam.far,
              ndc: new THREE.Vector3(camBall.x, Math.max(camBall.y, 0.15), camBall.z).project(cam).toArray(),
            })}`);
            this.abCamBallMax = 999;
          }
          if (this.phase === 'playing' && this.sim) {
            const cp = this.sim.controlled();
            if (cp) {
              const pn = ndcOf(cp.x, 1.0 + (cp.y ?? 0), cp.z);
              this.abCamPlayerFrames++;
              if (pn && Math.abs(pn.x) <= 0.78 && Math.abs(pn.y) <= 0.78) this.abCamPlayerIn++;
              if (pn) this.abCamPlayerMax = Math.max(this.abCamPlayerMax, Math.abs(pn.x), Math.abs(pn.y));
            }
          }
        }
        if (now - this.abCamLastLog > 2000 && this.abCamFrames > 0) {
          const pct = (n: number, d: number) => ((100 * n) / Math.max(1, d)).toFixed(1);
          console.log(
            `AB_CAMSTAT frames=${this.abCamFrames} ball_in=${pct(this.abCamBallIn, this.abCamFrames)} ` +
              `player_in=${this.abCamPlayerFrames > 0 ? pct(this.abCamPlayerIn, this.abCamPlayerFrames) : 'na'} ` +
              `ball_max_ndc=${this.abCamBallMax.toFixed(2)} ` +
              `player_max_ndc=${this.abCamPlayerFrames > 0 ? this.abCamPlayerMax.toFixed(2) : 'na'}`
          );
          this.abCamFrames = 0;
          this.abCamBallIn = 0;
          this.abCamPlayerIn = 0;
          this.abCamPlayerFrames = 0;
          this.abCamBallMax = 0;
          this.abCamPlayerMax = 0;
          this.abCamLastLog = now;
          console.log(`AB_PLAY ${JSON.stringify({ tick: this.captureTick,
            ballMinorPixels: +this.ballReadability.minorPixels.toFixed(2),
            camera: this.broadcast.diagnostics, sim: this.sim?.diagnostics ?? null })}`);
        }
      }
      if (now - this.abLastLog > 2000 && this.abFrameTimes.length >= 20) {
        const info = this.world.renderer.info;
        const sorted = [...this.abFrameTimes].sort((a, b) => a - b);
        const pct = (q: number) => sorted[Math.min(sorted.length - 1, Math.floor(q * sorted.length))] * 1000;
        console.log(
          `AB_STATS fps=${this.fpsEma.toFixed(1)} p50_ms=${pct(0.5).toFixed(1)} p95_ms=${pct(0.95).toFixed(1)} tris=${info.render.triangles} calls=${info.render.calls} textures=${info.memory.textures} geometries=${info.memory.geometries} lod=${this.lodQuality}`
        );
        this.abFrameTimes.length = 0;
        this.abLastLog = now;
      }
    }
    this.audio.settle(dt);
  }

  private stepMatch(dt: number, timing?: TimingSample): void {
    const sim = this.sim!;
    const frame = this.input.poll(0);

    if (this.replayDirector.active) {
      if (frame.pause || frame.kickReleased || frame.replay || frame.confirm) {
        this.endReplay();
        this.hud.setBroadcastOverlay({
          replayLabel: null,
          lowerThird: this.broadcastDirector.lowerThird,
          quarterSummary: this.broadcastDirector.quarterSummary,
        });
      } else {
        const rep = this.replayDirector.step(dt);
        if (!rep || rep.finished) {
          this.endReplay();
          this.hud.setBroadcastOverlay({
            replayLabel: null,
            lowerThird: this.broadcastDirector.lowerThird,
            quarterSummary: this.broadcastDirector.quarterSummary,
          });
        } else {
          const replaySpeedDt = dt * this.replayDirector.playbackSpeed;
          syncReplayPlayerViews(
            this.views, rep.frame, replaySpeedDt,
            this.world.camera, LOD_DISTANCES[this.lodQuality]
          );
          this.officials?.drawReplay(rep.frame, replaySpeedDt, this.world.camera, LOD_DISTANCES[this.lodQuality]);
          this.hud.clearCallouts();
          const repHolder = rep.frame.ball.mode === 'held' && rep.frame.ball.holderId !== null
            ? rep.frame.players.find(p => p.id === rep.frame.ball.holderId) ?? null
            : null;
          const repHand = repHolder
            ? getPlayerContactBoneWorldPos(this.views.get(repHolder.id), 'carry')
            : null;
          this.ballReadability.updateTransform(this.ballMesh, rep.frame.ball, replaySpeedDt, repHolder, repHand);
          this.ballShadow.position.set(this.ballMesh.position.x, 0.022, this.ballMesh.position.z);
          const pose = this.replayDirector.computeCameraPose(rep.frame, rep.cutIndex, rep.elapsed);
          this.broadcast.applyReplayPose(pose.pos, pose.target, pose.fovy);
          this.world.update(replaySpeedDt, rep.frame.ball);
          this.hud.setBroadcastOverlay({
            replayLabel: `INSTANT REPLAY [${rep.cutName}] · Space to skip`,
            lowerThird: this.broadcastDirector.lowerThird,
            quarterSummary: this.broadcastDirector.quarterSummary,
          });
          return;
        }
      }
    }

    if (frame.pause) {
      this.pause();
      return;
    }
    if (frame.camera) {
      this.userCameraOverride = true;
      this.hud.callout(`CAMERA: ${this.broadcast.cycleView()}`, '', '#cfe3ff');
    }
    if (frame.replay && !AB_MATCH) {
      if (this.replayDirector.start(this.replayBuffer, 3.5, 60)) return;
    }
    if (frame.toggleMarkers) {
      this.showMarkers = !this.showMarkers;
      this.hud.callout(this.showMarkers ? 'PLAYER MARKERS: ON' : 'PLAYER MARKERS: OFF', '', '#cfe3ff');
    }

    if ((frame.kickReleased || frame.confirm) && (sim.state.celebration?.t ?? 0) > 1) {
      sim.engine.cutCelebration();
      this.replayDirector.cancelPending();
      this.celebrationTimer = 0;
      this.broadcast.setMode('broadcast');
    }

    const prevBallMode = sim.state.ball.mode;
    const prevBallY = sim.state.ball.y;
    const prevVisualPos = {
      x: this.ballMesh.position.x,
      y: this.ballMesh.position.y,
      z: this.ballMesh.position.z,
    };
    this.prevBallY = prevBallY;
    const intent = toHumanIntent(frame);
    // On a fast screen some frames have no match step in them. A press waits for the next one that does.
    if (this.waiting) {
      for (const k of PRESSES) intent[k] ||= this.waiting[k];
      this.waiting = null;
    }
    const budget = sportsSimFrame(this.accum, dt, false);
    this.accum = budget.accumulator;
    this.noteSimOverload(budget.droppedSteps, budget.droppedSeconds, sportsSimOverloadLine(budget));
    if (budget.steps === 0 && PRESSES.some((k) => intent[k])) this.waiting = intent;
    const stepEvents: MatchEvent[] = [];
    const drawn = { move: (id: number) => this.views.get(id)?.motion?.shown ?? null, officials: this.officials?.snapshot() ?? [] };
    for (let i = 0; i < budget.steps; i++) {
      const sub: HumanIntent = {
        ...intent,
        kickReleased: i === 0 ? intent.kickReleased : false,
        handball: i === 0 ? intent.handball : false,
        switchPlayer: i === 0 ? intent.switchPlayer : false,
        bounce: i === 0 ? intent.bounce : false,
      };
      const updateStart = timing ? performance.now() : 0;
      if (sim.state.ball.mode === 'held') this.prevHolderId = sim.state.ball.holderId;
      const events = sim.update(SPORTS_FIXED_DT, AB_MATCH ? (isPressureFixture(AB_FIXTURE) ? pressureIntent(AB_FIXTURE, this.captureTick++) : isAerialFixture(AB_FIXTURE) || isBallFixture(AB_FIXTURE) ? (this.captureTick++, emptyHumanIntent()) : captureIntent(this.captureTick++)) : sub);
      if (timing) timing.update += performance.now() - updateStart;
      if (!AB_MATCH) this.replayBuffer.push(sim.state, drawn);
      if (AB_MATCH) {
        for (const e of events) this.captureEvents.push({ tick: this.captureTick, type: e.type, playerId: e.playerId, text: e.text });
        this.captureEvents = this.captureEvents.slice(-128);
      }
      stepEvents.push(...events);
      this.practice?.step(events, sub.tackle, SPORTS_FIXED_DT);
      this.officials?.step(sim.state, sim.engine.restartIn, events, SPORTS_FIXED_DT);
      this.handleEvents(events);
    }
    if (
      prevBallMode !== 'held' &&
      sim.state.ball.mode === 'held' &&
      sim.state.ball.holderId !== null &&
      this.pendingContact?.kind !== 'catch'
    ) {
      if (prevBallY < 1.15) {
        const pickupView = this.views.get(sim.state.ball.holderId);
        if (pickupView) triggerOneShot(pickupView, 'pickup');
      }
      this.pendingContact = { playerId: sim.state.ball.holderId, kind: 'pickup' };
    }

    if (this.practice?.news) {
      const well = this.practice.news === 'WELL DONE';
      this.hud.callout(this.practice.news, '', well ? '#ffd23f' : '#cfe3ff');
      if (well) this.audio.cheer(0.6);
      this.practice.news = null;
    }
    const directorOut = this.broadcastDirector.update(dt, stepEvents, sim.state, {
      homeName: this.teams.home.name,
      awayName: this.teams.away.name,
    });
    if (directorOut.queueReplay && !AB_MATCH && !this.practice) {
      this.replayDirector.queueAuto(GOAL_CELEBRATION_S - 0.5, 0.95);
    }
    if (!AB_MATCH && this.replayDirector.tickPending(dt, this.replayBuffer)) {
      if (this.replayDirector.start(this.replayBuffer, 3.5, 60)) return;
    }

    // celebration camera, TV director cuts & one-shot handling
    if (this.celebrationTimer > 0) {
      this.celebrationTimer -= dt;
      if (this.celebrationTimer <= 0) {
        this.broadcast.setMode('broadcast');
      }
    } else if (sim.shotOn) {
      this.broadcast.setMode('setShot');
    } else if (this.broadcast.mode !== 'celebration') {
      const watching = this.broadcast.mode === 'setShot' && this.broadcastDirector.recommendedMode === 'setShot'
        && sim.state.phase === 'live' && sim.state.ball.mode === 'loose';
      this.broadcast.setMode(watching ? 'setShot' : 'broadcast');
    }
    if (!AB_MATCH && !this.userCameraOverride && this.broadcastDirector.recommendedView) {
      this.broadcast.view = this.broadcastDirector.recommendedView;
    } else if (!AB_MATCH && !this.userCameraOverride && !this.broadcastDirector.recommendedView && this.broadcast.view !== 'broadcast') {
      this.broadcast.view = 'broadcast';
    }
    this.hud.setBroadcastOverlay({
      replayLabel: null,
      lowerThird: this.broadcastDirector.lowerThird,
      quarterSummary: this.broadcastDirector.quarterSummary,
    });

    this.updateSwitchFlash(sim, dt);
    const controlled = sim.controlled();
    const carrierIsHuman =
      sim.state.ball.mode === 'held' && sim.state.ball.holderId === sim.controlledId;
    const targetMode: 'none' | 'hand' | 'kick' = carrierIsHuman
      ? frame.kickHeld
        ? 'kick'
        : 'hand'
      : 'none';
    const poseStart = timing ? performance.now() : 0;
    const humanKickCharging = carrierIsHuman && frame.kickHeld ? sim.kickCharge : 0;
    syncPlayerViews(
      this.views, sim.state, dt, this.celebrationTimer > 0, sim.controlledId, this.showMarkers,
      { mode: targetMode, handId: sim.handTargetId, kickId: sim.kickTargetId },
      { id: this.switchFlashT > 0 ? this.switchFlashId : -1, remaining: this.switchFlashT },
      this.world.camera,
      LOD_DISTANCES[this.lodQuality],
      humanKickCharging,
      this.accum,
    );
    if (timing) timing.pose = performance.now() - poseStart;
    if (AB_MATCH) this.sampleMotionProbe(sim, this.views, dt, this.captureTick);
    this.updateOffscreenArrow(controlled);
    const kickTo = carrierIsHuman && controlled ? sim.state.players.find((p) => p.id === sim.kickTargetId) ?? null : null;
    this.updateOffscreenArrow(kickTo, 'offtarget',
      kickTo && controlled ? `KICK #${kickTo.number} · ${Math.round(Math.hypot(kickTo.x - controlled.x, kickTo.z - controlled.z))} m` : '');

    // ball mesh: align carry/windup to contact bones and bridge releases/catches smoothly
    const b = sim.state.ball;
    const holder = b.mode === 'held' && b.holderId !== null
      ? sim.state.players.find(p => p.id === b.holderId) ?? null
      : null;
    let handWorldPos: { x: number; y: number; z: number } | null = null;
    if (holder) {
      const holderView = this.views.get(holder.id);
      const kickDropBlend = kickDrop(holder.disposalWindup, holder.id === sim.controlledId && frame.kickHeld ? sim.kickCharge : 0);
      handWorldPos = getPlayerContactBoneWorldPos(
        holderView,
        kickDropBlend > 0 ? 'kick' : 'carry',
        kickDropBlend,
      );
    }
    if (this.pendingContact) {
      const contact = this.pendingContact;
      this.pendingContact = null;
      if (contact.kind === 'kick' || contact.kind === 'handball') {
        const actorView = this.views.get(contact.playerId);
        const boneOrigin = getPlayerContactBoneWorldPos(actorView, contact.kind, 1) ?? prevVisualPos;
        this.releaseVisual.start(boneOrigin, b, 0.13);
      } else {
        const target = handWorldPos ?? b;
        this.releaseVisual.start(prevVisualPos, target, 0.10);
      }
    }
    if (holder) {
      const targetPos = handWorldPos ?? b;
      const smoothedHand = this.releaseVisual.isActive ? this.releaseVisual.step(dt, targetPos) : handWorldPos;
      this.ballReadability.updateTransform(this.ballMesh, b, dt, holder, smoothedHand);
    } else {
      const loosePos = this.releaseVisual.isActive ? this.releaseVisual.step(dt, b) : null;
      this.ballReadability.updateTransform(this.ballMesh, b, dt, null, null, loosePos);
    }
    this.carryBallOn(b, this.accum);
    this.officials?.draw(dt, this.ballMesh, this.world.camera, LOD_DISTANCES[this.lodQuality], this.accum);
    this.ballShadow.position.set(this.ballMesh.position.x, 0.022, this.ballMesh.position.z);
    const air = Math.max(0, this.ballMesh.position.y - 0.11);
    this.ballShadow.material.opacity = Math.max(0.06, 0.5 - air * 0.045);
    this.ballShadow.scale.setScalar(1 + air * 0.08);
    // The trail samples the drawn ball once per simulated tick, so a capture steps
    // it exactly as far as the ball moved and no further (#694).
    this.ballTrace?.push(this.ballMesh.position);

    this.broadcast.kickTargetId = carrierIsHuman ? sim.kickTargetId : -1;
    this.broadcast.update(
      dt,
      sim.state,
      controlled ? { x: controlled.x, y: 1.0 + (controlled.y ?? 0), z: controlled.z } : null
    );
    if (AB_BALLCAM) {
      const pose = ballCloseupPose(
        { x: this.ballMesh.position.x, y: this.ballMesh.position.y, z: this.ballMesh.position.z },
        Math.atan2(sim.state.ball.vz, sim.state.ball.vx),
      );
      this.world.camera.position.set(pose.position[0], pose.position[1], pose.position[2]);
      this.world.camera.lookAt(pose.target[0], pose.target[1], pose.target[2]);
      this.world.camera.updateMatrixWorld(true);
    }
    this.world.update(dt, b);

    // HUD
    this.hintTimer -= dt;
    if (this.hintTimer <= 0) {
      this.hintTimer = 0.6;
      document.getElementById('hint')?.classList.toggle('lesson', this.practice !== null);
      if (!this.input.isTouchDevice || this.practice) this.hud.setHint(this.contextHint());
    }
    this.hud.update(dt, sim.state, this.teams.home.name, this.teams.away.name);
    if (controlled) {
      this.hud.setPlayer(controlled.number, controlled.name, controlled.role);
    }
    this.hud.setCharge(sim.kickCharge);
    this.hud.drawRadar(sim.state, sim.controlledId);

    // touch button visuals
    if (this.input.isTouchDevice) {
      for (const [key, el] of this.touchButtons) {
        const active =
          (key === 'kick' && frame.kickHeld) ||
          (key === 'handball' && frame.handball) ||
          (key === 'tackle' && frame.tackle) ||
          (key === 'sprint' && frame.sprint) ||
          (key === 'switchPlayer' && frame.switchPlayer);
        el.classList.toggle('active', active);
      }
    }

    this.scoreboardTimer -= dt;
    if (this.scoreboardTimer <= 0) {
      this.redrawScoreboards();
      this.scoreboardTimer = 4;
    }
  }

  /** The stands answer to what happens, in a match being played and in one only being watched. */
  private crowdReacts(events: readonly MatchEvent[]): void {
    for (const e of events) {
      if (e.type === 'goal') this.world.pulseCrowd(1);
      else if (e.type === 'behind') this.world.pulseCrowd(0.45);
      else if (e.type === 'mark' && Math.abs(e.x ?? 0) > FIELD.goalLineX - FIELD.arcRadius) this.world.pulseCrowd(0.35);
      else if (e.type === 'freeKick' && e.text === 'holdingTheBall') this.world.pulseCrowd(0.4);
    }
  }

  private playWhistle(long: boolean): void {
    if (this.sim) this.sim.diagnostics.whistles++;
    this.audio.whistle(long);
  }

  private handleEvents(events: MatchEvent[]): void {
    const sim = this.sim!;
    this.crowdReacts(events);
    for (const e of events) {
      switch (e.type) {
        case 'goal': {
          const team = e.team === 0 ? this.teams.home.name : this.teams.away.name;
          this.hud.callout('GOAL!!', `${team} · ${scoreString(sim.state.scores[e.team!])}`, '#ffd23f');
          this.audio.goalHorn();
          this.audio.cheer(1);
          this.celebrationTimer = GOAL_CELEBRATION_S;
          this.broadcast.setMode('celebration');
          this.input.rumble(0, 0.8, 0.5, 320);
          this.redrawScoreboards();
          break;
        }
        case 'behind': {
          this.hud.callout('BEHIND', '', '#cfe3ff');
          this.playWhistle(false);
          this.audio.cheer(0.25);
          this.redrawScoreboards();
          break;
        }
        case 'mark': {
          // The caption names him; big letters are for what stops the game.
          this.audio.cheer(0.3);
          const view = e.playerId !== undefined ? this.views.get(e.playerId) : undefined;
          if (view) triggerOneShot(view, markStyle(this.prevBallY));
          if (e.playerId !== undefined) this.pendingContact = { playerId: e.playerId, kind: 'catch' };
          break;
        }
        case 'freeKick': {
          const text = FREE_KICK_TEXT[e.text ?? ''] ?? 'FREE KICK';
          if (e.text !== 'mark') this.hud.callout(text, e.team === 0 ? this.teams.home.name : this.teams.away.name);
          this.playWhistle(false);
          break;
        }
        case 'fiftyMetres': {
          this.hud.callout('50m PENALTY!', '', '#ff9d2e');
          this.playWhistle(true);
          break;
        }
        case 'tackle': {
          this.audio.kick(0.4);
          if (e.playerId !== undefined) triggerTackle(this.views, sim.state, e.playerId, this.prevHolderId);
          if (e.playerId === sim.controlledId || sim.state.ball.holderId === sim.controlledId) {
            this.input.rumble(0, 0.55, 0.35, 160);
          }
          break;
        }
        case 'stat': {
          // disposals: one-shot kick / handball animations + contact visual bridge
          if (e.text === 'kick' || e.text === 'handball') {
            const view = e.playerId !== undefined ? this.views.get(e.playerId) : undefined;
            if (view) triggerOneShot(view, e.text === 'kick' ? 'kick' : 'handball');
            if (e.playerId !== undefined) this.pendingContact = { playerId: e.playerId, kind: e.text };
            if (e.playerId === sim.controlledId) this.audio.kick(e.text === 'kick' ? 1 : 0.55);
            else if (Math.random() < 0.3) this.audio.kick(0.4);
          } else if (e.text === 'fendOff') {
            this.audio.kick(0.25);
          } else if (e.text === 'spoil') {
            if (e.playerId !== undefined) triggerSpoil(this.views.get(e.playerId));
            this.audio.kick(0.35);
          } else if (e.text === 'bounce') {
            this.audio.bounce();
          }
          break;
        }
        case 'centreBallUp':
          // The teams change ends each quarter: say which way he is going now.
          if (!sim.attract && !this.practice && sim.state.clock.secondsRemaining >= sim.state.settings.quarterSeconds) {
            this.hud.callout(`QUARTER ${sim.state.clock.quarter}`, attackDir(sim.humanTeam, sim.state.ends) > 0 ? 'YOU KICK TO THE RIGHT ▶' : '◀ YOU KICK TO THE LEFT', '#cfe3ff');
          }
          this.playWhistle(false);
          break;
        case 'ballUp':
        case 'throwIn':
          this.playWhistle(false);
          break;
        case 'kickIn':
          this.hud.callout('KICK-IN', '', '#cfe3ff');
          break;
        case 'lastDisposal':
        case 'outOnTheFull':
          this.hud.callout(
            e.type === 'outOnTheFull' ? 'OUT ON THE FULL' : 'LAST DISPOSAL',
            e.team === 0 ? this.teams.home.name : this.teams.away.name
          );
          this.playWhistle(false);
          break;
        case 'quarterEnd': {
          const q = sim.state.clock.quarter;
          const label = q === 1 ? 'QUARTER TIME' : q === 2 ? 'HALF TIME' : q === 3 ? 'THREE-QUARTER TIME' : 'FULL TIME';
          this.hud.callout(label, '', '#ffd23f');
          // Already sounded, if a kick was still in the air when time ran out.
          if (!this.sirenSounded) this.audio.siren(false);
          this.sirenSounded = false;
          break;
        }
        case 'matchEnd': {
          this.audio.siren(true);
          this.phase = 'ended';
          if (this.activeSeasonFixtureId) {
            recordSeasonMatch(
              this.season,
              this.activeSeasonFixtureId,
              sim.state.scores[0].goals,
              sim.state.scores[0].behinds,
              sim.state.scores[1].goals,
              sim.state.scores[1].behinds,
            );
            this.activeSeasonFixtureId = null;
            this.saveSeason();
          }
          setTimeout(() => {
            this.menus.showEnd(sim.state, this.teams.home.name, this.teams.away.name);
          }, 1600);
          break;
        }
        case 'siren':
          if (e.text === 'quarter') {
            this.audio.siren(false);
            this.sirenSounded = true;
          }
          break;
        default:
          break;
      }
    }
  }

  private redrawScoreboards(): void {
    if (!this.sim) return;
    this.drawBoardsFor(this.sim, this.teams);
  }

  /** A one-line, always-relevant coaching hint for what's happening right now. */
  private contextHint(): string {
    if (this.practice) return this.practice.text((a) => this.input.prompt(a));
    const sim = this.sim!;
    const b = sim.state.ball;
    const phase = sim.state.phase;
    const hasBall = b.mode === 'held' && b.holderId === sim.controlledId;
    const key = (a: GameAction) => this.input.prompt(a);
    const aim = this.input.device === 'gamepad' ? key('aimLeft') : `${key('aimLeft')} / ${key('aimRight')}`;

    if (phase === 'scoreCelebration') return sim.state.celebration ? `GOAL — ${key('kick')} to carry on` : '';
    const mine = sim.state.freeKick?.takerId === sim.controlledId;
    if (phase === 'freeKick' && !mine) {
      const why = FREE_KICK_TEXT[sim.state.freeKick?.reason ?? ''] ?? 'FREE KICK';
      return `${why} — ${sim.state.freeKick?.team === sim.humanTeam ? 'your side has the ball' : 'their ball: find a man to mark'}`;
    }
    if (phase === 'freeKick' && sim.state.clock.siren) {
      return `AFTER THE SIREN — last kick of the quarter: hold ${key('kick')}, ${aim} to aim, release to kick`;
    }
    if (phase === 'freeKick' && sim.state.freeKick?.isSetShot) {
      return `SET SHOT — hold ${key('kick')} to run in, ${aim} to aim, release to kick · ${key('sprint')} and run to play on`;
    }
    if (phase === 'freeKick') {
      return `YOUR KICK — hold ${key('kick')}, release to kick · ${key('handball')} handball · run off your line to play on`;
    }
    if (phase === 'kickIn') {
      return `KICK-IN — hold ${key('kick')} to charge, release to clear it downfield`;
    }
    if (sim.ruck.isRuck(sim.state, sim.controlledId)) {
      return `RUCK — ${key('tackle')} to leap as the ball starts to drop · point where you want the tap to go`;
    }
    if (hasBall) {
      const num = (id: number) => sim.state.players.find((p) => p.id === id)?.number ?? 0;
      const kickTo = sim.kickTargetId >= 0 ? ` → #${num(sim.kickTargetId)}` : '';
      const handTo = sim.handTargetId >= 0 ? ` → #${num(sim.handTargetId)}` : '';
      return `YOU HAVE IT — ${key('kick')} kick${kickTo} · ${key('handball')} handball${handTo} · ${key('bounce')} bounce · ${key('tackle')} fend off · ${key('sprint')} sprint`;
    }
    if (b.mode === 'loose') {
      return `LOOSE BALL — run at it (your best-placed player is chosen for you) · ${key('switchPlayer')} to switch`;
    }
    const team = sim.state.players.find((p) => p.id === b.holderId)?.team;
    if (team === sim.humanTeam) return 'YOUR SIDE HAS IT — run into space';
    return `DEFENDING — ${key('tackle')} tackle within 2 m · ${key('switchPlayer')} switch · ${key('camera')} camera`;
  }

  private onResize(): void {
    resizeViewport(this.world.camera, this.world.renderer, window.innerWidth, window.innerHeight);
    if (this.world?.post) this.world.post.setSize(this.world.renderer.domElement.width, this.world.renderer.domElement.height);
  }

  private applyGraphicsQuality(value: string | undefined): void {
    const profile = resolveGraphicsProfile(AB_LOD ?? value);
    this.lodQuality = profile.tier;
    if (this.world) {
      const dpr = typeof window !== 'undefined' ? window.devicePixelRatio || 1 : 1;
      this.world.renderer.setPixelRatio(Math.min(dpr, profile.pixelRatioCap));
      this.world.renderer.shadowMap.enabled = profile.shadows;
      this.world.sun.castShadow = profile.shadows;
      this.world.sun.shadow.mapSize.set(profile.shadowMapSize, profile.shadowMapSize);
      (this.world.sun.shadow as any).radius = profile.tier === 'ultra' ? 4 : profile.tier === 'high' ? 2.5 : 1;
      if (this.world.post) this.world.post.setSize(this.world.renderer.domElement.width, this.world.renderer.domElement.height);
    }
  }

  private applyTimeOfDay(value: string | undefined): void {
    if (!this.world) return;
    const tod = parseTimeOfDay(value ?? null);
    this.world.setTimeOfDay(tod);
    this.world.timeOfDay = tod;
    this.ballReadability?.setTimeOfDay(tod);
  }

  private loadSeason(): SeasonState {
    try {
      const raw = typeof localStorage !== 'undefined' ? localStorage.getItem('aussie_rules_season_v1') : null;
      const loaded = raw ? deserializeSeason(raw) : null;
      if (loaded) return loaded;
    } catch {
      // fall back to fresh season
    }
    return createSeason();
  }

  private saveSeason(): void {
    try {
      if (typeof localStorage !== 'undefined') {
        localStorage.setItem('aussie_rules_season_v1', serializeSeason(this.season));
      }
    } catch {
      // ignore storage quota errors
    }
  }

  private refreshSeasonScreen(): void {
    const title = document.getElementById('season-title');
    if (title) title.textContent = this.season.leagueName;
    const career = document.getElementById('season-career');
    const userClub = this.season.clubs.find((c) => c.id === this.season.userClubId);
    if (career) {
      const pctForm = Math.round(this.season.career.form * 100);
      const pctMorale = Math.round(this.season.career.morale * 100);
      career.textContent =
        `${this.season.career.managerName} · ${userClub?.name ?? ''} · Form ${pctForm}% · Morale ${pctMorale}% · Premierships: ${this.season.career.premierships}`;
    }
    const modeSel = document.getElementById('season-mode') as HTMLSelectElement | null;
    if (modeSel) modeSel.value = this.season.mode;
    const tbody = document.getElementById('season-ladder-body');
    if (tbody) {
      tbody.innerHTML = '';
      const ladder = computeLadder(this.season);
      ladder.forEach((row, i) => {
        const club = this.season.clubs.find((c) => c.id === row.clubId);
        const tr = document.createElement('tr');
        if (row.clubId === this.season.userClubId) tr.className = 'user-club';
        tr.innerHTML =
          `<td>${i + 1}</td><td>${club?.name ?? row.clubId}</td>` +
          `<td>${row.played}</td><td>${row.won}</td><td>${row.lost}</td>` +
          `<td>${ladderPercentage(row).toFixed(1)}</td><td>${row.premiershipPoints}</td>`;
        tbody.appendChild(tr);
      });
    }
    const nextEl = document.getElementById('season-next');
    const playBtn = document.getElementById('btn-season-play') as HTMLButtonElement | null;
    const fx = nextUserFixture(this.season);
    if (this.season.championId) {
      const champ = this.season.clubs.find((c) => c.id === this.season.championId);
      if (nextEl) nextEl.textContent = `Season Complete — Premiers: ${champ?.name ?? this.season.championId}! Click New Season to start again.`;
      if (playBtn) playBtn.disabled = true;
    } else if (fx) {
      const home = this.season.clubs.find((c) => c.id === fx.homeId);
      const away = this.season.clubs.find((c) => c.id === fx.awayId);
      const stageLabel = fx.stage === 'regular' ? `Round ${fx.round}` : fx.stage === 'semi' ? 'Semi Final' : 'Grand Final';
      if (nextEl) nextEl.textContent = `Next (${stageLabel}): ${home?.name ?? fx.homeId} vs ${away?.name ?? fx.awayId}`;
      if (playBtn) playBtn.disabled = false;
    } else {
      if (nextEl) nextEl.textContent = 'Eliminated before Grand Final — start a New Season to go again.';
      if (playBtn) playBtn.disabled = true;
    }
  }

  private startSeasonMatch(): void {
    const fx = nextUserFixture(this.season);
    if (!fx) return;
    const home = this.season.clubs.find((c) => c.id === fx.homeId);
    const away = this.season.clubs.find((c) => c.id === fx.awayId);
    if (!home || !away) return;
    this.activeSeasonFixtureId = fx.id;
    this.startMatch({
      home: { name: home.name, primary: home.primary, secondary: home.secondary, pattern: home.pattern },
      away: { name: away.name, primary: away.primary, secondary: away.secondary, pattern: away.pattern },
    });
  }
}

const KEYS_KEY = 'aussie_rules_keys_v1';
/** Things done once per press. */
const PRESSES = ['kickReleased', 'handball', 'switchPlayer', 'bounce'] as const;

function toHumanIntent(f: InputFrame): HumanIntent {
  const intent = emptyHumanIntent();
  intent.moveX = f.moveX;
  intent.moveZ = f.moveZ;
  intent.sprint = f.sprint;
  intent.kickHeld = f.kickHeld;
  intent.kickReleased = f.kickReleased;
  intent.handball = f.handball;
  intent.tackle = f.tackle;
  intent.switchPlayer = f.switchPlayer;
  intent.bounce = f.bounce;
  intent.aimZ = f.aimZ;
  return intent;
}

// Kick off
const game = new Game();
game.boot().catch((err) => {
  if (LIVE_TIMING) Object.assign(window, { __liveTimingError: String(err) });
  console.error(err);
  const load = document.getElementById('loadtext');
  if (load) load.textContent = `Failed to start: ${String(err)}`;
});

// expose for debugging / verification scripts
(window as unknown as { __ard: { game: Game; RulesEngine: typeof RulesEngine } }).__ard = {
  game,
  RulesEngine,
};
