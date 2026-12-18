/**
 * sidecar.ts — #921 typed strict TypeScript reader for `sforge.motion_sidecar/1`.
 *
 * Boundary (docs/sidecar/AUSSIE_SIDECAR.md): the sidecar is shared authored
 * data. Sport rules, contest policy, ball outcomes and simulation timing stay
 * in Aussie game code — this module only validates sidecars and maps their
 * values onto presentation clip metadata (ClipMeta).
 *
 * Cross-language contract (docs/architecture/CROSS_LANGUAGE_MOTION_CONTRACT.md):
 *  - unknown OPTIONAL fields are preserved (`extras`) and tolerated;
 *  - unknown REQUIRED versions/ids are rejected (fail closed) with a
 *    diagnostic naming the field;
 *  - invalid data never partially populates anything: parsing is
 *    build-then-throw, and overlays return a complete new array or throw;
 *  - missing contact stays missing (`contact: none` / `contact_frame: -1`);
 *    contact frames are never fabricated.
 */
import { MotionFormatError, type ClipMeta, type FootSide } from './clipMeta';

export const SIDECAR_SCHEMA = 'sforge.motion_sidecar/1';

/** Canonical contact kinds (shared/arena_motion/motion_vocabulary.json). */
export const CONTACT_KINDS = ['none', 'foot', 'hand', 'hand_reach', 'head_reach', 'hurley_bas'] as const;
export type ContactKind = (typeof CONTACT_KINDS)[number];

/** Aliases resolve to canonical kinds; deprecated kinds are rejected with a
 * migration hint and are never silently rewritten. */
const CONTACT_ALIASES: Record<string, ContactKind> = { hurley: 'hurley_bas' };
const CONTACT_DEPRECATED: Record<string, ContactKind> = { hurley_speed: 'hurley_bas' };

/** Bone-name aliases (rigs differ): canonical names are the vocabulary's. */
const BONE_ALIASES: Record<string, string> = {
  L_hand: 'hand_l', R_hand: 'hand_r', L_foot: 'foot_l', R_foot: 'foot_r',
  hip: 'pelvis', torso: 'pelvis',
};
function canonicalBone(name: string): string {
  return BONE_ALIASES[name] ?? name;
}

/** Engine action -> sidecar action name ("where available"): the vocabulary's
 * handball/handpass alias is applied; run/turn are locomotion clips and carry
 * no action row; fend-off/recovery have no sidecar vocabulary entry. */
export const AUSSIE_ACTION_TO_SIDECAR: Record<string, string | null> = {
  run: null,
  turn: null,
  kick: 'kick',
  handball: 'handpass',
  mark: 'mark',
  spoil: 'spoil',
  ruck: 'ruck',
  'fend-off': null,
  tackle: 'tackle',
  recovery: null,
};

export interface SidecarAction {
  clip: string;
  start_s: number;
  end_s: number;
  rate: number;
  contact: ContactKind;
  contact_frame: number;       /* -1 exactly when contact is 'none' */
  contact_time_s: number;      /* -1 when unknown */
  contact_bone: string;
}

export interface SidecarClip {
  duration_s: number;
  frames: number;
  fps: number;
  foot_contacts: Record<string, Array<[number, number]>>;
}

export interface SidecarSocket {
  name: string;
  bone: string;                /* canonical or rig-alias name */
}

export interface MotionSidecar {
  schema: string;
  content_sha256: string;
  provenance: {
    profile: string;
    source_glb: string;
    source_sha256: string;
    tool: string;
  };
  ball: { radius_m: number; clearance_m: number };
  rig: { joints: number; tracked: Record<string, number> };
  sockets: SidecarSocket[];
  clips: Record<string, SidecarClip>;
  actions: Record<string, SidecarAction>;
  stride_limit: { scale_max: number; speed_min_mps: number; speed_ref_mps: number } | null;
  /** Unknown OPTIONAL fields, preserved verbatim (additive tolerance). */
  extras: Record<string, unknown>;
}

function fail(msg: string): never {
  throw new MotionFormatError(msg);
}

function reqNumber(obj: Record<string, unknown>, key: string, where: string): number {
  const v = obj[key];
  if (typeof v !== 'number' || !Number.isFinite(v)) fail(`${where}.${key} must be a finite number.`);
  return v as number;
}

function reqString(obj: Record<string, unknown>, key: string, where: string): string {
  const v = obj[key];
  if (typeof v !== 'string' || !v.length) fail(`${where}.${key} must be a non-empty string.`);
  return v as string;
}

