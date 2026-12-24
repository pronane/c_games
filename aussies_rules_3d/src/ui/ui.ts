/** HUD, radar, callouts, menus and on-screen touch buttons. */
import { MatchState, TeamId, scoreString, totalPoints } from '../rules/types';
import { formatClock, formatInterchange } from '../rules/laws';
import { FIELD } from '../rules/types';
import { boundaryCurvePoint } from '../rules/field';
import { TOUCH_BUTTONS } from '../input/mappings';
import { ovalMapPoint } from '../render/spectatorContext';

export interface TeamColors {
  name: string;
  primary: string;
  secondary: string;
  pattern: import('../render/guernsey').GuernseyPattern;
}

// Fictional clubs and generic guernsey palettes; no real club marks or identities.
export const CLUBS: TeamColors[] = [
  { name: 'North Harbour', primary: '#1f4fbf', secondary: '#f1f4f7', pattern: 'hstripes' },
  { name: 'Ironbark City', primary: '#d23a22', secondary: '#1b1b1f', pattern: 'sash' },
  { name: 'Redgum Rangers', primary: '#202020', secondary: '#e7ad36', pattern: 'vstripes' },
  { name: 'Riverland', primary: '#18345c', secondary: '#f3f0e7', pattern: 'vstripes' },
  { name: 'Bluewater', primary: '#10466b', secondary: '#e8edf0', pattern: 'hstripes' },
  { name: 'Goldfields', primary: '#563411', secondary: '#eac44d', pattern: 'vstripes' },
  { name: 'Southern Shore', primary: '#ba3440', secondary: '#f2efe9', pattern: 'sash' },
  { name: 'Westhaven', primary: '#164878', secondary: '#e3b43f', pattern: 'hstripes' },
  { name: 'Capital District', primary: '#a93240', secondary: '#222222', pattern: 'sash' },
  { name: 'High Country', primary: '#702333', secondary: '#e7bd48', pattern: 'hstripes' },
  { name: 'Nightfall', primary: '#332653', secondary: '#e6e4e9', pattern: 'vstripes' },
  { name: 'Coastal Plains', primary: '#174477', secondary: '#d84448', pattern: 'hstripes' },
];

export function $(id: string): HTMLElement {
  const el = document.getElementById(id);
  if (!el) throw new Error(`missing element #${id}`);
  return el;
}

export class Hud {
  private calloutTimer = 0;
  private subTimer = 0;

  show(): void {
    $('hud').classList.remove('hidden');
  }

  hide(): void {
    $('hud').classList.add('hidden');
  }

  callout(text: string, sub = '', color = '#ffffff'): void {
    const el = $('callout');
    el.textContent = text;
    // The lettering shrinks to fit a long call on one line: see #callout.
    (el as HTMLElement).style.setProperty('--letters', String(text.length));
    (el as HTMLElement).style.color = color;
    el.classList.add('show');
    this.calloutTimer = 2.2;
    if (sub) {
      const s = $('subcallout');
      s.textContent = sub;
      s.classList.add('show');
      this.subTimer = 2.6;
    }
  }

  /** Take the big lettering down at once, for a replay. */
  clearCallouts(): void {
    $('callout').classList.remove('show');
    $('subcallout').classList.remove('show');
    this.calloutTimer = 0;
    this.subTimer = 0;
  }

  /** Fixed-step overload (#822). Empty hides the line. */
  setSimDebug(text: string): void {
    const el = document.getElementById('simDebug');
    if (el) el.textContent = text;
  }

