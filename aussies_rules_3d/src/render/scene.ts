import { initialViewport } from './viewport';
import { createPostStack, type PostStack } from './post';
/**
 * The 3D world: renderer, sky, sun, the MCG-scale oval with painted grass
 * markings, the Blender-built stadium, and the animated crowd.
 */
import * as THREE from 'three';
import { GLTFLoader } from 'three/addons/loaders/GLTFLoader.js';
import { RoomEnvironment } from 'three/addons/environments/RoomEnvironment.js';
import { FIELD } from '../rules/types';

export interface World {
  renderer: THREE.WebGLRenderer;
  scene: THREE.Scene;
  camera: THREE.PerspectiveCamera;
  sun: THREE.DirectionalLight;
  hemi: THREE.HemisphereLight;
  fill: THREE.DirectionalLight;
  skyMaterial: THREE.ShaderMaterial;
  stadium: THREE.Group;
  crowd: THREE.InstancedMesh | null;
  screens: { mesh: THREE.Mesh; texture: THREE.CanvasTexture; canvas: HTMLCanvasElement }[];
  led: LedBoards;
  post: PostStack | null;
  timeOfDay: TimeOfDay;
  setTimeOfDay(preset: TimeOfDay): void;
  pulseCrowd(intensity?: number): void;
  update(dt: number, ball: { x: number; y: number; z: number }): void;
}

export interface LedBoards {
  mesh: THREE.Group;
  canvas: HTMLCanvasElement;
  texture: THREE.CanvasTexture;
  /** Seconds accumulated since the last sponsor rotation. */
  time: number;
  sponsor: number;
  /** Latest scorebug values, so sponsor rotations can redraw the whole ribbon. */
  home: string;
  away: string;
  homeScore: string;
  awayScore: string;
  quarter: number;
  clock: string;
}

export type TimeOfDay = 'midday' | 'golden' | 'overcast' | 'dusk';

export const TIME_OF_DAY_PRESETS: Record<TimeOfDay, {
  sunDir: [number, number, number];
  sunIntensity: number;
  sunColor: number;
  hemiSky: number; hemiGround: number; hemiIntensity: number;
  fillIntensity: number;
  skyTop: number; skyHorizon: number; skyBottom: number;
  fogNear: number; fogFar: number; fogColor: number;
  exposure: number;
}> = {
  midday: {
    sunDir: [0.45, 0.68, -0.55], sunIntensity: 2.6, sunColor: 0xfff2dd,
    hemiSky: 0xbcd8f2, hemiGround: 0x2e4d2c, hemiIntensity: 0.85, fillIntensity: 0.55,
    skyTop: 0x2a5aa0, skyHorizon: 0xbcd3e8, skyBottom: 0xd8e2ea,
    fogNear: 320, fogFar: 880, fogColor: 0xbcd3e8, exposure: 1.02,
  },
  golden: {
    sunDir: [0.72, 0.38, -0.32], sunIntensity: 2.1, sunColor: 0xffd8a0,
    hemiSky: 0xffcdb2, hemiGround: 0x4a2e1a, hemiIntensity: 0.75, fillIntensity: 0.42,
    skyTop: 0x3a5aa0, skyHorizon: 0xffc88a, skyBottom: 0xffe4c9,
    fogNear: 280, fogFar: 780, fogColor: 0xe8c9a8, exposure: 1.08,
  },
  overcast: {
    sunDir: [0.30, 0.72, -0.42], sunIntensity: 1.3, sunColor: 0xe8e8e8,
    hemiSky: 0xc8d3e0, hemiGround: 0x2e3a3a, hemiIntensity: 0.95, fillIntensity: 0.35,
    skyTop: 0x6a7a8a, skyHorizon: 0xb8c4d0, skyBottom: 0xd0d8e0,
    fogNear: 220, fogFar: 680, fogColor: 0xb8c4d0, exposure: 0.96,
  },
  dusk: {
    sunDir: [0.82, 0.22, -0.18], sunIntensity: 1.7, sunColor: 0xff7a3a,
    hemiSky: 0x8a6a9a, hemiGround: 0x1a1a2e, hemiIntensity: 0.60, fillIntensity: 0.25,
    skyTop: 0x1a2a4a, skyHorizon: 0xff7a4a, skyBottom: 0x2a1a3a,
    fogNear: 260, fogFar: 720, fogColor: 0x6a4a5a, exposure: 1.05,
  },
};

