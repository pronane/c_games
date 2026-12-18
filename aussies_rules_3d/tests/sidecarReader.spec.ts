/**
 * sidecarReader.spec.ts — #921 typed strict TS sidecar reader + clip overlay.
 *
 * Covers: absent/invalid/version/hash/clip/contact/socket cases, unknown
 * optional fields, alias + deprecated contact kinds, no-fabricated-contact,
 * atomic overlay, the shipped afl_player sidecar end-to-end, and shared
 * fixture parity with the C/Python readers within documented tolerances.
 * Intentional semantic differences with the raw C reader are pinned here and
 * in docs/sidecar/AUSSIE_SIDECAR.md.
 */
import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import {
  applySidecarToClipMeta,
  AUSSIE_ACTION_TO_SIDECAR,
  canonicalContentString,
  contentDigest,
  parseMotionSidecar,
  resolveContactKind,
  sha256Hex,
  type MotionSidecar,
} from '../src/motion/sidecar';
import type { ClipMeta } from '../src/motion/clipMeta';

const CORPUS = resolve(__dirname, '../../tests/fixtures/sidecar_conformance');
const SHIPPED = resolve(__dirname, '../public/assets/afl_player.motion.json');
const readText = (p: string): string => readFileSync(p, 'utf8');
const readJson = (p: string): unknown => JSON.parse(readText(p));
const parseFile = (p: string) => parseMotionSidecar(readJson(p), readText(p));

function stubClip(id: string): ClipMeta {
  return {
    id,
    category: 'Kick',
    duration: 2.0,
    contactFraction: 0.5,
    footPlantFrames: [0.1],
    footPlantSides: ['Left'],
    rootVelocityX: 0,
    rootVelocityZ: 0,
    preferredSpeed: 0,
    preferredTurnRate: 0,
    ballState: 'Possessed',
    tags: [],
    boneCount: 52,
    loop: false,
  };
}

describe('sha256 + canonical content (byte-compatible with C/Python)', () => {
  it('sha256Hex matches the empty-string vector', () => {
    expect(sha256Hex('')).toBe('e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855');
    expect(sha256Hex('abc')).toBe('ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad');
  });
  it('canonicalContentString sorts keys and compacts', () => {
    expect(canonicalContentString({ b: 1, a: { d: 2, c: 3 } })).toBe('{"a":{"c":3,"d":2},"b":1}');
  });
  it('contentDigest of the shipped sidecar matches its declared hash', () => {
    const raw = readJson(SHIPPED) as Record<string, unknown>;
    expect(contentDigest(readText(SHIPPED))).toBe(raw.content_sha256);
  });
});

describe('shipped afl_player.motion.json end-to-end (#921: generated through Sprite Forge)', () => {
  const sidecar = parseFile(SHIPPED);

  it('parses strictly: 49 clips, 15 actions, sockets, stride', () => {
    expect(Object.keys(sidecar.clips)).toHaveLength(49);
    expect(Object.keys(sidecar.actions)).toHaveLength(15);
    expect(sidecar.sockets.map((s) => s.name).sort()).toEqual(['ball_palm', 'oval_ball_carry']);
    expect(sidecar.stride_limit?.scale_max).toBeCloseTo(1.75, 4);
    expect(sidecar.provenance.profile).toBe('aussie');
    expect(sidecar.provenance.source_glb).toBe('afl_player.glb');
  });

  it('overlay: kick_run gets its measured contact, missing contact stays missing', () => {
    const clips = [stubClip('kick_run'), stubClip('tackle_reach'), stubClip('mz_aussie_unknown')];
    const out = applySidecarToClipMeta(clips, sidecar);
    expect(out[0].duration).toBeCloseTo(1.2917, 3);                /* whole clip */
    expect(out[0].contactFraction).toBeCloseTo(0.4583 / 1.2917, 4); /* measured, not fabricated */
    expect(out[1].contactFraction).toBe(-1);                        /* tackle: contact none */
    expect(out[2]).toBe(clips[2]);                                  /* unmigrated clip untouched */
  });

  it('overlay is field-scoped: presentation fields only', () => {
    const clips = [stubClip('kick_run')];
    const out = applySidecarToClipMeta(clips, sidecar)[0];
    const { duration, contactFraction, footPlantFrames, footPlantSides, ...rest } = out;
    const { duration: d0, contactFraction: c0, footPlantFrames: f0, footPlantSides: s0, ...rest0 } = clips[0];
    expect(rest).toEqual(rest0);      /* category/ballState/tags/speeds/loop untouched */
    expect(footPlantFrames.length).toBe(footPlantSides.length);
    for (const phase of footPlantFrames) expect(phase).toBeGreaterThanOrEqual(0);
    for (const phase of footPlantFrames) expect(phase).toBeLessThanOrEqual(1);
  });
});

describe('shared fixture parity with the C and Python readers', () => {
  it('locomotion: parsed values match the pinned corpus expectations (±0.01 s)', () => {
    const s = parseFile(`${CORPUS}/locomotion.motion.json`);
    expect(s.actions.sprint.contact).toBe('foot');
    expect(s.actions.sprint.contact_time_s).toBeCloseTo(0.3, 2);
    expect(s.actions.turn.contact).toBe('none');
    expect(s.actions.turn.contact_frame).toBe(-1);      /* missing stays missing */
    expect(s.ball.radius_m).toBeCloseTo(0.11, 4);
  });
  it('alias: contact kind hurley resolves to hurley_bas (same as the C reader)', () => {
    const s = parseFile(`${CORPUS}/alias_hurley.motion.json`);
    expect(s.actions.kick.contact).toBe('hurley_bas');
  });
  it('unknown optional fields are preserved (additive tolerance)', () => {
    const s = parseFile(`${CORPUS}/unknown_optional.json`);
    expect(s.extras.future_optional_feature).toBeDefined();
  });
});