  update(dt: number, state: MatchState, homeName: string, awayName: string): void {
    // Human play never wears the spectator skin or its context line.
    document.getElementById('hud')?.classList.remove('spectator');
    document.getElementById('contextLine')?.classList.add('hidden');
    const scores = state.scores;
    $('homeName').textContent = homeName.toUpperCase();
    $('awayName').textContent = awayName.toUpperCase();
    $('homeScore').textContent = scoreString(scores[0]);
    $('awayScore').textContent = scoreString(scores[1]);
    $('quarter').textContent = `Q${state.clock.quarter}`;
    $('clock').textContent = formatClock(state.clock.secondsRemaining);
    $('timeon').textContent = state.clock.siren ? 'after the siren'
      : state.clock.timeOn > 1 ? `+${Math.floor(state.clock.timeOn)}s time on` : '';
    $('interchange').textContent = formatInterchange(state.rotations);

    if (this.calloutTimer > 0) {
      this.calloutTimer -= dt;
      if (this.calloutTimer <= 0) $('callout').classList.remove('show');
    }
    if (this.subTimer > 0) {
      this.subTimer -= dt;
      if (this.subTimer <= 0) $('subcallout').classList.remove('show');
    }
  }

  private ensureContextLine(): HTMLElement {
    let el = document.getElementById('contextLine');
    if (!el) {
      el = document.createElement('div');
      el.id = 'contextLine';
      el.className = 'hidden';
      $('hud').appendChild(el);
    }
    return el;
  }

  /**
   * #1032 spectator scorebug: same score/quarter/clock hierarchy as human
   * play, but no time-on/interchange/sim-debug clutter and at most one
   * short context line. Human update() above is untouched for real matches.
   */
  updateSpectator(dt: number, state: MatchState, homeName: string, awayName: string, line: string): void {
    const hudEl = $('hud');
    hudEl.classList.add('spectator');
    $('homeName').textContent = homeName.toUpperCase();
    $('awayName').textContent = awayName.toUpperCase();
    $('homeScore').textContent = scoreString(state.scores[0]);
    $('awayScore').textContent = scoreString(state.scores[1]);
    $('quarter').textContent = `Q${state.clock.quarter}`;
    $('clock').textContent = formatClock(state.clock.secondsRemaining);
    $('timeon').textContent = '';
    $('interchange').textContent = '';
    const dbg = document.getElementById('simDebug');
    if (dbg && dbg.textContent) dbg.textContent = '';
    document.getElementById('callout')?.classList.remove('show');
    document.getElementById('subcallout')?.classList.remove('show');
    this.calloutTimer = 0;
    this.subTimer = 0;
    void dt;
    const cl = this.ensureContextLine();
    if (line) {
      cl.textContent = line;
      cl.classList.remove('hidden');
    } else {
      cl.classList.add('hidden');
    }
  }

  setBroadcastOverlay(opts: {
    replayLabel: string | null;
    lowerThird: { badge: string; title: string; subtitle: string; accent: string } | null;
    quarterSummary: { title: string; homeLine: string; awayLine: string } | null;
  }): void {
    // A replay is the picture and its label: no map, player card or key hints.
    document.getElementById('hud')?.classList.toggle('replaying', opts.replayLabel !== null);
    const rb = document.getElementById('replayBanner');
    if (rb) {
      rb.classList.toggle('hidden', !opts.replayLabel);
      if (opts.replayLabel) rb.textContent = opts.replayLabel;
    }
    const lt = document.getElementById('lowerThird');
    if (lt) {
      lt.classList.toggle('hidden', !opts.lowerThird);
      if (opts.lowerThird) {
        lt.style.borderLeftColor = opts.lowerThird.accent;
        const badge = document.getElementById('ltBadge');
        const title = document.getElementById('ltTitle');
        const sub = document.getElementById('ltSub');
        if (badge) {
          badge.textContent = opts.lowerThird.badge;
          badge.style.background = opts.lowerThird.accent;
        }
        if (title) title.textContent = opts.lowerThird.title;
        if (sub) sub.textContent = opts.lowerThird.subtitle;
      }
    }
    const qs = document.getElementById('quarterSummary');
    if (qs) {
      qs.classList.toggle('hidden', !opts.quarterSummary);
      if (opts.quarterSummary) {
        const title = document.getElementById('qsTitle');
        const home = document.getElementById('qsHome');
        const away = document.getElementById('qsAway');
        if (title) title.textContent = opts.quarterSummary.title;
        if (home) home.textContent = opts.quarterSummary.homeLine;
        if (away) away.textContent = opts.quarterSummary.awayLine;
      }
    }
  }