export function parseTimeOfDay(v: string | null | undefined): TimeOfDay {
  return v === 'golden' || v === 'overcast' || v === 'dusk' ? v : 'midday';
}

export function createRenderer(canvas: HTMLCanvasElement, tier: 'ultra' | 'high' | 'performance' = 'high'): THREE.WebGLRenderer {
  const renderer = new THREE.WebGLRenderer({
    canvas,
    antialias: true,
    powerPreference: 'high-performance',
  });
  const caps = tier === 'ultra' ? 2.0 : tier === 'performance' ? 1.0 : 1.75;
  renderer.setPixelRatio(Math.min(window.devicePixelRatio, caps));
  const viewport = initialViewport(window.innerWidth, window.innerHeight);
  renderer.setSize(viewport.width, viewport.height);
  const shadows = tier !== 'performance';
  renderer.shadowMap.enabled = shadows;
  renderer.shadowMap.type = THREE.PCFShadowMap;
  renderer.toneMapping = THREE.ACESFilmicToneMapping;
  renderer.toneMappingExposure = TIME_OF_DAY_PRESETS.midday.exposure;
  renderer.outputColorSpace = THREE.SRGBColorSpace;
  return renderer;
}

// --------------------------------------------------------------------- sky

function makeSky(scene: THREE.Scene, preset: TimeOfDay = 'midday'): THREE.ShaderMaterial {
  const p = TIME_OF_DAY_PRESETS[preset];
  const geo = new THREE.SphereGeometry(900, 32, 18);
  const mat = new THREE.ShaderMaterial({
    side: THREE.BackSide,
    depthWrite: false,
    uniforms: {
      topColor: { value: new THREE.Color(p.skyTop) },
      horizonColor: { value: new THREE.Color(p.skyHorizon) },
      bottomColor: { value: new THREE.Color(p.skyBottom) },
      sunDir: { value: new THREE.Vector3(...p.sunDir).normalize() },
    },
    vertexShader: /* glsl */ `
      varying vec3 vDir;
      void main() {
        vDir = normalize(position);
        gl_Position = projectionMatrix * modelViewMatrix * vec4(position, 1.0);
      }
    `,
    fragmentShader: /* glsl */ `
      varying vec3 vDir;
      uniform vec3 topColor;
      uniform vec3 horizonColor;
      uniform vec3 bottomColor;
      uniform vec3 sunDir;
      void main() {
        float h = vDir.y;
        vec3 col = mix(horizonColor, topColor, smoothstep(0.0, 0.55, h));
        col = mix(bottomColor, col, smoothstep(-0.15, 0.05, h));
        float sun = pow(max(dot(normalize(vDir), sunDir), 0.0), 220.0);
        float glow = pow(max(dot(normalize(vDir), sunDir), 0.0), 6.0);
        col += vec3(1.0, 0.92, 0.75) * sun * 1.4 + vec3(1.0, 0.85, 0.6) * glow * 0.22;
        gl_FragColor = vec4(col, 1.0);
      }
    `,
  });
  const sky = new THREE.Mesh(geo, mat);
  sky.name = '__sky';
  sky.frustumCulled = false;
  (sky as any).userData.skyMaterial = mat;
  scene.add(sky);
  scene.fog = new THREE.Fog(p.fogColor, p.fogNear, p.fogFar);
  return mat;
}

// -------------------------------------------------------------------- grass

