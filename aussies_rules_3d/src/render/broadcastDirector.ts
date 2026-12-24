/**
 * Event-driven TV broadcast director (#695):
 * - Automatic camera/mode hints on goals, behinds, marks, free kicks, and ball-ups
 * - Lower-third player & event graphics (score, disposals, mark/free context)
 * - The siren: folded into the score card that beat it, or a card of its own
 * - Quarter-time / Half-time / Three-quarter-time / Full-time broadcast summary
 */
import { scoreString, type FreeKickReason, type MatchEvent, type MatchState } from '../rules/types';
import type { CameraMode, ViewName } from './camera';

export interface LowerThirdGraphic {
  badge: string;
  title: string;
  subtitle: string;
  accent: string;
  remaining: number;
}

export interface QuarterSummaryGraphic {
  title: string;
  homeLine: string;
  awayLine: string;
  remaining: number;
}

export interface DirectorTeams {
  homeName: string;
  awayName: string;
}

const FREE_KICK_LABELS: Record<Exclude<FreeKickReason, 'mark'>, string> = {
  holdingTheBall: 'HOLDING THE BALL',
  runningTooFar: 'RAN TOO FAR',
  highTackle: 'HIGH TACKLE',
  pushInTheBack: 'PUSH IN THE BACK',
  holdingTheMan: 'HOLDING THE MAN',
  throwing: 'THROWING THE BALL',
  trip: 'TRIPPING',
  kickInDanger: 'KICKING IN DANGER',
  charge: 'CHARGING',
  outOnTheFull: 'OUT ON THE FULL',
  lastDisposalOOB: 'LAST DISPOSAL OUT OF BOUNDS',
  deliberateOOB: 'DELIBERATE OUT OF BOUNDS',
  deliberateRushedBehind: 'DELIBERATE RUSHED BEHIND',
  interferenceAfterMark: '50 M PENALTY',
  protectedArea: '50 M PENALTY',
  thirdManUp: 'THIRD MAN UP',
  ruckCrossedCentre: 'RUCK CROSSED THE LINE',
  kickInNotCleared: 'KICK-IN TOO SLOW',
  advantage: 'ADVANTAGE',
};

/** How long the set-shot view stays after the ball leaves the boot. */
const SET_SHOT_LINGER_S = 2.2;

export class BroadcastDirector {
  lowerThird: LowerThirdGraphic | null = null;
  quarterSummary: QuarterSummaryGraphic | null = null;
  recommendedMode: CameraMode = 'broadcast';
  recommendedView: ViewName | null = null;
  private modeHold = 0;
  private viewHold = 0;
  private playerDisposals = new Map<number, number>();
  private playerGoals = new Map<number, number>();
  private playerMarks = new Map<number, number>();

  reset(): void {
    this.lowerThird = null;
    this.quarterSummary = null;
    this.recommendedMode = 'broadcast';
    this.recommendedView = null;
    this.modeHold = 0;
    this.viewHold = 0;
    this.playerDisposals.clear();
    this.playerGoals.clear();
    this.playerMarks.clear();
  }

