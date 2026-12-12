/**
 * AFL guernsey texture — painted procedurally on a canvas at load time.
 *
 * The kit garments in the squad GLB ship with no UVs; jersey UVs are
 * synthesised at load (`jerseyUvs.ts`, chest/back projection). This module
 * paints the other half: an Aussie Rules guernsey in the club's colours with
 * the club's pattern (vertical stripes / hoops / sash), the signature lace-up
 * collar, and a big squad number that reads from the stands.
 *
 * Pattern geometry lives in `patternGeometry` (pure, unit-tested); the
 * canvas code is a thin draw over it.
 */
import * as THREE from 'three';

export type GuernseyPattern = 'solid' | 'vstripes' | 'hstripes' | 'sash';

export type PatternGeometry =
  | { kind: 'solid' }
  | { kind: 'vstripes'; bars: Array<{ x: number; w: number }> }
  | { kind: 'hstripes'; hoops: Array<{ y: number; h: number }> }
  | { kind: 'sash'; angle: number; width: number };

/** Layout of the secondary-colour shapes for a pattern on a W×H canvas. */
export function patternGeometry(pattern: GuernseyPattern, W: number, H: number): PatternGeometry {
  switch (pattern) {
    case 'vstripes': {
      // six vertical flanks, alternating — Collingwood / Richmond / Carlton style
      const bars: Array<{ x: number; w: number }> = [];
      const flank = W / 12;
      for (let i = 0; i < 12; i += 2) bars.push({ x: Math.round(i * flank), w: Math.ceil(flank) });
      return { kind: 'vstripes', bars };
    }
    case 'hstripes':
      // two hoops across the torso — Melbourne / Geelong / West Coast style
      return { kind: 'hstripes', hoops: [
        { y: Math.round(H * 0.28), h: Math.round(H * 0.13) },
        { y: Math.round(H * 0.56), h: Math.round(H * 0.13) },
      ] };
    case 'sash':
      // one band, left shoulder to right hip — Sydney / Adelaide style
      return { kind: 'sash', angle: Math.PI / 5.4, width: H / 5.2 };
    default:
      return { kind: 'solid' };
  }
}

/** Readable ink over a fill colour (simple WCAG-ish luminance gate). */
export function contrastInk(hex: string): string {
  const n = parseInt(hex.replace('#', ''), 16);
  if (Number.isNaN(n)) return '#f5f5f5';
  const r = (n >> 16) & 0xff, g = (n >> 8) & 0xff, b = n & 0xff;
  return (0.2126 * r + 0.7152 * g + 0.0722 * b) / 255 > 0.62 ? '#101010' : '#f5f5f5';
}

export interface GuernseySpec {
  primary: string;
  secondary: string;
  pattern: GuernseyPattern;
  number: number | null;
}

const GUERNSEY_SIZE = 512;