export function makeGrassTexture(): THREE.CanvasTexture {
  const W = 2048;
  const H = 1740;
  const canvas = document.createElement('canvas');
  canvas.width = W;
  canvas.height = H;
  const g = canvas.getContext('2d')!;

  // scale: metres -> px. The texture covers the oval plus apron.
  const metresW = 2 * (FIELD.boundaryA + 6);
  const metresH = 2 * (FIELD.boundaryB + 6);
  const px = W / metresW;
  const py = H / metresH;
  const cx = W / 2;
  const cy = H / 2;
  const mx = (x: number) => cx + x * px;
  const my = (z: number) => cy + z * py;

  // base grass with mow stripes along x
  const stripes = 22;
  for (let i = 0; i < stripes; i++) {
    g.fillStyle = i % 2 === 0 ? '#2f8039' : '#27702e';
    g.fillRect((i * W) / stripes, 0, W / stripes + 1, H);
  }
  // two-tone mow: perpendicular bands across a centre corridor, alternating
  // brightness — the checkerboard a freshly cut championship oval shows.
  const corridorHalf = FIELD.centreSquareHalf + 14;
  const bands = 8;
  for (let i = 0; i < bands; i++) {
    const z0 = -corridorHalf + (i * 2 * corridorHalf) / bands;
    const z1 = -corridorHalf + ((i + 1) * 2 * corridorHalf) / bands;
    const yTop = Math.min(my(z0), my(z1));
    const yBot = Math.max(my(z0), my(z1));
    g.fillStyle = i % 2 === 0 ? 'rgba(255,255,255,0.05)' : 'rgba(0,0,0,0.06)';
    g.fillRect(mx(-corridorHalf), yTop, mx(corridorHalf) - mx(-corridorHalf), yBot - yTop);
  }
  // subtle noise
  for (let i = 0; i < 4200; i++) {
    const x = Math.random() * W;
    const y = Math.random() * H;
    g.fillStyle = `rgba(${Math.random() > 0.5 ? '255,255,255' : '0,0,0'},0.03)`;
    g.fillRect(x, y, 26, 3);
  }
  // wear: high-traffic patches — centre, goal squares, and the corridor between goals.
  // Boot wear desaturates and slightly darkens grass; painted as translucent brown overlays.
  const wearPatches: { x: number; z: number; rx: number; rz: number; alpha: number }[] = [
    { x: 0, z: 0, rx: 18, rz: 18, alpha: 0.10 }, // centre bounce
    { x: 0, z: 0, rx: 42, rz: 14, alpha: 0.06 }, // centre corridor (east-west)
    { x: FIELD.goalLineX - 4, z: 0, rx: 16, rz: 12, alpha: 0.12 }, // goal squares
    { x: -FIELD.goalLineX + 4, z: 0, rx: 16, rz: 12, alpha: 0.12 },
    { x: FIELD.goalLineX * 0.55, z: 0, rx: 28, rz: 9, alpha: 0.07 },
    { x: -FIELD.goalLineX * 0.55, z: 0, rx: 28, rz: 9, alpha: 0.07 },
  ];
  for (const patch of wearPatches) {
    const cxp = mx(patch.x); const czp = my(patch.z);
    const rxp = patch.rx * px; const rzp = patch.rz * py;
    const grad = g.createRadialGradient(cxp, czp, 0, cxp, czp, Math.max(rxp, rzp));
    grad.addColorStop(0, `rgba(60, 52, 24, ${patch.alpha})`);
    grad.addColorStop(0.6, `rgba(70, 58, 30, ${patch.alpha * 0.55})`);
    grad.addColorStop(1, 'rgba(70,58,30,0)');
    g.fillStyle = grad;
    g.beginPath();
    g.ellipse(cxp, czp, rxp, rzp, 0, 0, Math.PI * 2);
    g.fill();
  }
  // micro streaks along play direction for close-camera readability
  g.strokeStyle = 'rgba(0,0,0,0.04)';
  g.lineWidth = 1;
  for (let i = 0; i < 260; i++) {
    const x = (Math.random() - 0.5) * FIELD.boundaryA * 1.6;
    const z = (Math.random() - 0.5) * FIELD.boundaryB * 1.4;
    const len = 12 + Math.random() * 28;
    g.beginPath();
    g.moveTo(mx(x), my(z));
    g.lineTo(mx(x + len * 0.12), my(z + (Math.random() - 0.5) * 2));
    g.stroke();
  }

  // ---- markings (white) ----
  g.strokeStyle = 'rgba(255,255,255,0.92)';
  // About 0.22 m. A real line is nearer 0.12 m, but one texel here is 0.09 m and
  // anything thinner breaks up at broadcast distance.
  g.lineWidth = 2.5;

  // boundary (superellipse)
  g.beginPath();
  for (let i = 0; i <= 256; i++) {
    const t = (i / 256) * Math.PI * 2;
    const c = Math.cos(t);
    const s = Math.sin(t);
    const x = Math.sign(c) * Math.pow(Math.abs(c), 2 / FIELD.shapeN) * FIELD.boundaryA;
    const z = Math.sign(s) * Math.pow(Math.abs(s), 2 / FIELD.shapeN) * FIELD.boundaryB;
    if (i === 0) g.moveTo(mx(x), my(z));
    else g.lineTo(mx(x), my(z));
  }
  g.closePath();
  g.stroke();

  // goal lines
  for (const side of [-1, 1]) {
    const gx = side * FIELD.goalLineX;
    g.beginPath();
    g.moveTo(mx(gx), my(-FIELD.behindPostHalf - 2));
    g.lineTo(mx(gx), my(FIELD.behindPostHalf + 2));
    g.stroke();

    // goal square (9 m deep, goal-post wide), on the field side of the goal line
    g.strokeRect(
      mx(side > 0 ? gx - FIELD.goalSquareDepth : gx),
      my(-FIELD.goalPostHalf),
      FIELD.goalSquareDepth * px,
      FIELD.goalPostHalf * 2 * py
    );

    // 50 m arc (bulges from the goal line toward the centre)
    g.beginPath();
    const arcPts = 72;
    for (let i = 0; i <= arcPts; i++) {
      const ang = -Math.PI / 2 + (i / arcPts) * Math.PI;
      const ax = gx - side * FIELD.arcRadius * Math.cos(ang);
      const az = FIELD.arcRadius * Math.sin(ang);
      if (i === 0) g.moveTo(mx(ax), my(az));
      else g.lineTo(mx(ax), my(az));
    }
    g.stroke();
  }

  // centre square & circle
  g.strokeRect(
    mx(-FIELD.centreSquareHalf),
    my(-FIELD.centreSquareHalf),
    FIELD.centreSquareHalf * 2 * px,
    FIELD.centreSquareHalf * 2 * py
  );
  g.beginPath();
  g.arc(mx(0), my(0), FIELD.centreCircleRadius * px, 0, Math.PI * 2);
  g.stroke();

  // mow-stripe highlight for the centre square
  g.fillStyle = 'rgba(255,255,255,0.05)';
  g.fillRect(
    mx(-FIELD.centreSquareHalf),
    my(-FIELD.centreSquareHalf),
    FIELD.centreSquareHalf * 2 * px,
    FIELD.centreSquareHalf * 2 * py
  );

  const tex = new THREE.CanvasTexture(canvas);
  tex.colorSpace = THREE.SRGBColorSpace;
  tex.anisotropy = 8;
  return tex;
}

