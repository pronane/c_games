/**
 * The crowd: one painted strip of seated people per seat row, all in a single
 * mesh. A stand holds tens of thousands, and from a broadcast camera a person is
 * a few pixels, so rows of painted heads and shoulders read as a full house where
 * a few thousand separate figures read as scattered dots. One draw call, about
 * 34,000 triangles.
 *
 * Every person is painted twice, sitting and on his feet with his arms up, and the
 * shader picks one of the two for each seat. So people get up one by one instead of
 * the stand moving as a block, and it still costs one draw call.
 */
import * as THREE from 'three';
import { mergeGeometries } from 'three/addons/utils/BufferGeometryUtils.js';
import { FIELD } from '../rules/types';
import { mulberry32 } from '../rules/engine';

/** Seat rows of public/assets/stadium.glb: first row's offset past the boundary, tread, riser. */
export const CROWD_TIERS = [
  { offset: 8.4, y: 1.6, rows: 26, tread: 0.82, rise: 0.48 },
  { offset: 32.9, y: 18.3, rows: 22, tread: 0.86, rise: 0.58 },
] as const;

const SEGMENTS = 176;
/** Seated height above the row's floor. The row in front hides the lower half. */
const STRIP_HEIGHT = 1.22;
/** One texture repeat: a block of seats and the aisle beside it. */
const SEATS = 32;
const AISLE_SEATS = 2;
const REPEATS = 34;
/** Different painted rows, so neighbours never line up. */
const VARIANTS = 8;

const ring = (t: number, offset: number): [number, number] => {
  const c = Math.cos(t);
  const s = Math.sin(t);
  return [
    Math.sign(c) * Math.pow(Math.abs(c), 2 / FIELD.shapeN) * (FIELD.boundaryA + offset),
    Math.sign(s) * Math.pow(Math.abs(s), 2 / FIELD.shapeN) * (FIELD.boundaryB + offset),
  ];
};

export function buildCrowdGeometry(): THREE.BufferGeometry {
  const position: number[] = [];
  const normal: number[] = [];
  const uv: number[] = [];
  const rows: number[] = [];
  const index: number[] = [];
  // Seats are laid out by distance round the ring, not by the curve's parameter.
  const params: number[] = [];
  const travelled: number[] = [];
  let length = 0;
  let last = ring(0, 20);
  for (let i = 0; i <= SEGMENTS; i++) {
    const t = (i / SEGMENTS) * Math.PI * 2;
    const p = ring(t, 20);
    length += Math.hypot(p[0] - last[0], p[1] - last[1]);
    last = p;
    params.push(t);
    travelled.push(length);
  }
  let row = 0;
  for (const tier of CROWD_TIERS) {
    for (let r = 0; r < tier.rows; r++, row++) {
      const y = tier.y + r * tier.rise;
      // Same aisles in every row; only which people are painted changes.
      const variant = (row * 5) % VARIANTS;
      const v0 = variant / VARIANTS;
      const v1 = (variant + 1) / VARIANTS;
      const base = position.length / 3;
      for (let i = 0; i <= SEGMENTS; i++) {
        const [x, z] = ring(params[i], tier.offset + r * tier.tread);
        const d = Math.hypot(x, z);
        const u = (travelled[i] / length) * REPEATS;
        position.push(x, y, z, x, y + STRIP_HEIGHT, z);
        // Lit from above as much as from the front, like people rather than a wall.
        const n = Math.SQRT1_2;
        normal.push((-x / d) * n, n, (-z / d) * n, (-x / d) * n, n, (-z / d) * n);
        uv.push(u, v0, u, v1);
        rows.push(row, row);
        if (i < SEGMENTS) {
          const a = base + i * 2;
          // Both faces, sharing one normal: from the camera's own side of the ground
          // the near stand is seen from behind, and should be just as well lit.
          index.push(a, a + 2, a + 1, a + 2, a + 3, a + 1);
          index.push(a, a + 1, a + 2, a + 2, a + 1, a + 3);
        }
      }
    }
  }
  const geo = new THREE.BufferGeometry();
  geo.setAttribute('position', new THREE.Float32BufferAttribute(position, 3));
  geo.setAttribute('normal', new THREE.Float32BufferAttribute(normal, 3));
  geo.setAttribute('uv', new THREE.Float32BufferAttribute(uv, 2));
  geo.setAttribute('row', new THREE.Float32BufferAttribute(rows, 1));
  geo.setIndex(index);
  return geo;
}