  setPlayer(number: number, name: string, role?: string): void {
    $('playerNum').textContent = `#${number}`;
    $('playerName').textContent = name;
    const el = document.getElementById('playerRole');
    if (el && role) {
      el.textContent = role.replace(/([a-z])([A-Z])/g, '$1 $2').toUpperCase();
    }
  }

  setCharge(v: number): void {
    ($('chargeFill') as HTMLElement).style.width = `${Math.round(v * 100)}%`;
  }

  setHint(text: string): void {
    $('hint').textContent = text;
  }

  /** #1033 spectator oval map: full shape, team shapes, carrier ring, ball last. */
  private drawSpectatorRadar(state: MatchState): void {
    const canvas = $('radar') as HTMLCanvasElement;
    const g = canvas.getContext('2d');
    if (!g) return;
    const W = canvas.width;
    const H = canvas.height;
    const M = 10;
    const pt = (x: number, z: number) => ovalMapPoint(x, z, W, H, M);
    g.clearRect(0, 0, W, H);

    // Boundary (superellipse, same shape the sim clamps to).
    g.strokeStyle = 'rgba(255,255,255,0.4)';
    g.lineWidth = 1.5;
    g.beginPath();
    for (let i = 0; i <= 72; i++) {
      const tt = (i / 72) * Math.PI * 2;
      const { x, z } = boundaryCurvePoint(tt);
      const { px, py } = pt(x, z);
      if (i === 0) g.moveTo(px, py); else g.lineTo(px, py);
    }
    g.closePath();
    g.stroke();

    const line = (x0: number, z0: number, x1: number, z1: number) => {
      const a = pt(x0, z0);
      const b = pt(x1, z1);
      g.beginPath(); g.moveTo(a.px, a.py); g.lineTo(b.px, b.py); g.stroke();
    };
    g.strokeStyle = 'rgba(255,255,255,0.28)';
    g.lineWidth = 1;
    // Goal lines + goal squares.
    for (const side of [-1, 1]) {
      const gx = side * FIELD.goalLineX;
      line(gx, -FIELD.behindPostHalf, gx, FIELD.behindPostHalf);
      const ix = gx - side * FIELD.goalSquareDepth;
      line(ix, -FIELD.goalPostHalf, gx, -FIELD.goalPostHalf);
      line(ix, FIELD.goalPostHalf, gx, FIELD.goalPostHalf);
      line(ix, -FIELD.goalPostHalf, ix, FIELD.goalPostHalf);
    }
    // 50 m arcs centred on each goal-line midpoint, clipped to the oval.
    g.strokeStyle = 'rgba(255,255,255,0.2)';
    for (const gx of [-FIELD.goalLineX, FIELD.goalLineX]) {
      let started = false;
      g.beginPath();
      for (let i = 0; i <= 48; i++) {
        const a = (i / 48) * Math.PI * 2;
        const x = gx + Math.cos(a) * FIELD.arcRadius;
        const z = Math.sin(a) * FIELD.arcRadius;
        const inside = Math.pow(Math.abs(x) / FIELD.boundaryA, FIELD.shapeN)
          + Math.pow(Math.abs(z) / FIELD.boundaryB, FIELD.shapeN) <= 1;
        if (!inside) { started = false; continue; }
        const { px, py } = pt(x, z);
        if (!started) { g.moveTo(px, py); started = true; } else g.lineTo(px, py);
      }
      g.stroke();
    }
    // Centre square + centre circles.
    g.strokeStyle = 'rgba(255,255,255,0.28)';
    {
      const a = pt(-FIELD.centreSquareHalf, -FIELD.centreSquareHalf);
      const b = pt(FIELD.centreSquareHalf, FIELD.centreSquareHalf);
      g.strokeRect(a.px, a.py, b.px - a.px, b.py - a.py);
      for (const r of [FIELD.centreCircleRadius, 3]) {
        const c0 = pt(0, 0);
        const e = pt(r, 0);
        g.beginPath();
        g.arc(c0.px, c0.py, Math.max(1, e.px - c0.px), 0, Math.PI * 2);
        g.stroke();
      }
    }
    // Attack-direction ticks in the top margin (team 0 -> +x right, team 1 -> -x left).
    g.fillStyle = '#9bdcff';
    g.beginPath();
    g.moveTo(W - 5, 13); g.lineTo(W - 13, 9); g.lineTo(W - 13, 17); g.closePath(); g.fill();
    g.fillStyle = '#ffa6a6';
    g.beginPath();
    g.moveTo(5, 13); g.lineTo(13, 9); g.lineTo(13, 17); g.closePath(); g.fill();

    const ball = state.ball;
    const carrierId = ball.mode === 'held' ? ball.holderId : null;
    for (const pl of state.players) {
      if (pl.onBench) continue;
      const { px, py } = pt(pl.x, pl.z);
      if (pl.team === 0) {
        g.fillStyle = '#9bdcff';
        g.beginPath(); g.arc(px, py, 3, 0, Math.PI * 2); g.fill();
      } else {
        g.fillStyle = '#ffa6a6';
        g.beginPath();
        g.moveTo(px, py - 3.6); g.lineTo(px - 3.2, py + 2.8); g.lineTo(px + 3.2, py + 2.8);
        g.closePath(); g.fill();
      }
      if (carrierId != null && pl.id === carrierId) {
        g.strokeStyle = '#ffffff';
        g.lineWidth = 1.4;
        g.beginPath(); g.arc(px, py, 5.6, 0, Math.PI * 2); g.stroke();
      }
    }

    const bp = pt(ball.x, ball.z);
    if (ball.y > 3) {
      g.strokeStyle = 'rgba(255,255,255,0.45)';
      g.lineWidth = 1;
      g.beginPath(); g.arc(bp.px, bp.py, 5.4, 0, Math.PI * 2); g.stroke();
    }
    g.fillStyle = '#ffffff';
    g.beginPath(); g.arc(bp.px, bp.py, 3.4, 0, Math.PI * 2); g.fill();
    g.strokeStyle = '#000000';
    g.lineWidth = 1;
    g.stroke();
  }