function makeGrassRoughnessTexture(): THREE.CanvasTexture {
  const W = 1024, H = 880;
  const c = document.createElement('canvas'); c.width = W; c.height = H;
  const g = c.getContext('2d')!;
  g.fillStyle = '#a0a0a0'; g.fillRect(0,0,W,H);
  // variation stripes mirror diffuse
  for (let i=0;i<22;i++){ g.fillStyle = i%2===0 ? 'rgba(255,255,255,0.06)' : 'rgba(0,0,0,0.06)'; g.fillRect((i*W)/22,0,W/22+1,H); }
  // wear is slightly smoother (lower roughness)
  for(let i=0;i<800;i++){ const x=Math.random()*W, y=Math.random()*H; g.fillStyle=`rgba(0,0,0,${0.02+Math.random()*0.03})`; g.fillRect(x,y,18,2); }
  const tex=new THREE.CanvasTexture(c); tex.colorSpace=THREE.NoColorSpace; tex.wrapS=tex.wrapT=THREE.RepeatWrapping; return tex;
}

function makeGrass(scene: THREE.Scene): THREE.Mesh {
  const tex = makeGrassTexture();
  const roughMap = makeGrassRoughnessTexture();
  const size = 2 * (FIELD.boundaryA + 6);
  const geo = new THREE.PlaneGeometry(size, 2 * (FIELD.boundaryB + 6), 1, 1);
  const mat = new THREE.MeshStandardMaterial({
    map: tex,
    roughnessMap: roughMap,
    roughness: 0.88,
    metalness: 0.0,
  });
  const mesh = new THREE.Mesh(geo, mat);
  mesh.name = '__grass';
  mesh.rotation.x = -Math.PI / 2;
  mesh.receiveShadow = true;
  scene.add(mesh);
  return mesh;
}