const CLOTHES = [
  // mostly dark and neutral, as a winter crowd is, with some colour through it
  '#1b2a47', '#22304f', '#16181d', '#16181d', '#2a2d34', '#2a2d34', '#4a4f59', '#4a4f59',
  '#7c828c', '#a5a49e', '#d2cec4', '#7a2626', '#8f3a2c', '#a9822f', '#31493a', '#2f5570', '#5d4a3a',
];
const SKIN = ['#e3b998', '#d5a582', '#bd8762', '#94623f', '#6b4429', '#4b2f1e'];
const HAIR = ['#1a1512', '#2c211a', '#4a3423', '#7a5a34', '#b59355', '#8d8a86'];

/** Colours a crowd wears for these two clubs: mostly its own clothes, with both sides' scarves and jumpers through it. */
export function crowdClothes(home: readonly string[], away: readonly string[]): string[] {
  return [...CLOTHES, ...home, ...home, ...home, ...away];
}

function paintCrowd(canvas: HTMLCanvasElement, clothes: readonly string[]): void {
  const cell = 128;
  canvas.width = 2048;
  canvas.height = cell * VARIANTS * 2;
  const g = canvas.getContext('2d')!;
  const rng = mulberry32(0xc20d);
  const pick = <T>(a: readonly T[]) => a[Math.floor(rng() * a.length)];
  const seat = canvas.width / (SEATS + AISLE_SEATS);
  for (let v = 0; v < VARIANTS; v++) {
    // three flips canvases, so variant 0 is the bottom band.
    const top = canvas.height - (v + 1) * cell;
    // The same people on their feet are in the upper half.
    const upTop = top - cell * VARIANTS;
    // Shade between and behind people, lighter where seats catch the light.
    const shade = g.createLinearGradient(0, top, 0, top + cell);
    shade.addColorStop(0, '#2c3850');
    shade.addColorStop(1, '#141a27');
    for (const y of [top, upTop]) {
      g.save();
      g.translate(0, y - top);
      g.fillStyle = shade;
      g.fillRect(0, top, canvas.width, cell);
      g.fillStyle = '#6f747c';
      g.fillRect(SEATS * seat, top, AISLE_SEATS * seat, cell);
      g.restore();
    }
    for (let i = 0; i < SEATS; i++) {
      const x = (i + 0.5) * seat + (rng() - 0.5) * seat * 0.18;
      if (rng() < 0.07) {
        g.fillStyle = '#33456a'; // empty seat, in both
        for (const y of [top, upTop]) g.fillRect(x - seat * 0.36, y + cell * 0.42, seat * 0.72, cell * 0.5);
        continue;
      }
      const sit = cell * (0.05 + rng() * 0.12);
      const head = seat * (0.235 + rng() * 0.03);
      const top0 = pick(clothes);
      const skin = pick(SKIN);
      const hair = rng() < 0.3 ? pick(clothes) : pick(HAIR); // hair, or a cap or beanie
      const scarf = rng() < 0.35 ? pick(clothes) : null;
      const person = (y: number, up: boolean) => {
        if (up) { // arms first, behind the head
          g.strokeStyle = top0;
          g.lineWidth = seat * 0.2;
          g.lineCap = 'round';
          for (const side of [-1, 1]) {
            g.beginPath();
            g.moveTo(x + side * seat * 0.3, y + head * 2.6);
            g.lineTo(x + side * seat * 0.4, y + head * 0.9);
            g.stroke();
            g.fillStyle = skin;
            g.beginPath();
            g.arc(x + side * seat * 0.41, y + head * 0.5, seat * 0.11, 0, Math.PI * 2);
            g.fill();
          }
        }
        g.fillStyle = top0;
        g.beginPath();
        g.roundRect(x - seat * 0.42, y + head * 2.1, seat * 0.84, cell, seat * 0.24);
        g.fill();
        if (scarf) {
          g.fillStyle = scarf;
          g.fillRect(x - seat * 0.24, y + head * 2.1, seat * 0.48, head * 0.6);
        }
        g.fillStyle = skin;
        g.beginPath();
        g.ellipse(x, y + head * 1.25, head * 0.92, head * 1.2, 0, 0, Math.PI * 2);
        g.fill();
        g.fillStyle = hair;
        g.beginPath();
        g.ellipse(x, y + head * 0.85, head, head * 0.85, 0, Math.PI, Math.PI * 2);
        g.fill();
      };
      for (const [y, up] of [[top, false], [upTop, true]] as const) {
        g.save();
        g.beginPath();
        g.rect(0, y, canvas.width, cell); // nobody spills into the row painted below
        g.clip();
        person(y + (up ? cell * 0.02 : sit), up);
        g.restore();
      }
    }
  }
}