/** Paint a full-colour AFL guernsey (front and back are the same projection). */
export function guernseyTexture(spec: GuernseySpec): THREE.CanvasTexture {
  const W = GUERNSEY_SIZE, H = GUERNSEY_SIZE;
  const c = document.createElement('canvas');
  c.width = W; c.height = H;
  const g = c.getContext('2d')!;

  // base
  g.fillStyle = spec.primary;
  g.fillRect(0, 0, W, H);

  // pattern in the secondary colour
  const geo = patternGeometry(spec.pattern, W, H);
  g.fillStyle = spec.secondary;
  if (geo.kind === 'vstripes') {
    for (const b of geo.bars) g.fillRect(b.x, 0, b.w, H);
  } else if (geo.kind === 'hstripes') {
    for (const hp of geo.hoops) g.fillRect(0, hp.y, W, hp.h);
  } else if (geo.kind === 'sash') {
    g.save();
    g.translate(W / 2, H / 2);
    g.rotate(geo.angle);
    g.fillRect(-W, -geo.width / 2, W * 2, geo.width);
    g.restore();
  }

  // collar: crew band + lace-up (the AFL signature) — dark trim
  const trim = contrastInk(spec.primary) === '#101010' ? '#101010' : '#f5f5f5';
  g.strokeStyle = spec.secondary;
  g.lineWidth = H * 0.045;
  g.beginPath();
  g.moveTo(W * 0.335, 0);
  g.quadraticCurveTo(W * 0.5, H * 0.075, W * 0.665, 0);
  g.stroke();
  // laces
  g.strokeStyle = trim;
  g.lineWidth = H * 0.012;
  for (const dx of [-0.028, 0.028]) {
    g.beginPath();
    g.moveTo(W * (0.5 + dx), H * 0.004);
    g.lineTo(W * (0.5 + dx * 1.6), H * 0.062);
    g.stroke();
  }

  // squad number — big, with a thin secondary outline so it reads on any pattern
  if (spec.number !== null) {
    const ink = contrastInk(spec.primary);
    const n = String(spec.number);
    let fontPx = 210;
    g.textAlign = 'center';
    g.textBaseline = 'middle';
    for (;;) {
      g.font = `900 ${fontPx}px system-ui, 'Arial Black', sans-serif`;
      if (g.measureText(n).width <= W * 0.72 || fontPx <= 60) break;
      fontPx -= 10;
    }
    g.lineJoin = 'round';
    g.strokeStyle = spec.secondary;
    g.lineWidth = fontPx * 0.09;
    g.strokeText(n, W / 2, H * 0.52);
    g.fillStyle = ink;
    g.fillText(n, W / 2, H * 0.52);
  }

  const tex = new THREE.CanvasTexture(c);
  tex.colorSpace = THREE.SRGBColorSpace;
  tex.anisotropy = 4;
  return tex;
}

const ATLAS_SIZE = 1024;

/**
 * Paint a 1024×1024 AFL guernsey onto the tailor kit-atlas layout
 * (torso_front: [0..0.5, 0..0.5], torso_back: [0.5..1.0, 0..0.5]) so club
 * patterns, ribbed collar/armhole trim, fictional crest, and front/back squad
 * numbers align seamlessly with the Meshy fabric normal & roughness/AO maps.
 */