// ------------------------------------------------------------------- crowd
// Upgraded from BoxGeometry (#673) to capsule impostors — readable at broadcast distance
// without block artifacts. Enabled by default for ultra/high, perf skips, ?crowd=0 to disable.
function makeCrowd(scene: THREE.Scene): THREE.InstancedMesh | null {
  const urlCrowd = typeof window !== 'undefined' ? new URLSearchParams(window.location.search).get('crowd') : null;
  if (urlCrowd === '0') return null as unknown as THREE.InstancedMesh;
  const tierParam = typeof window !== 'undefined' ? new URLSearchParams(window.location.search).get('lod') : null;
  if (tierParam === 'performance') return null as unknown as THREE.InstancedMesh;
  const rows: { x: number; y: number; z: number; ry: number; scale: number }[] = [];
  const segs = 168;

  const tiers: { start: number; rows: number; depth: number; rise: number; z0: number }[] = [
    { start: 8.5, rows: 12, depth: 1.72, rise: 0.84, z0: 3.2 },
    { start: 32, rows: 10, depth: 1.85, rise: 1.04, z0: 31.0 },
  ];

  for (const tier of tiers) {
    for (let r = 0; r < tier.rows; r++) {
      const off = tier.start + r * tier.depth;
      const y = tier.z0 + r * tier.rise;
      for (let i = 0; i < segs; i++) {
        const t = (i / segs) * Math.PI * 2;
        const c = Math.cos(t);
        const s = Math.sin(t);
        const x = Math.sign(c) * Math.pow(Math.abs(c), 2 / FIELD.shapeN) * (FIELD.boundaryA + 2.2 + off);
        const z = Math.sign(s) * Math.pow(Math.abs(s), 2 / FIELD.shapeN) * (FIELD.boundaryB + 2.2 + off);
        if ((i + r) % 2 === 0 || Math.random() > 0.14) {
          rows.push({ x, y, z, ry: -t + Math.PI / 2, scale: 0.92 + Math.random() * 0.22 });
        }
      }
    }
  }

  const geo = new THREE.CapsuleGeometry(0.30, 0.62, 6, 12);
  const mat = new THREE.MeshStandardMaterial({ roughness: 0.88, metalness: 0.0 });
  const inst = new THREE.InstancedMesh(geo, mat, rows.length);
  const dummy = new THREE.Object3D();
  const color = new THREE.Color();
  const palette = [
    0x16233d, 0x2b3a5c, 0x6e2c2c, 0x7a6a4f, 0x30435c, 0x22262e,
    0x8d6e3f, 0x5b2333, 0x24405e, 0x3c4a38, 0x6b6f78, 0x1d2a44,
    0xf2e9dc, 0xc9c2b8,
  ];
  for (let i = 0; i < rows.length; i++) {
    const row = rows[i];
    dummy.position.set(row.x, row.y, row.z);
    dummy.rotation.y = row.ry;
    dummy.scale.set(1, row.scale, 1);
    // slight random lean for organic crowd, not rigid boxes
    dummy.rotation.z = (Math.random() - 0.5) * 0.07;
    dummy.rotation.x = (Math.random() - 0.5) * 0.04;
    dummy.updateMatrix();
    inst.setMatrixAt(i, dummy.matrix);
    color.setHex(palette[Math.floor(Math.random() * palette.length)]);
    // occasional hi-vis speck for liveliness
    if (Math.random() > 0.985) color.lerp(new THREE.Color(0xffd84a), 0.35);
    inst.setColorAt(i, color);
  }
  inst.instanceMatrix.needsUpdate = true;
  if (inst.instanceColor) inst.instanceColor.needsUpdate = true;
  inst.castShadow = false;
  inst.receiveShadow = false;
  scene.add(inst);
  return inst;
}

// ------------------------------------------------------------------ screens

function makeScreens(stadium: THREE.Group): World['screens'] {
  const screens: World['screens'] = [];
  stadium.traverse((obj) => {
    if (obj instanceof THREE.Mesh && (obj.name === 'Screen.A' || obj.name === 'Screen.B')) {
      const canvas = document.createElement('canvas');
      canvas.width = 1024;
      canvas.height = 360;
      const texture = new THREE.CanvasTexture(canvas);
      texture.colorSpace = THREE.SRGBColorSpace;
      const mat = new THREE.MeshStandardMaterial({
        map: texture,
        emissiveMap: texture,
        emissive: new THREE.Color(0xffffff),
        emissiveIntensity: 1.15,
        roughness: 0.4,
      });
      obj.material = mat;
      screens.push({ mesh: obj, texture, canvas });
    }
  });
  return screens;
}


// -------------------------------------------------------------- led boards

/** Fictional sponsors only — nothing real, nothing trademarked. */
const LED_SPONSORS = [
  'SOUTHERN CROSS TOURS',
  'YARRA POWER',
  'KOOKABURRA SAFE',
  'PUNT & RUN',
  'MELBOURNE MOTORS',
  'BIG W CHICKEN',
  'LAUNCESTON LEADLIGHT',
  'AUSSIE RULES FM',
];
const LED_ROTATE_SECONDS = 3.75;