/** Seconds for a cheer to die down. */
const CHEER_S = 7;
/** Share of the crowd on its feet when nothing is going on, with the ball near goal, and after a goal. */
export const CROWD_UP = { quiet: 0.015, nearGoal: 0.07, goal: 0.72 } as const;

/** How many are on their feet: `cheer` runs from 1 at a goal to 0, `threat` is how close play is to a goal. */
export function crowdOnItsFeet(cheer: number, threat: number): number {
  const rest = CROWD_UP.quiet + (CROWD_UP.nearGoal - CROWD_UP.quiet) * Math.max(0, Math.min(1, threat));
  // Quickly up, slowly down, and not all at once.
  const c = Math.max(0, Math.min(1, cheer));
  return rest + (CROWD_UP.goal - rest) * c * c * (3 - 2 * c);
}

const FLAGS = 84;

/** Supporters' flags among the lower rows: one mesh, waved in the shader. */
function buildFlags(): THREE.InstancedMesh {
  // The cloth, and the pole it hangs from.
  const cloth = mergeGeometries([
    new THREE.PlaneGeometry(1.7, 1.1, 8, 1).translate(0.88, 1.25, 0), new THREE.PlaneGeometry(0.06, 2.1).translate(0, 0.75, 0),
  ]);
  const flags = new THREE.InstancedMesh(cloth, new THREE.MeshStandardMaterial({ side: THREE.DoubleSide, roughness: 0.9 }), FLAGS);
  const rng = mulberry32(0xf1a6);
  const at = new THREE.Object3D();
  const tier = CROWD_TIERS[0];
  for (let i = 0; i < FLAGS; i++) {
    // In bunches, as supporters sit.
    const t = ((Math.floor(i / 7) + 0.5) / (FLAGS / 7)) * Math.PI * 2 + (rng() - 0.5) * 0.2;
    const row = 2 + Math.floor(rng() * 12);
    const [x, z] = ring(t, tier.offset + row * tier.tread);
    at.position.set(x, tier.y + row * tier.rise + STRIP_HEIGHT * 0.8, z);
    at.rotation.set(0, Math.atan2(-x, -z) + (rng() - 0.5) * 0.5, 0);
    at.scale.setScalar(0.8 + rng() * 0.5);
    at.updateMatrix();
    flags.setMatrixAt(i, at.matrix);
  }
  flags.name = '__flags';
  flags.frustumCulled = false;
  return flags;
}

export class Crowd {
  readonly mesh: THREE.Mesh;
  readonly flags = buildFlags();
  private readonly canvas = document.createElement('canvas');
  private readonly texture: THREE.CanvasTexture;
  private readonly time = { value: 0 };
  private readonly up = { value: CROWD_UP.quiet as number };
  private cheer = 0;