  update(
    dt: number,
    events: MatchEvent[],
    state: MatchState,
    teams: DirectorTeams,
  ): { queueReplay: boolean } {
    let queueReplay = false;
    if (this.lowerThird) {
      this.lowerThird.remaining -= dt;
      if (this.lowerThird.remaining <= 0) this.lowerThird = null;
    }
    if (this.quarterSummary) {
      this.quarterSummary.remaining -= dt;
      if (this.quarterSummary.remaining <= 0) this.quarterSummary = null;
    }
    if (this.modeHold > 0) {
      this.modeHold -= dt;
      if (this.modeHold <= 0) this.recommendedMode = 'broadcast';
    }
    if (this.viewHold > 0) {
      this.viewHold -= dt;
      if (this.viewHold <= 0) this.recommendedView = null;
    }

    const playerById = (id?: number) =>
      id !== undefined ? state.players.find((p) => p.id === id) ?? null : null;
    const teamLabel = (team?: 0 | 1) =>
      team === 0 ? teams.homeName : team === 1 ? teams.awayName : 'MATCH';

    for (const e of events) {
      switch (e.type) {
        case 'stat': {
          if (e.playerId !== undefined && (e.text === 'kick' || e.text === 'handball')) {
            this.playerDisposals.set(e.playerId, (this.playerDisposals.get(e.playerId) ?? 0) + 1);
          }
          break;
        }
        case 'goal': {
          const p = playerById(e.playerId);
          if (p) this.playerGoals.set(p.id, (this.playerGoals.get(p.id) ?? 0) + 1);
          const goals = p ? this.playerGoals.get(p.id) ?? 1 : 1;
          const disp = p ? this.playerDisposals.get(p.id) ?? 0 : 0;
          this.lowerThird = {
            badge: 'GOAL',
            title: p ? `#${p.number} ${p.name}` : teamLabel(e.team),
            subtitle: `${teamLabel(e.team)} · ${scoreString(state.scores[e.team ?? 0])}${p ? ` · ${goals}G ${disp}D` : ''}`,
            accent: '#ffd23f',
            remaining: 3.4,
          };
          this.recommendedMode = 'celebration';
          this.modeHold = 3.6;
          queueReplay = true;
          break;
        }
        case 'behind': {
          this.lowerThird = {
            badge: 'BEHIND',
            title: teamLabel(e.team),
            subtitle: `${scoreString(state.scores[0])} vs ${scoreString(state.scores[1])}`,
            accent: '#7fd0ff',
            remaining: 2.5,
          };
          this.recommendedView = 'behind';
          this.viewHold = 1.8;
          break;
        }
        case 'mark': {
          const p = playerById(e.playerId);
          if (p) this.playerMarks.set(p.id, (this.playerMarks.get(p.id) ?? 0) + 1);
          const marks = p ? this.playerMarks.get(p.id) ?? 1 : 1;
          this.lowerThird = {
            badge: 'MARK',
            title: p ? `#${p.number} ${p.name}` : teamLabel(e.team),
            subtitle: `${teamLabel(e.team)} · ${marks} mark${marks === 1 ? '' : 's'}`,
            accent: '#8cf0a5',
            remaining: 2.6,
          };
          if (p && Math.abs(p.x) > 45) {
            this.recommendedMode = 'setShot';
            this.modeHold = 1.6;
          }
          break;
        }
        case 'freeKick': {
          const reason = FREE_KICK_LABELS[e.text as keyof typeof FREE_KICK_LABELS] ?? '';
          // A mark is announced as a free kick too, and has a card of its own.
          if (e.text !== 'mark') this.lowerThird = {
            badge: 'FREE KICK',
            title: teamLabel(e.team),
            subtitle: reason,
            accent: '#ff9f43',
            remaining: 2.6,
          };
          if (state.freeKick?.isSetShot) {
            this.recommendedMode = 'setShot';
            this.modeHold = 2.4;
          }
          break;
        }
        case 'centreBallUp':
        case 'ballUp':
        case 'throwIn': {
          const title =
            e.type === 'centreBallUp' ? 'CENTRE BALL-UP' :
            e.type === 'throwIn' ? 'BOUNDARY THROW-IN' : 'BALL UP';
          this.lowerThird = {
            badge: 'CONTEST',
            title,
            subtitle: `Q${state.clock.quarter}`,
            accent: '#cfe3ff',
            remaining: 2.0,
          };
          if (e.type === 'centreBallUp') {
            this.recommendedView = 'wing';
            this.viewHold = 1.8;
          }
          break;
        }
        case 'quarterEnd': {
          const q = state.clock.quarter;
          const title =
            q === 1 ? 'QUARTER TIME' :
            q === 2 ? 'HALF TIME' :
            q === 3 ? 'THREE-QUARTER TIME' : 'FULL TIME';
          this.quarterSummary = {
            title,
            homeLine: `${teams.homeName.toUpperCase()}  ${scoreString(state.scores[0])}`,
            awayLine: `${teams.awayName.toUpperCase()}  ${scoreString(state.scores[1])}`,
            remaining: 4.5,
          };
          this.recommendedView = 'aerial';
          this.viewHold = 2.8;
          break;
        }
        case 'siren': {
          // The siren event also fires on ordinary mid-quarter scores (the engine
          // emits it from the score celebration), so it is only news when the clock
          // has actually expired - or when it is the final siren.
          const finalSiren = e.text === 'final';
          const beaten = state.clock.secondsRemaining <= 0;
          if (!finalSiren && !beaten) break;
          const card = this.lowerThird;
          if (!finalSiren && card && (card.badge === 'GOAL' || card.badge === 'BEHIND') && card.remaining > 1.2) {
            // The score is the story and the siren is its context: a SIREN card that
            // replaced the goal card would name the wrong moment.
            card.subtitle = `${card.subtitle} · AFTER THE SIREN`;
            break;
          }
          this.lowerThird = {
            badge: 'SIREN',
            title: finalSiren ? 'THE FINAL SIREN' : 'SIREN',
            subtitle: finalSiren ? 'Full time' : e.text === 'quarter' ? 'This kick still counts' : 'The score counts',
            accent: '#ff6b6b',
            remaining: finalSiren ? 3.0 : 2.6,
          };
          break;
        }
      }
    }

    if (state.phase === 'freeKick' && state.freeKick?.isSetShot && this.recommendedMode !== 'celebration') {
      this.recommendedMode = 'setShot';
      // Topped up while he lines it up, so it always runs out once the kick is away.
      this.modeHold = Math.max(this.modeHold, SET_SHOT_LINGER_S);
    }
    return { queueReplay };
  }
}