export function drawLedBoard(boards: LedBoards): void {
  const g = boards.canvas.getContext('2d')!;
  const { width: W, height: H } = boards.canvas;
  // Ribbon background: deep navy with a subtle diagonal sweep so it reads as an
  // LED panel, not a flat sign.
  g.fillStyle = '#060b16';
  g.fillRect(0, 0, W, H);
  const grad = g.createLinearGradient(0, 0, W, H);
  grad.addColorStop(0, 'rgba(46,80,140,0.28)');
  grad.addColorStop(0.5, 'rgba(10,18,34,0)');
  grad.addColorStop(1, 'rgba(46,80,140,0.28)');
  g.fillStyle = grad;
  g.fillRect(0, 0, W, H);

  // Thin amber rails, top and bottom.
  g.fillStyle = '#ffb43a';
  g.fillRect(0, 6, W, 4);
  g.fillRect(0, H - 10, W, 4);

  // Sponsor, left of centre.
  g.fillStyle = '#ffffff';
  g.font = 'bold 58px system-ui, sans-serif';
  g.textAlign = 'left';
  g.textBaseline = 'middle';
  g.fillText(LED_SPONSORS[boards.sponsor % LED_SPONSORS.length], 34, H / 2 + 2);

  // Live scorebug, right of centre.
  const bug = `${boards.home.toUpperCase()} ${boards.homeScore}   ·   ${boards.away.toUpperCase()} ${boards.awayScore}`;
  g.textAlign = 'right';
  g.font = 'bold 46px system-ui, sans-serif';
  g.fillStyle = '#ffd23f';
  g.fillText(bug, W - 34, H / 2 + 2);

  boards.texture.needsUpdate = true;
}

function makeLedBoards(scene: THREE.Scene): LedBoards {
  const SEGS = 72;
  const OFFSET = 4.6;         // metres beyond the boundary superellipse
  const HEIGHT = 1.04;        // board height
  const Y = HEIGHT / 2 + 0.06;

  const canvas = document.createElement('canvas');
  canvas.width = 2048;
  canvas.height = 128;
  const texture = new THREE.CanvasTexture(canvas);
  texture.colorSpace = THREE.SRGBColorSpace;
  texture.anisotropy = 4;

  const boards: LedBoards = {
    mesh: new THREE.Group(),
    canvas,
    texture,
    time: 0,
    sponsor: 0,
    home: 'HOME',
    away: 'AWAY',
    homeScore: '0.0.0',
    awayScore: '0.0.0',
    quarter: 1,
    clock: '20:00',
  };
  drawLedBoard(boards);

  const mat = new THREE.MeshBasicMaterial({ map: texture, toneMapped: false });
  const group = boards.mesh;
  for (let i = 0; i < SEGS; i++) {
    const t0 = (i / SEGS) * Math.PI * 2;
    const t1 = ((i + 1) / SEGS) * Math.PI * 2;
    const pt = (t: number) => {
      const c = Math.cos(t);
      const s = Math.sin(t);
      return new THREE.Vector3(
        Math.sign(c) * Math.pow(Math.abs(c), 2 / FIELD.shapeN) * (FIELD.boundaryA + OFFSET),
        Y,
        Math.sign(s) * Math.pow(Math.abs(s), 2 / FIELD.shapeN) * (FIELD.boundaryB + OFFSET)
      );
    };
    const a = pt(t0);
    const b = pt(t1);
    const chord = a.distanceTo(b);
    const seg = new THREE.Mesh(new THREE.PlaneGeometry(chord * 1.06, HEIGHT), mat);
    seg.position.copy(a).add(b).multiplyScalar(0.5);
    seg.lookAt(0, Y, 0);
    group.add(seg);
  }
  scene.add(group);
  return boards;
}

// -------------------------------------------------------------------- world