  constructor() {
    paintCrowd(this.canvas, CLOTHES);
    this.texture = new THREE.CanvasTexture(this.canvas);
    this.texture.colorSpace = THREE.SRGBColorSpace;
    this.texture.wrapS = THREE.RepeatWrapping;
    this.texture.anisotropy = 8;
    // Held back in tone: the crowd is the backdrop, the players are the picture.
    const people = new THREE.MeshStandardMaterial({ map: this.texture, color: 0xa8a8a8, roughness: 1, metalness: 0 });
    people.onBeforeCompile = (shader) => {
      Object.assign(shader.uniforms, { crowdTime: this.time, crowdUp: this.up });
      shader.vertexShader = shader.vertexShader
        .replace('#include <common>', '#include <common>\nattribute float row;\nvarying float vRow;')
        .replace('#include <begin_vertex>', '#include <begin_vertex>\nvRow = row;');
      shader.fragmentShader = shader.fragmentShader
        .replace('#include <common>', `#include <common>
uniform float crowdTime;
uniform float crowdUp;
varying float vRow;
float crowdHash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }`)
        .replace('#include <map_fragment>', CROWD_PEOPLE);
    };
    this.mesh = new THREE.Mesh(buildCrowdGeometry(), people);
    this.mesh.name = '__crowd';
    const cloth = this.flags.material as THREE.MeshStandardMaterial;
    cloth.onBeforeCompile = (shader) => {
      Object.assign(shader.uniforms, { crowdTime: this.time, crowdUp: this.up });
      shader.vertexShader = shader.vertexShader
        .replace('#include <common>', '#include <common>\nuniform float crowdTime;\nuniform float crowdUp;')
        .replace('#include <begin_vertex>', `#include <begin_vertex>
float seat = instanceMatrix[3][0] * 1.7 + instanceMatrix[3][2];
float lively = 0.35 + crowdUp;
transformed.z += sin(position.x * 4.0 - crowdTime * (5.0 + 4.0 * crowdUp) + seat) * 0.22 * position.x * lively;
float swing = sin(crowdTime * (1.1 + 2.6 * crowdUp) + seat) * (0.12 + 0.35 * crowdUp);
transformed.xy = mat2(cos(swing), sin(swing), -sin(swing), cos(swing)) * transformed.xy;`);
    };
    this.wear(['#22304f'], ['#7a2626']);
  }

  /** Dress the stands for the two clubs. The home side has the most flags. */
  wear(home: readonly string[], away: readonly string[]): void {
    paintCrowd(this.canvas, crowdClothes(home, away));
    this.texture.needsUpdate = true;
    const c = new THREE.Color();
    for (let i = 0; i < FLAGS; i++) {
      const side = Math.floor(i / 7) % 3 === 2 ? away : home;
      this.flags.setColorAt(i, c.set(side[i % side.length]));
    }
    this.flags.instanceColor!.needsUpdate = true;
  }

  /** Something to shout about: 1 is a goal. */
  roar(intensity: number): void {
    this.cheer = Math.max(this.cheer, Math.min(1, intensity));
  }

  update(dt: number, ball: { x: number; z: number }): void {
    this.time.value += dt;
    this.cheer = Math.max(0, this.cheer - dt / CHEER_S);
    const threat = 1 - Math.hypot(FIELD.goalLineX - Math.abs(ball.x), ball.z) / FIELD.arcRadius;
    const want = crowdOnItsFeet(this.cheer, threat);
    this.up.value += (want - this.up.value) * (1 - Math.exp(-dt * (want > this.up.value ? 5 : 1.5)));
  }
}

/** Per seat: is he up, and how far through his jump. Gradients come from the plain coordinates, or every seat edge would shimmer. */
const CROWD_PEOPLE = `
#ifdef USE_MAP
{
  float seats = ${(SEATS + AISLE_SEATS).toFixed(1)};
  float seat = floor(vMapUv.x * seats);
  float a = crowdHash(vec2(seat, vRow));
  float b = crowdHash(vec2(vRow, seat + 17.0));
  // He changes his mind every few seconds, each at his own moment.
  float turn = floor(crowdTime / 3.5 + a * 7.0);
  float standing = step(crowdHash(vec2(seat + turn * 3.1, vRow)), crowdUp);
  float beat = crowdTime * (6.0 + 3.0 * b) + a * 6.283;
  vec2 at = vMapUv;
  at.x += sin(crowdTime * (0.5 + b) + a * 6.283) * 0.05 / seats;
  float band = floor(at.y * ${VARIANTS.toFixed(1)} - 0.0001);
  float within = at.y * ${VARIANTS.toFixed(1)} - band;
  within = clamp(within - standing * abs(sin(beat)) * 0.10 + standing * 0.02, 0.01, 0.99);
  at.y = (band + within) / ${VARIANTS.toFixed(1)} * 0.5 + standing * 0.5;
  vec2 dx = dFdx(vMapUv) * vec2(1.0, 0.5);
  vec2 dy = dFdy(vMapUv) * vec2(1.0, 0.5);
  diffuseColor *= textureGrad(map, at, dx, dy);
}
#endif
`;
