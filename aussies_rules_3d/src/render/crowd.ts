/**
 * The crowd: one painted strip of seated people per seat row, all in a single
 * mesh. A stand holds tens of thousands, and from a broadcast camera a person is
 * a few pixels, so rows of painted heads and shoulders read as a full house where
 * a few thousand separate figures read as scattered dots. One draw call, about
 * 34,000 triangles.
 */
import * as THREE from 'three';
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

function paintCrowd(): THREE.CanvasTexture {
  const canvas = document.createElement('canvas');
  const cell = 128;
  canvas.width = 2048;
  canvas.height = cell * VARIANTS;
  const g = canvas.getContext('2d')!;
  const rng = mulberry32(0xc20d);
  const pick = <T>(a: readonly T[]) => a[Math.floor(rng() * a.length)];
  const seat = canvas.width / (SEATS + AISLE_SEATS);
  for (let v = 0; v < VARIANTS; v++) {
    // three flips canvases, so variant 0 is the bottom band.
    const top = canvas.height - (v + 1) * cell;
    // Shade between and behind people, lighter where seats catch the light.
    const shade = g.createLinearGradient(0, top, 0, top + cell);
    shade.addColorStop(0, '#2c3850');
    shade.addColorStop(1, '#141a27');
    g.fillStyle = shade;
    g.fillRect(0, top, canvas.width, cell);
    g.fillStyle = '#6f747c';
    g.fillRect(SEATS * seat, top, AISLE_SEATS * seat, cell);
    for (let i = 0; i < SEATS; i++) {
      const x = (i + 0.5) * seat + (rng() - 0.5) * seat * 0.18;
      if (rng() < 0.07) {
        g.fillStyle = '#33456a'; // empty seat
        g.fillRect(x - seat * 0.36, top + cell * 0.42, seat * 0.72, cell * 0.5);
        continue;
      }
      const sit = top + cell * (0.05 + rng() * 0.12);
      const head = seat * (0.235 + rng() * 0.03);
      g.fillStyle = pick(CLOTHES);
      g.beginPath();
      g.roundRect(x - seat * 0.42, sit + head * 2.1, seat * 0.84, cell, seat * 0.24);
      g.fill();
      g.fillStyle = pick(SKIN);
      g.beginPath();
      g.ellipse(x, sit + head * 1.25, head * 0.92, head * 1.2, 0, 0, Math.PI * 2);
      g.fill();
      // hair, or a cap or beanie
      g.fillStyle = rng() < 0.3 ? pick(CLOTHES) : pick(HAIR);
      g.beginPath();
      g.ellipse(x, sit + head * 0.85, head, head * 0.85, 0, Math.PI, Math.PI * 2);
      g.fill();
    }
  }
  const texture = new THREE.CanvasTexture(canvas);
  texture.colorSpace = THREE.SRGBColorSpace;
  texture.wrapS = THREE.RepeatWrapping;
  texture.anisotropy = 8;
  return texture;
}

export function createCrowd(): THREE.Mesh {
  const mesh = new THREE.Mesh(
    buildCrowdGeometry(),
    // Held back in tone: the crowd is the backdrop, the players are the picture.
    new THREE.MeshStandardMaterial({ map: paintCrowd(), color: 0xa8a8a8, roughness: 1, metalness: 0 }),
  );
  mesh.name = '__crowd';
  return mesh;
}