  drawRadar(state: MatchState, controlledId: number, spectator = false): void {
    if (spectator) {
      this.drawSpectatorRadar(state);
      return;
    }
    const canvas = $('radar') as HTMLCanvasElement;
    const g = canvas.getContext('2d');
    if (!g) return;
    const W = canvas.width;
    const H = canvas.height;
    g.clearRect(0, 0, W, H);

    // oval boundary
    g.strokeStyle = 'rgba(255,255,255,0.35)';
    g.lineWidth = 2;
    g.beginPath();
    for (let i = 0; i <= 64; i++) {
      const t = (i / 64) * Math.PI * 2;
      const { x, z } = boundaryCurvePoint(t);
      const px = W / 2 + (x / (FIELD.boundaryA + 4)) * (W / 2 - 6);
      const py = H / 2 + (z / (FIELD.boundaryB + 4)) * (H / 2 - 6);
      if (i === 0) g.moveTo(px, py);
      else g.lineTo(px, py);
    }
    g.closePath();
    g.stroke();

    // goal lines: the one your side is kicking to this quarter stands out
    for (const side of [-1, 1]) {
      const yours = side === state.ends;
      g.strokeStyle = yours ? '#7fd0ff' : 'rgba(255,255,255,0.2)';
      g.lineWidth = yours ? 3 : 2;
      const gx = W / 2 + ((side * FIELD.goalLineX) / (FIELD.boundaryA + 4)) * (W / 2 - 6);
      g.beginPath();
      g.moveTo(gx, H * 0.28);
      g.lineTo(gx, H * 0.72);
      g.stroke();
    }

    const toPx = (x: number, z: number) => ({
      px: W / 2 + (x / (FIELD.boundaryA + 4)) * (W / 2 - 6),
      py: H / 2 + (z / (FIELD.boundaryB + 4)) * (H / 2 - 6),
    });

    const carrier = state.ball.mode === 'held' ? state.ball.holderId : null;
    for (const p of state.players) {
      if (p.onBench) continue;
      const { px, py } = toPx(p.x, p.z);
      // Told apart by shape as well as colour: yours are dots, theirs triangles, your man has a ring.
      const mine = p.id === controlledId;
      g.fillStyle = mine ? '#ffd23f' : p.team === 0 ? '#7fd0ff' : '#ff8f8f';
      g.beginPath();
      if (p.team === 0) g.arc(px, py, mine ? 4.4 : 3, 0, Math.PI * 2);
      else { g.moveTo(px, py - 4); g.lineTo(px - 3.6, py + 3); g.lineTo(px + 3.6, py + 3); }
      g.fill();
      if (mine || p.id === carrier) {
        g.strokeStyle = mine ? '#ffd23f' : '#ffffff';
        g.lineWidth = 1.5;
        g.beginPath();
        g.arc(px, py, 7, 0, Math.PI * 2);
        g.stroke();
      }
    }

    const ball = toPx(state.ball.x, state.ball.z);
    g.fillStyle = '#ffffff';
    g.beginPath();
    g.arc(ball.px, ball.py, 3.6, 0, Math.PI * 2);
    g.fill();
    g.strokeStyle = '#000';
    g.lineWidth = 1;
    g.stroke();
  }
}

