/**
 * Moves and ball handling for a match nobody is playing: the spectator view, the match behind the
 * menu and recordings. It plays the same marks, kicks, handballs, tackles and pick-ups as a match
 * with a human in it, and keeps the ball in the hands of whoever holds it. Drawing only: it reads
 * the simulation and never changes it.
 */
import type { MatchEvent, MatchState } from '../rules/types';
import type { BallReadability } from './ballReadability';
import { getPlayerContactBoneWorldPos, markStyle, triggerOneShot, triggerSpoil, triggerTackle, type PlayerView } from './players';
import { ReleaseVisual, type Vec3Like } from './releaseVisual';
import type * as THREE from 'three';

type Contact = { playerId: number; kind: 'kick' | 'handball' | 'catch' };

export class WatchedMatch {
  private release = new ReleaseVisual();
  private contact: Contact | null = null;
  private ballY = 0;
  private ballMode = '';
  private holderId: number | null = null;

  /** Call before each simulation tick. */
  before(state: MatchState): void {
    this.ballY = state.ball.y;
    this.ballMode = state.ball.mode;
    if (state.ball.mode === 'held') this.holderId = state.ball.holderId;
  }

  /** Call after each tick with the events it returned. */
  after(state: MatchState, events: readonly MatchEvent[], views: Map<number, PlayerView>): void {
    let marked = false;
    for (const e of events) {
      const id = e.playerId;
      const view = id === undefined ? undefined : views.get(id);
      if (id === undefined || !view) continue;
      if (e.type === 'mark' && !marked) {
        marked = true;
        triggerOneShot(view, markStyle(this.ballY));
        this.contact = { playerId: id, kind: 'catch' };
      } else if (e.type === 'tackle') {
        triggerTackle(views, state, id, this.holderId);
      } else if (e.type === 'stat' && e.text === 'spoil') {
        triggerSpoil(view);
      } else if (e.type === 'stat' && (e.text === 'kick' || e.text === 'handball')) {
        triggerOneShot(view, e.text);
        this.contact = { playerId: id, kind: e.text };
      }
    }
    const b = state.ball;
    if (this.ballMode !== 'held' && b.mode === 'held' && b.holderId !== null && !marked) {
      const view = views.get(b.holderId);
      if (view && this.ballY < 1.15) triggerOneShot(view, 'pickup');
      this.contact = { playerId: b.holderId, kind: 'catch' };
    }
  }

  /** Place the ball, once the players have been posed for this frame. */
  drawBall(mesh: THREE.Object3D, readability: BallReadability, state: MatchState, views: Map<number, PlayerView>, dt: number): void {
    const b = state.ball;
    const last: Vec3Like = { x: mesh.position.x, y: mesh.position.y, z: mesh.position.z };
    const holder = b.mode === 'held' && b.holderId !== null ? state.players.find((p) => p.id === b.holderId) ?? null : null;
    let hands: Vec3Like | null = null;
    if (holder) {
      const windup = holder.disposalWindup;
      const drop = windup?.kind === 'kick'
        ? Math.min(1, Math.max(0, 1 - windup.remaining / Math.max(0.05, windup.duration))) * 0.72 : 0;
      hands = getPlayerContactBoneWorldPos(views.get(holder.id), drop > 0 ? 'kick' : 'carry', drop);
    }
    if (this.contact) {
      const c = this.contact;
      this.contact = null;
      if (c.kind === 'catch') this.release.start(last, hands ?? b, 0.1);
      else this.release.start(getPlayerContactBoneWorldPos(views.get(c.playerId), c.kind, 1) ?? last, b, 0.13);
    }
    const smoothed = this.release.isActive ? this.release.step(dt, hands ?? b) : null;
    if (holder) readability.updateTransform(mesh as THREE.Group, b, dt, holder, smoothed ?? hands);
    else readability.updateTransform(mesh as THREE.Group, b, dt, null, null, smoothed);
  }
}
