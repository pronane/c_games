/**
 * Contact-phase alignment helpers for Arena Motion clips (#675 / #692).
 *
 * `afl_motion.json` retains `contactFraction: -1` on `mz_aussie_*` clips until
 * the offline baker authors provenance-backed contact annotations (asserted by
 * `tests/ownedClips.spec.ts`). Meanwhile, forward-kinematic inspection of
 * `public/assets/gaelic_player.glb` establishes the exact pose phase where
 * the kicking boot, punching fist, or catching/scooping hands reach contact.
 *
 * `amActionTime` mirrors `shared/arena_motion/arena_motion.c:am_action_time`
 * so wind-up windows compress smoothly onto the authoritative contact deadline
 * rather than clamping at 3x speed from phase 0.
 */
import type { ClipMeta } from './clipMeta';

/** FK-measured contact phase (0..1) on owned `mz_aussie_*` clips in `gaelic_player.glb`. */
export const MEASURED_CLIP_CONTACT_PHASE: Readonly<Record<string, number>> = {
  mz_aussie_drop_punt: 0.48,
  mz_aussie_set_shot: 0.63,
  mz_aussie_snap: 0.52,
  mz_aussie_handball: 0.28,
  mz_aussie_mark: 0.25,
  mz_aussie_speccy: 0.35,
  mz_aussie_ruck_tap: 0.42,
  mz_aussie_pick_up: 0.35,
  mz_aussie_bounce: 0.43,
};

/** Return the authored contactFraction when present, else the FK-measured phase, or -1. */
export function effectiveContactFraction(
  clip: Pick<ClipMeta, 'id' | 'contactFraction'> | null | undefined,
): number {
  if (!clip) return -1;
  if (clip.contactFraction >= 0 && clip.contactFraction <= 1) return clip.contactFraction;
  const measured = MEASURED_CLIP_CONTACT_PHASE[clip.id];
  return typeof measured === 'number' && measured >= 0 && measured <= 1 ? measured : -1;
}

/**
 * Exact TypeScript counterpart of `shared/arena_motion/arena_motion.c:am_action_time`:
 * maps an authoritative action clock `[0, deadline]` onto `[entry, contact]` and
 * then continues at `rateAfter` until `clipEnd`. Returns `null` on invalid inputs.
 */
export function amActionTime(
  elapsed: number,
  deadline: number,
  entry: number,
  contact: number,
  rateAfter: number,
  clipEnd: number,
): number | null {
  if (
    !Number.isFinite(elapsed) || !Number.isFinite(deadline) || !Number.isFinite(entry) ||
    !Number.isFinite(contact) || !Number.isFinite(rateAfter) || !Number.isFinite(clipEnd) ||
    elapsed < 0 || deadline <= 0 || entry < 0 || contact < entry ||
    clipEnd < contact || rateAfter < 0
  ) {
    return null;
  }
  const t = elapsed < deadline
    ? entry + (contact - entry) * (elapsed / deadline)
    : contact + (elapsed - deadline) * rateAfter;
  return Math.min(t, clipEnd);
}

/**
 * Entry phase (0..1) so a wind-up of `secondsUntilContact` reaches the clip's
 * contact frame smoothly without overshooting or stalling behind a 3x rate cap.
 */
export function computeWindupEntryPhase(
  clip: Pick<ClipMeta, 'id' | 'contactFraction' | 'duration'>,
  secondsUntilContact: number,
  leadMultiplier = 1.15,
): number {
  const contact = effectiveContactFraction(clip);
  if (contact <= 0 || clip.duration <= 1e-6 || secondsUntilContact <= 0.001) return 0;
  const span = Math.min(contact, (secondsUntilContact * leadMultiplier) / clip.duration);
  return Math.max(0, Math.min(contact, contact - span));
}

/**
 * Immediate strike phase (0..1) for un-wound disposals / catches / pickups so
 * the rendered limb starts right at the contact frame and plays follow-through.
 */
export function computeReleasePhase(
  clip: Pick<ClipMeta, 'id' | 'contactFraction' | 'duration'>,
  preLeadSeconds = 0.03,
): number {
  const contact = effectiveContactFraction(clip);
  if (contact <= 0 || clip.duration <= 1e-6) return 0;
  const lead = Math.min(contact, Math.max(0, preLeadSeconds) / clip.duration);
  return Math.max(0, Math.min(0.95, contact - lead));
}