export async function createWorld(canvas: HTMLCanvasElement, opts?: { tier?: 'ultra'|'high'|'performance', timeOfDay?: TimeOfDay }): Promise<World> {
  const urlParams = typeof window !== 'undefined' ? new URLSearchParams(window.location.search) : null;
  const tierHint = (opts?.tier ?? (urlParams?.get('lod') as 'ultra'|'high'|'performance'|null)) as 'ultra'|'high'|'performance'|null;
  const tier: 'ultra'|'high'|'performance' = tierHint === 'performance' ? 'performance' : tierHint === 'ultra' ? 'ultra' : 'high';
  const tod = parseTimeOfDay(opts?.timeOfDay ?? urlParams?.get('tod') ?? urlParams?.get('timeOfDay') ?? 'midday');
  const preset = TIME_OF_DAY_PRESETS[tod];

  const renderer = createRenderer(canvas, tier);
  renderer.toneMappingExposure = preset.exposure;
  // Image-based lighting from a generated room environment: gives the PBR
  // materials (skin, boots, kit sheen, screens) something to reflect. The
  // PMREM is generated once at startup — no runtime cost, no HDR asset.
  const pmrem = new THREE.PMREMGenerator(renderer);
  const envMap = pmrem.fromScene(new RoomEnvironment(), 0.04).texture;
  pmrem.dispose();

  const scene = new THREE.Scene();
  scene.environment = envMap;
  scene.environmentIntensity = tod === 'dusk' ? 0.32 : tod === 'overcast' ? 0.52 : 0.45;
  const camera = new THREE.PerspectiveCamera(
    46,
    renderer.domElement.width / renderer.domElement.height,
    0.5,
    1600
  );
  camera.position.set(-30, 30, 96);
  camera.lookAt(0, 0, 0);

  const skyMaterial = makeSky(scene, tod);
  makeGrass(scene);

  // sun + fill — preset-driven, tier-aware soft shadows
  const sun = new THREE.DirectionalLight(preset.sunColor, preset.sunIntensity);
  const sd = preset.sunDir;
  sun.position.set(sd[0]*180, sd[1]*180, sd[2]*180);
  sun.castShadow = tier !== 'performance';
  const shSize: 2048|1024|512 = tier === 'ultra' ? 2048 : tier === 'high' ? 1024 : 512;
  sun.shadow.mapSize.set(shSize, shSize);
  sun.shadow.camera.near = 10;
  sun.shadow.camera.far = 520;
  const S = 130;
  sun.shadow.camera.left = -S;
  sun.shadow.camera.right = S;
  sun.shadow.camera.top = S;
  sun.shadow.camera.bottom = -S;
  sun.shadow.bias = -0.00055;
  sun.shadow.radius = tier === 'ultra' ? 4 : tier === 'high' ? 2.5 : 1;
  // PCF kernel softness via normalBias for low-angle golden/dusk
  (sun.shadow as any).normalBias = tod === 'golden' || tod === 'dusk' ? 0.45 : 0.25;
  scene.add(sun);
  scene.add(sun.target);

  const hemi = new THREE.HemisphereLight(preset.hemiSky, preset.hemiGround, preset.hemiIntensity);
  scene.add(hemi);
  const fill = new THREE.DirectionalLight(0xa8c4e8, preset.fillIntensity);
  fill.position.set(-90, 80, 120);
  scene.add(fill);

  // stadium (Blender-built) — PBR pass for AAA readability
  const loader = new GLTFLoader();
  const gltf = await loader.loadAsync('./assets/stadium.glb');
  const stadium = gltf.scene;
  stadium.traverse((obj) => {
    if (obj instanceof THREE.Mesh) {
      obj.castShadow = false;
      obj.receiveShadow = true;
      // The concrete surround lies in the same plane as the turf and flickered
      // through it once the camera could see it from above.
      if (obj.name.startsWith('Apron')) obj.position.y += 0.04;
      const mats = Array.isArray(obj.material) ? obj.material : [obj.material];
      for (const mat of mats as THREE.MeshStandardMaterial[]) {
        if (!mat) continue;
        // keep authored roughness but lift env response for IBL readability
        if (mat.roughness !== undefined) mat.roughness = Math.min(0.92, Math.max(0.35, mat.roughness ?? 0.78));
        if ((mat as any).envMapIntensity !== undefined) (mat as any).envMapIntensity = 0.65;
        // concrete/steel should not be glossy; roof fabric a touch smoother
        const n = (mat.name ?? obj.name ?? '').toLowerCase();
        if (n.includes('roof') || n.includes('fabric')) mat.roughness = 0.62;
        if (n.includes('metal') || n.includes('steel')) { mat.metalness = 0.22; mat.roughness = 0.48; }
      }
    }
  });
  scene.add(stadium);

  const crowd = makeCrowd(scene); // instanced capsules, ?crowd=0 to disable for perf
  const screens = makeScreens(stadium);
  const led = makeLedBoards(scene);
  // post stack gated by tier — created after renderer sizing, disabled for ?post=0 or performance
  const postParam = typeof window !== 'undefined' ? new URLSearchParams(window.location.search).get('post') : null;
  const postDisabled = postParam === '0';
  const post = postDisabled ? null : createPostStack(renderer, scene, camera, tier);

  function applyTimeOfDay(p: TimeOfDay): void {
    const pr = TIME_OF_DAY_PRESETS[p];
    sun.color.setHex(pr.sunColor); sun.intensity = pr.sunIntensity;
    const d = pr.sunDir; sun.position.set(d[0]*180, d[1]*180, d[2]*180);
    hemi.color.setHex(pr.hemiSky); hemi.groundColor.setHex(pr.hemiGround); hemi.intensity = pr.hemiIntensity;
    fill.intensity = pr.fillIntensity;
    renderer.toneMappingExposure = pr.exposure;
    skyMaterial.uniforms.topColor.value.setHex(pr.skyTop);
    skyMaterial.uniforms.horizonColor.value.setHex(pr.skyHorizon);
    skyMaterial.uniforms.bottomColor.value.setHex(pr.skyBottom);
    skyMaterial.uniforms.sunDir.value.set(d[0], d[1], d[2]).normalize();
    scene.environmentIntensity = p === 'dusk' ? 0.32 : p === 'overcast' ? 0.52 : 0.45;
    if (scene.fog) { (scene.fog as THREE.Fog).color.setHex(pr.fogColor); (scene.fog as THREE.Fog).near = pr.fogNear; (scene.fog as THREE.Fog).far = pr.fogFar; }
  }

  let crowdPulse = 0;
  const world: World = {
    renderer,
    scene,
    camera,
    sun, hemi, fill, skyMaterial,
    stadium,
    crowd,
    screens,
    led,
    post,
    timeOfDay: tod,
    setTimeOfDay: applyTimeOfDay,
    pulseCrowd(intensity = 1) { crowdPulse = Math.max(crowdPulse, intensity); },
    update(dt: number, ball: { x: number; y: number; z: number }) {
      // keep the shadow frustum around the action (sun offset follows preset direction)
      const dir = TIME_OF_DAY_PRESETS[world.timeOfDay].sunDir;
      sun.target.position.set(ball.x, 0, ball.z);
      sun.position.set(ball.x + dir[0]*120, 150, ball.z + dir[2]*110);
      // crowd reaction: brief swell on score
      if (crowd && crowdPulse > 0) {
        crowdPulse = Math.max(0, crowdPulse - dt * 0.9);
        const s = 1 + crowdPulse * 0.06;
        crowd.scale.set(s, s, s);
      } else if (crowd) {
        crowd.scale.set(1,1,1);
      }
      // rotate the LED ribbon sponsor on a fixed cadence
      led.time += dt;
      if (led.time >= LED_ROTATE_SECONDS) {
        led.time = 0;
        led.sponsor = (led.sponsor + 1) % LED_SPONSORS.length;
        drawLedBoard(led);
      }
    },
  };
  return world;
}