const HEX64 = /^[0-9a-f]{64}$/;

/* ---- content digest (byte-compatible with the C reader and the Python
 * producer: the raw text is compacted - whitespace removed outside strings,
 * the root-level content_sha256 property dropped - and hashed; number and
 * string tokens keep their original text, so no float round-trip drift) ---- */

/** Compact canonical text of a sidecar file (mirrors shared/gaa's
 * ms_content_digest_impl). */
export function canonicalContentText(raw: string): string {
  const out: string[] = [];
  let inString = false;
  let escaped = false;
  let depth = 0;
  let i = 0;
  const n = raw.length;
  while (i < n) {
    const ch = raw[i];
    if (inString) {
      out.push(ch);
      if (escaped) escaped = false;
      else if (ch === '\\') escaped = true;
      else if (ch === '"') inString = false;
      i++;
      continue;
    }
    if (ch === '"') {
      /* is this the root-level content_sha256 key? */
      if (depth === 1 && raw.startsWith('"content_sha256"', i)) {
        let j = i + '"content_sha256"'.length;
        while (j < n && /\s/.test(raw[j])) j++;
        if (raw[j] === ':') {
          j++;
          while (j < n && /\s/.test(raw[j])) j++;
          /* skip the value (string / number / literal) */
          if (raw[j] === '"') {
            j++;
            let esc = false;
            while (j < n) {
              const c = raw[j++];
              if (esc) esc = false;
              else if (c === '\\') esc = true;
              else if (c === '"') break;
            }
          } else {
            while (j < n && !',}] \t\r\n'.includes(raw[j])) j++;
          }
          /* drop a following comma separator too */
          while (j < n && /\s/.test(raw[j])) j++;
          if (raw[j] === ',') j++;
          i = j;
          continue;
        }
      }
      inString = true;
      out.push(ch);
      i++;
      continue;
    }
    if (ch === '{' || ch === '[') depth++;
    if (ch === '}' || ch === ']') depth--;
    if (!/\s/.test(ch)) out.push(ch);
    i++;
  }
  return out.join('');
}

/** Deterministic JSON: object keys sorted, no whitespace (for derived use). */
export function canonicalContentString(value: unknown): string {
  if (value === null || typeof value !== 'object') return JSON.stringify(value);
  if (Array.isArray(value)) return `[${value.map(canonicalContentString).join(',')}]`;
  const obj = value as Record<string, unknown>;
  const keys = Object.keys(obj).sort();
  return `{${keys.map((k) => `${JSON.stringify(k)}:${canonicalContentString(obj[k])}`).join(',')}}`;
}

/** Pure-TS SHA-256 (browser + Node safe, no dependencies). */
export function sha256Hex(input: string): string {
  const K = new Uint32Array([
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
  ]);
  const bytes = new TextEncoder().encode(input);
  const bitLen = bytes.length * 8;
  const padded = new Uint8Array(((bytes.length + 9 + 63) & ~63));
  padded.set(bytes);
  padded[bytes.length] = 0x80;
  const dv = new DataView(padded.buffer);
  dv.setUint32(padded.length - 8, Math.floor(bitLen / 0x100000000));
  dv.setUint32(padded.length - 4, bitLen >>> 0);
  const H = new Uint32Array([0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
    0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19]);
  const w = new Uint32Array(64);
  const rotr = (x: number, n: number) => (x >>> n) | (x << (32 - n));
  for (let off = 0; off < padded.length; off += 64) {
    for (let i = 0; i < 16; i++) w[i] = dv.getUint32(off + i * 4);
    for (let i = 16; i < 64; i++) {
      const s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >>> 3);
      const s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >>> 10);
      w[i] = (w[i - 16] + s0 + w[i - 7] + s1) >>> 0;
    }
    let [a, b, c, d, e, f, g, h] = H;
    for (let i = 0; i < 64; i++) {
      const S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
      const ch = (e & f) ^ (~e & g);
      const t1 = (h + S1 + ch + K[i] + w[i]) >>> 0;
      const S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
      const maj = (a & b) ^ (a & c) ^ (b & c);
      const t2 = (S0 + maj) >>> 0;
      h = g; g = f; f = e; e = (d + t1) >>> 0;
      d = c; c = b; b = a; a = (t1 + t2) >>> 0;
    }
    H[0] = (H[0] + a) >>> 0; H[1] = (H[1] + b) >>> 0; H[2] = (H[2] + c) >>> 0; H[3] = (H[3] + d) >>> 0;
    H[4] = (H[4] + e) >>> 0; H[5] = (H[5] + f) >>> 0; H[6] = (H[6] + g) >>> 0; H[7] = (H[7] + h) >>> 0;
  }
  return Array.from(H, (x) => x.toString(16).padStart(8, '0')).join('');
}