export function guernseyAtlasTexture(spec: GuernseySpec): THREE.CanvasTexture {
  const S = ATLAS_SIZE;
  const PW = S / 2;
  const PH = S / 2;
  const c = document.createElement('canvas');
  c.width = S;
  c.height = S;
  const g = c.getContext('2d')!;

  g.fillStyle = spec.primary;
  g.fillRect(0, 0, S, S);

  const trim = contrastInk(spec.primary) === '#101010' ? '#141414' : '#f4f4f4';
  const drawPanel = (ox: number, isBack: boolean): void => {
    g.save();
    g.beginPath();
    g.rect(ox, 0, PW, PH);
    g.clip();

    g.fillStyle = spec.primary;
    g.fillRect(ox, 0, PW, PH);
    const geo = patternGeometry(spec.pattern, PW, PH);
    g.fillStyle = spec.secondary;
    if (geo.kind === 'vstripes') {
      for (const b of geo.bars) g.fillRect(ox + b.x, 0, b.w, PH);
    } else if (geo.kind === 'hstripes') {
      for (const hp of geo.hoops) g.fillRect(ox, hp.y, PW, hp.h);
    } else if (geo.kind === 'sash') {
      g.save();
      g.translate(ox + PW / 2, PH / 2);
      g.rotate(isBack ? -geo.angle : geo.angle);
      g.fillRect(-PW, -geo.width / 2, PW * 2, geo.width);
      g.restore();
    }

    const sideGrad = g.createLinearGradient(ox, 0, ox + PW, 0);
    sideGrad.addColorStop(0.0, 'rgba(0,0,0,0.16)');
    sideGrad.addColorStop(0.14, 'rgba(0,0,0,0.0)');
    sideGrad.addColorStop(0.86, 'rgba(0,0,0,0.0)');
    sideGrad.addColorStop(1.0, 'rgba(0,0,0,0.16)');
    g.fillStyle = sideGrad;
    g.fillRect(ox, 0, PW, PH);

    g.strokeStyle = spec.secondary;
    g.lineWidth = PW * 0.048;
    for (const side of [0, 1]) {
      const sx = ox + side * PW;
      g.beginPath();
      g.moveTo(sx, PH * 0.04);
      g.quadraticCurveTo(ox + (side === 0 ? PW * 0.06 : PW * 0.94), PH * 0.26, sx, PH * 0.50);
      g.stroke();
    }

    g.strokeStyle = spec.secondary;
    g.lineWidth = PH * 0.056;
    g.beginPath();
    g.moveTo(ox + PW * 0.24, 0);
    g.quadraticCurveTo(ox + PW * 0.5, isBack ? PH * 0.09 : PH * 0.17, ox + PW * 0.76, 0);
    g.stroke();
    g.strokeStyle = trim;
    g.lineWidth = PH * 0.014;
    g.beginPath();
    g.moveTo(ox + PW * 0.25, PH * 0.008);
    g.quadraticCurveTo(ox + PW * 0.5, isBack ? PH * 0.072 : PH * 0.145, ox + PW * 0.75, PH * 0.008);
    g.stroke();

    if (!isBack) {
      g.strokeStyle = trim;
      g.lineWidth = PH * 0.012;
      for (const dy of [0.14, 0.175, 0.21]) {
        g.beginPath();
        g.moveTo(ox + PW * 0.47, PH * dy);
        g.lineTo(ox + PW * 0.53, PH * (dy + 0.022));
        g.moveTo(ox + PW * 0.53, PH * dy);
        g.lineTo(ox + PW * 0.47, PH * (dy + 0.022));
        g.stroke();
      }

      const cx = ox + PW * 0.67;
      const cy = PH * 0.41;
      const cw = PW * 0.11;
      const ch = PH * 0.13;
      g.fillStyle = spec.secondary;
      g.beginPath();
      g.moveTo(cx - cw / 2, cy - ch / 2);
      g.lineTo(cx + cw / 2, cy - ch / 2);
      g.lineTo(cx + cw / 2, cy + ch * 0.1);
      g.quadraticCurveTo(cx, cy + ch * 0.62, cx, cy + ch * 0.62);
      g.quadraticCurveTo(cx, cy + ch * 0.62, cx - cw / 2, cy + ch * 0.1);
      g.closePath();
      g.fill();
      g.strokeStyle = trim;
      g.lineWidth = 3;
      g.stroke();

      if (spec.number !== null) {
        g.textAlign = 'center';
        g.textBaseline = 'middle';
        g.font = '900 58px system-ui, "Arial Black", sans-serif';
        g.lineJoin = 'round';
        g.strokeStyle = spec.secondary;
        g.lineWidth = 6;
        g.strokeText(String(spec.number), ox + PW * 0.34, PH * 0.43);
        g.fillStyle = contrastInk(spec.primary);
        g.fillText(String(spec.number), ox + PW * 0.34, PH * 0.43);
      }
    } else if (spec.number !== null) {
      const ink = contrastInk(spec.primary);
      const n = String(spec.number);
      let fontPx = 195;
      g.textAlign = 'center';
      g.textBaseline = 'middle';
      for (;;) {
        g.font = `900 ${fontPx}px system-ui, "Arial Black", sans-serif`;
        if (g.measureText(n).width <= PW * 0.62 || fontPx <= 64) break;
        fontPx -= 10;
      }
      g.lineJoin = 'round';
      g.strokeStyle = spec.secondary;
      g.lineWidth = fontPx * 0.10;
      g.strokeText(n, ox + PW * 0.5, PH * 0.53);
      g.fillStyle = ink;
      g.fillText(n, ox + PW * 0.5, PH * 0.53);
    }

    g.restore();
  };

  drawPanel(0, false);
  drawPanel(PW, true);

  const tex = new THREE.CanvasTexture(c);
  tex.flipY = false;
  tex.colorSpace = THREE.SRGBColorSpace;
  tex.anisotropy = 4;
  return tex;
}