export function applyTimeOfDayToWorld(world: World, preset: TimeOfDay): void {
  world.setTimeOfDay(preset);
  world.timeOfDay = preset;
}

/** Refresh the LED ribbon's live scorebug (call wherever the scoreboard redraws). */
export function updateLedScorebug(
  boards: LedBoards,
  home: string,
  away: string,
  homeScore: string,
  awayScore: string,
  quarter: number,
  clock: string
): void {
  boards.home = home;
  boards.away = away;
  boards.homeScore = homeScore;
  boards.awayScore = awayScore;
  boards.quarter = quarter;
  boards.clock = clock;
  drawLedBoard(boards);
}

export function drawScoreboard(
  screen: World['screens'][number],
  home: string,
  away: string,
  homeScore: string,
  awayScore: string,
  quarter: number,
  clock: string
): void {
  const g = screen.canvas.getContext('2d')!;
  const { width: W, height: H } = screen.canvas;
  g.fillStyle = '#06090f';
  g.fillRect(0, 0, W, H);
  g.fillStyle = '#0d1522';
  g.fillRect(8, 8, W - 16, H - 16);

  g.fillStyle = '#ffd23f';
  g.font = 'bold 44px system-ui, sans-serif';
  g.textAlign = 'left';
  g.fillText(home.toUpperCase(), 40, 90);
  g.fillText(away.toUpperCase(), 40, 200);

  g.fillStyle = '#ffffff';
  g.font = 'bold 72px system-ui, sans-serif';
  g.textAlign = 'right';
  g.fillText(homeScore, W - 40, 100);
  g.fillText(awayScore, W - 40, 210);

  g.fillStyle = '#88a4c8';
  g.font = 'bold 38px system-ui, sans-serif';
  g.textAlign = 'center';
  g.fillText(`Q${quarter}   ${clock}`, W / 2, 310);

  screen.texture.needsUpdate = true;
}