// ------------------------------------------------------------------ menus

export type ScreenName = 'title' | 'settings' | 'controls' | 'season' | 'pause' | 'end' | 'loading';

export class Menus {
  current: ScreenName = 'loading';

  show(name: ScreenName | 'none'): void {
    for (const id of ['title', 'settings', 'controls', 'season', 'pause', 'end', 'loading']) {
      $(`screen-${id}`).classList.add('hidden');
    }
    if (name !== 'none') $(`screen-${name}`).classList.remove('hidden');
    this.current = (name === 'none' ? 'loading' : name) as ScreenName;
  }

  hideAll(): void {
    this.show('none');
  }

  setLoading(progress: number, text: string): void {
    ($('loadfill') as HTMLElement).style.width = `${Math.round(progress * 100)}%`;
    $('loadtext').textContent = text;
  }

  showEnd(state: MatchState, homeName: string, awayName: string): void {
    const [h, a] = state.scores;
    const hp = totalPoints(h);
    const ap = totalPoints(a);
    const title =
      hp === ap ? 'A Draw!' : hp > ap ? `${homeName} Win!` : `${awayName} Win!`;
    $('end-title').textContent = title;
    $('end-score').innerHTML =
      `<div>${homeName.toUpperCase()} &nbsp; <b>${scoreString(h)}</b></div>` +
      `<div>${awayName.toUpperCase()} &nbsp; <b>${scoreString(a)}</b></div>`;
    const marks = state.players.reduce((n, p) => n + (p.distanceRun > 0 ? 0 : 0), 0);
    void marks;
    $('end-stats').innerHTML =
      `Total points: ${hp} — ${ap}<br>` +
      `Quarter length: ${state.settings.quarterSeconds / 60} min · Difficulty: ${state.settings.difficulty}`;
    this.show('end');
  }
}

// ------------------------------------------------------------ touch buttons

export function createTouchButtons(container: HTMLElement): Map<string, HTMLElement> {
  const els = new Map<string, HTMLElement>();
  for (const [key, b] of Object.entries(TOUCH_BUTTONS)) {
    const el = document.createElement('div');
    el.className = 'touch-btn';
    el.textContent = key === 'switchPlayer' ? 'SWITCH' : key.toUpperCase();
    el.style.left = `${b.x * 100}%`;
    el.style.top = `${b.y * 100}%`;
    el.style.width = `${b.r * 2 * 100}vmin`;
    el.style.height = `${b.r * 2 * 100}vmin`;
    el.style.transform = 'translate(-50%, -50%)';
    container.appendChild(el);
    els.set(key, el);
  }
  return els;
}

export function teamOf(state: MatchState, team: TeamId): { name: string } {
  void state;
  return { name: team === 0 ? 'Home' : 'Away' };
}