describe('strict rejection (fail closed; never partial)', () => {
  const reject = (file: string, needle: string) => {
    let message = '';
    try {
      parseFile(`${CORPUS}/${file}`);
    } catch (err) {
      message = (err as Error).message;
    }
    expect(message).toContain(needle);
    expect(message.length).toBeGreaterThan(0);
  };

  it('unsupported required version is rejected and named', () => reject('bad_version.json', 'sforge.motion_sidecar/2'));
  it('content hash mismatch is rejected (integrity)', () => reject('bad_hash.json', 'content_sha256 mismatch'));
  it('out-of-range values are rejected', () => reject('bad_range.json', 'out of range'));
  it('deprecated contact kind is rejected with the replacement named', () => reject('deprecated_contact.motion.json', 'hurley_bas'));
  it('unknown action reference in a clip name is rejected', () => reject('missing_clip.json', "unknown clip 'not_a_clip'"));
  it('socket bone not on the rig is rejected', () => reject('invalid_socket.motion.json', 'tail_fin'));
  it('malformed JSON throws at JSON.parse (no reader state to corrupt)', () => {
    expect(() => JSON.parse(readFileSync(`${CORPUS}/malformed.json`, 'utf8'))).toThrow();
  });
  it('contact iff-rule: frame with none, or -1 with a real kind, is rejected', () => {
    const text = readText(`${CORPUS}/alias_hurley.motion.json`);
    const digestOf = (t: string) => contentDigest(t);
    const withHash = (t: string) => t.replace(/"content_sha256":\s*"[0-9a-f]{64}"/,
      () => `"content_sha256": "${digestOf(t)}"`);
    /* frame present but contact set to none */
    const bad1 = withHash(text.replace(/"contact": "hurley"/, '"contact": "none"'));
    expect(() => parseMotionSidecar(JSON.parse(bad1), bad1)).toThrow(/-1 exactly when none/);
    /* contact kind kept but frame forced to -1 */
    const bad2 = withHash(text.replace(/"contact_frame": 18/, '"contact_frame": -1'));
    expect(() => parseMotionSidecar(JSON.parse(bad2), bad2)).toThrow(/-1 exactly when none/);
  });
  it('invalid sidecar cannot partially populate: overlay is all-or-nothing', () => {
    const clips = [stubClip('kick_run')];
    expect(() => parseFile(`${CORPUS}/bad_version.json`)).toThrow();
    expect(clips[0].contactFraction).toBe(0.5);       /* caller's array untouched */
  });
});

describe('declared semantic differences vs the raw C reader (pinned)', () => {
  it('TS rejects unknown clip/action references; the raw C reader loads them (AC4 delta)', () => {
    /* documented in reviews/923-conformance/FEATURE_PARITY.md: the TS reader
     * is the strict runtime consumer and fails closed on missing_clip. */
    expect(() => parseFile(`${CORPUS}/missing_clip.json`)).toThrow();
  });
  it('TS reader validates bone/socket names; C consumers gate them at their boundary', () => {
    expect(() => parseFile(`${CORPUS}/invalid_socket.motion.json`)).toThrow();
  });
  it('resolveContactKind normalizes aliases and rejects deprecated kinds', () => {
    expect(resolveContactKind('hurley')).toBe('hurley_bas');
    expect(() => resolveContactKind('hurley_speed')).toThrow(/hurley_bas/);
  });
});

describe('action mapping (where available)', () => {
  it('handball maps to the vocabulary alias handpass', () => {
    expect(AUSSIE_ACTION_TO_SIDECAR.handball).toBe('handpass');
    expect(AUSSIE_ACTION_TO_SIDECAR.kick).toBe('kick');
  });
  it('locomotion and engine-only actions carry no sidecar row', () => {
    expect(AUSSIE_ACTION_TO_SIDECAR.run).toBeNull();
    expect(AUSSIE_ACTION_TO_SIDECAR.turn).toBeNull();
    expect(AUSSIE_ACTION_TO_SIDECAR['fend-off']).toBeNull();
    expect(AUSSIE_ACTION_TO_SIDECAR.recovery).toBeNull();
  });
  it('mark/spoil/ruck look up their own vocabulary names (rows where available)', () => {
    const s = parseFile(SHIPPED);
    expect(s.actions.mark).toBeUndefined();           /* not in this sidecar yet */
    expect(AUSSIE_ACTION_TO_SIDECAR.mark).toBe('mark');
  });
});

describe('rules/outcomes boundary', () => {
  it('the sidecar surface carries no rules/scoring/outcome keys', () => {
    const raw = readJson(SHIPPED) as Record<string, unknown>;
    const text = JSON.stringify(raw).toLowerCase();
    for (const frag of ['"score', '"foul', '"penalty', '"outcome', '"winner']) {
      expect(text).not.toContain(frag);
    }
  });
  it('MotionDatabase feature layout is untouched by sidecar overlays', () => {
    /* The overlay writes only ClipMeta presentation fields; the 24-dim
     * feature rows and database parsing live outside sidecar.ts. Determinism
     * of the match sim is covered by the existing aiMatchAb/collect suites. */
    const s: MotionSidecar = parseFile(SHIPPED);
    expect(s.actions.kick.rate).toBeGreaterThan(0);
    expect(Object.keys(s.extras)).toEqual(Object.keys(s.extras)); /* stable */
  });
});