/** Digest of a sidecar file's canonical compacted text. */
export function contentDigest(rawText: string): string {
  return sha256Hex(canonicalContentText(rawText));
}

/* ---- strict parse ------------------------------------------------------ */

export function resolveContactKind(raw: string): ContactKind {
  const kind = CONTACT_KINDS.find((k) => k === raw);
  if (kind) return kind;
  const alias = CONTACT_ALIASES[raw];
  if (alias) return alias;
  const dep = CONTACT_DEPRECATED[raw];
  if (dep) fail(`contact kind '${raw}' is deprecated (use '${dep}')`);
  fail(`contact kind '${raw}' is not a known contact kind.`);
}

/**
 * Parse and strictly validate a sidecar. `rawText` is the file's original
 * text and is required: the content digest is verified over the compacted
 * text (byte-compatible with the C reader and the Python producer), so a
 * re-serialized object can never launder a mismatched file.
 */
export function parseMotionSidecar(json: unknown, rawText: string): MotionSidecar {
  if (typeof json !== 'object' || json === null || Array.isArray(json)) {
    fail('Sidecar root must be an object.');
  }
  const root = json as Record<string, unknown>;

  /* required schema/version: fail closed on anything unsupported */
  const schema = reqString(root, 'schema', 'sidecar');
  if (schema !== SIDECAR_SCHEMA) {
    fail(`Unsupported required sidecar schema '${schema}' (expected '${SIDECAR_SCHEMA}').`);
  }

  /* integrity: recomputed digest must match the declared one */
  const declaredHash = reqString(root, 'content_sha256', 'sidecar');
  if (!HEX64.test(declaredHash)) fail('sidecar.content_sha256 must be 64 lowercase hex characters.');
  const computed = contentDigest(rawText);
  if (computed !== declaredHash) {
    fail(`sidecar.content_sha256 mismatch (declared ${declaredHash}, computed ${computed}).`);
  }

  const provenanceRaw = root.provenance;
  if (typeof provenanceRaw !== 'object' || provenanceRaw === null) fail('sidecar.provenance must be an object.');
  const p = provenanceRaw as Record<string, unknown>;
  const provenance = {
    profile: reqString(p, 'profile', 'provenance'),
    source_glb: reqString(p, 'source_glb', 'provenance'),
    source_sha256: reqString(p, 'source_sha256', 'provenance'),
    tool: typeof p.tool === 'string' ? p.tool : '',
  };
  if (!HEX64.test(provenance.source_sha256)) fail('provenance.source_sha256 must be 64 lowercase hex characters.');

  const ballRaw = root.ball;
  if (typeof ballRaw !== 'object' || ballRaw === null) fail('sidecar.ball must be an object.');
  const b = ballRaw as Record<string, unknown>;
  const ball = {
    radius_m: reqNumber(b, 'radius_m', 'ball'),
    clearance_m: reqNumber(b, 'clearance_m', 'ball'),
  };
  if (ball.radius_m < 0.02 || ball.radius_m > 0.2) fail('ball.radius_m out of range [0.02,0.2].');
  if (ball.clearance_m < 0 || ball.clearance_m > 0.2) fail('ball.clearance_m out of range [0,0.2].');

  const rigRaw = root.rig;
  if (typeof rigRaw !== 'object' || rigRaw === null) fail('sidecar.rig must be an object.');
  const r = rigRaw as Record<string, unknown>;
  const joints = reqNumber(r, 'joints', 'rig');
  if (joints < 1 || joints > 512 || Math.floor(joints) !== joints) fail('rig.joints must be an integer in [1,512].');
  const trackedRaw = r.tracked;
  if (typeof trackedRaw !== 'object' || trackedRaw === null) fail('rig.tracked must be an object.');
  const tracked: Record<string, number> = {};
  for (const [k, v] of Object.entries(trackedRaw as Record<string, unknown>)) {
    if (typeof v !== 'number' || !Number.isFinite(v)) fail(`rig.tracked.${k} must be a finite joint index.`);
    tracked[k] = v;
  }

  const boneOk = (name: string, where: string): string => {
    /* Vocabulary landmarks (motion_vocabulary.json) plus the rig's own
     * tracked joints are the accepted bone surface — sockets may attach to
     * vocabulary bones beyond the tracked subset (e.g. ball_l). */
    const VOCAB_BONES = new Set(['pelvis', 'head', 'hand_l', 'hand_r',
      'foot_l', 'foot_r', 'hurley', 'ball_l', 'ball_r']);
    const canon = canonicalBone(name);
    if (!VOCAB_BONES.has(canon) && !(canon in tracked)) {
      fail(`${where}: bone '${name}' is not a known rig bone (tracked joints: ${Object.keys(tracked).join(',')}).`);
    }
    return canon;
  };

  const sockets: SidecarSocket[] = [];
  if (Array.isArray(root.sockets)) {
    for (const s of root.sockets as Record<string, unknown>[]) {
      const name = reqString(s, 'name', 'socket');
      const bone = reqString(s, 'bone', `socket '${name}'`);
      sockets.push({ name, bone: boneOk(bone, `socket '${name}'`) });
    }
  }

  const clipsRaw = root.clips;
  if (typeof clipsRaw !== 'object' || clipsRaw === null) fail('sidecar.clips must be an object.');
  const clips: Record<string, SidecarClip> = {};
  for (const [id, cRaw] of Object.entries(clipsRaw as Record<string, unknown>)) {
    if (typeof cRaw !== 'object' || cRaw === null) fail(`clips.${id} must be an object.`);
    const c = cRaw as Record<string, unknown>;
    const duration_s = reqNumber(c, 'duration_s', `clips.${id}`);
    const frames = reqNumber(c, 'frames', `clips.${id}`);
    const fps = reqNumber(c, 'fps', `clips.${id}`);
    if (duration_s <= 0 || frames < 1 || Math.floor(frames) !== frames || fps <= 0) {
      fail(`clips.${id} has invalid duration_s/frames/fps.`);
    }
    const foot_contacts: Record<string, Array<[number, number]>> = {};
    const fcRaw = c.foot_contacts;
    if (typeof fcRaw === 'object' && fcRaw !== null) {
      for (const [bone, ranges] of Object.entries(fcRaw as Record<string, unknown>)) {
        boneOk(bone, `clips.${id}.foot_contacts`);
        if (!Array.isArray(ranges)) fail(`clips.${id}.foot_contacts.${bone} must be an array.`);
        foot_contacts[bone] = (ranges as unknown[]).map((range) => {
          if (!Array.isArray(range) || range.length !== 2 ||
              (range as unknown[]).some((n) => typeof n !== 'number' || Math.floor(n as number) !== n)) {
            fail(`clips.${id}.foot_contacts.${bone} ranges must be integer [start,end] pairs.`);
          }
          const [a, z] = range as [number, number];
          if (a < 0 || z < a || z >= frames) fail(`clips.${id}.foot_contacts.${bone} range [${a},${z}] outside [0,${frames - 1}].`);
          return [a, z] as [number, number];
        });
      }
    }
    clips[id] = { duration_s, frames, fps, foot_contacts };
  }
  if (!Object.keys(clips).length) fail('sidecar.clips must declare at least one clip.');

  const actionsRaw = root.actions;
  if (typeof actionsRaw !== 'object' || actionsRaw === null) fail('sidecar.actions must be an object.');
  const actions: Record<string, SidecarAction> = {};
  for (const [name, aRaw] of Object.entries(actionsRaw as Record<string, unknown>)) {
    if (typeof aRaw !== 'object' || aRaw === null) fail(`actions.${name} must be an object.`);
    const a = aRaw as Record<string, unknown>;
    const clip = reqString(a, 'clip', `actions.${name}`);
    const clipRow = clips[clip];
    if (!clipRow) fail(`actions.${name} references unknown clip '${clip}'.`);
    const start_s = reqNumber(a, 'start_s', `actions.${name}`);
    const end_s = reqNumber(a, 'end_s', `actions.${name}`);
    const rate = reqNumber(a, 'rate', `actions.${name}`);
    if (start_s < 0 || end_s <= start_s || rate <= 0) fail(`actions.${name} has invalid start_s/end_s/rate.`);
    const contact = resolveContactKind(reqString(a, 'contact', `actions.${name}`));
    const contact_frame = a.contact_frame === undefined ? -1 : reqNumber(a, 'contact_frame', `actions.${name}`);
    if (!Number.isInteger(contact_frame) || contact_frame < -1 || contact_frame >= clipRow.frames) {
      fail(`actions.${name}.contact_frame ${contact_frame} out of range [-1,${clipRow.frames - 1}].`);
    }
    /* missing contact stays missing: frame -1 exactly when kind is none */
    if ((contact_frame < 0) !== (contact === 'none')) {
      fail(`actions.${name}.contact_frame ${contact_frame} inconsistent with contact '${contact}' (-1 exactly when none).`);
    }
    const contact_bone = a.contact_bone === undefined ? ''
      : (typeof a.contact_bone === 'string'
        ? a.contact_bone
        : fail(`actions.${name}.contact_bone must be a string.`));
    let contact_time_s = a.contact_time_s === undefined ? -1 : reqNumber(a, 'contact_time_s', `actions.${name}`);
    if (contact_frame >= 0) {
      if (!contact_bone) fail(`actions.${name}.contact_frame ${contact_frame} requires contact_bone.`);
      boneOk(contact_bone, `actions.${name}.contact_bone`);
      if (contact_time_s < 0) contact_time_s = contact_frame / clipRow.fps;
    }
    actions[name] = { clip, start_s, end_s, rate, contact, contact_frame, contact_time_s, contact_bone };
  }
  if (!Object.keys(actions).length) fail('sidecar.actions must declare at least one action.');

  let stride_limit: MotionSidecar['stride_limit'] = null;
  if (root.stride_limit !== undefined) {
    const s = root.stride_limit as Record<string, unknown>;
    if (typeof s !== 'object' || s === null) fail('sidecar.stride_limit must be an object.');
    stride_limit = {
      scale_max: reqNumber(s, 'scale_max', 'stride_limit'),
      speed_min_mps: reqNumber(s, 'speed_min_mps', 'stride_limit'),
      speed_ref_mps: reqNumber(s, 'speed_ref_mps', 'stride_limit'),
    };
    if (stride_limit.scale_max < 1 || stride_limit.speed_ref_mps <= 0) fail('stride_limit values out of range.');
  }

  /* unknown OPTIONAL fields are preserved (additive tolerance) */
  const known = new Set(['schema', 'content_sha256', 'provenance', 'ball', 'rig',
    'sockets', 'clips', 'actions', 'stride_limit']);
  const extras: Record<string, unknown> = {};
  for (const [k, v] of Object.entries(root)) if (!known.has(k)) extras[k] = v;

  return {
    schema, content_sha256: declaredHash, provenance, ball,
    rig: { joints, tracked }, sockets, clips, actions, stride_limit, extras,
  };
}

/* ---- clip-metadata overlay (gradual per-clip migration) ---------------- */

/**
 * Map validated sidecar values onto the runtime clip metadata. Only fields the
 * sidecar actually carries change; per-clip and per-field, so migration is
 * gradual. Missing contact stays missing (contactFraction remains -1). The
 * function is atomic: it returns a complete new array or throws — invalid
 * data can never partially populate the runtime database.
 */
export function applySidecarToClipMeta(clips: ClipMeta[], sidecar: MotionSidecar): ClipMeta[] {
  return clips.map((meta) => {
    const sc = sidecar.clips[meta.id];
    if (!sc) return meta;                    /* clip not migrated yet */
    const out: ClipMeta = { ...meta, duration: sc.duration_s };

    /* foot-contact phases from the sidecar's measured foot contacts */
    const phases: number[] = [];
    const sides: FootSide[] = [];
    for (const bone of ['foot_l', 'foot_r']) {
      const ranges = sc.foot_contacts[bone] ?? [];
      for (const [a, z] of ranges) {
        const mid = (a + z) / 2;
        const phase = sc.frames > 1 ? mid / (sc.frames - 1) : 0;
        if (phase < 0 || phase > 1) fail(`clips.${meta.id}: derived foot phase ${phase} outside [0,1].`);
        phases.push(phase);
        sides.push(bone === 'foot_l' ? 'Left' : 'Right');
      }
    }
    if (phases.length) {
      out.footPlantFrames = phases;
      out.footPlantSides = sides;
    }

    /* contact fraction from the clip's contact-bearing action rows: the clip
     * keeps -1 (missing) when no row carries contact data — never fabricate */
    let contactFraction = -1;
    for (const row of Object.values(sidecar.actions)) {
      if (row.clip !== meta.id) continue;
      if (row.contact === 'none' || row.contact_frame < 0 || row.contact_time_s < 0) continue;
      contactFraction = row.contact_time_s / sc.duration_s;
      if (!(contactFraction >= 0 && contactFraction <= 1)) {
        fail(`clips.${meta.id}: derived contactFraction ${contactFraction} outside [0,1].`);
      }
    }
    out.contactFraction = contactFraction;
    return out;
  });
}
