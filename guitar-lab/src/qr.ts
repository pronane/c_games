/** Compact QR (byte mode, ECC M, versions 1–6). Enough for a pairing URL. */

const EXP = new Uint8Array(512);
const LOG = new Uint8Array(256);
(() => {
  let x = 1;
  for (let i = 0; i < 255; i++) {
    EXP[i] = x;
    LOG[x] = i;
    x <<= 1;
    if (x & 0x100) x ^= 0x11d;
  }
  for (let i = 255; i < 512; i++) EXP[i] = EXP[i - 255];
})();

function mul(a: number, b: number) {
  return a && b ? EXP[LOG[a] + LOG[b]] : 0;
}

function rsGenerator(ec: number) {
  let poly = [1];
  for (let i = 0; i < ec; i++) {
    const next = new Array(poly.length + 1).fill(0);
    for (let j = 0; j < poly.length; j++) {
      next[j] ^= poly[j];
      next[j + 1] ^= mul(poly[j], EXP[i]);
    }
    poly = next;
  }
  return poly;
}

function rsEncode(data: number[], ec: number) {
  const gen = rsGenerator(ec);
  const res = data.concat(new Array(ec).fill(0));
  for (let i = 0; i < data.length; i++) {
    const factor = res[i];
    if (!factor) continue;
    for (let j = 0; j < gen.length; j++) res[i + j] ^= mul(gen[j], factor);
  }
  return res.slice(data.length);
}

// Version, total codewords, EC codewords per block, blocks. ECC M.
const VERSIONS: { v: number; data: number; ec: number; blocks: number }[] = [
  { v: 1, data: 16, ec: 10, blocks: 1 },
  { v: 2, data: 28, ec: 16, blocks: 1 },
  { v: 3, data: 44, ec: 26, blocks: 1 },
  { v: 4, data: 64, ec: 18, blocks: 2 },
  { v: 5, data: 86, ec: 24, blocks: 2 },
  { v: 6, data: 108, ec: 16, blocks: 4 },
];

function chooseVersion(bytes: number) {
  for (const row of VERSIONS) {
    // mode(4) + length(8) + data + terminator, in bits, vs data codewords
    if (4 + 8 + bytes * 8 + 4 <= row.data * 8) return row;
  }
  throw Error("Pairing URL is too long for the QR code.");
}

function bitsToCodewords(bits: number[], count: number) {
  while (bits.length % 8) bits.push(0);
  const out: number[] = [];
  for (let i = 0; i < bits.length; i += 8) {
    let b = 0;
    for (let j = 0; j < 8; j++) b = (b << 1) | bits[i + j];
    out.push(b);
  }
  const pad = [0xec, 0x11];
  let p = 0;
  while (out.length < count) out.push(pad[p++ % 2]);
  return out.slice(0, count);
}

function encodeData(text: string) {
  const bytes = Array.from(new TextEncoder().encode(text));
  const ver = chooseVersion(bytes.length);
  const bits: number[] = [0, 1, 0, 0]; // byte mode
  for (let i = 7; i >= 0; i--) bits.push((bytes.length >> i) & 1);
  for (const b of bytes) for (let i = 7; i >= 0; i--) bits.push((b >> i) & 1);
  const remain = ver.data * 8 - bits.length;
  for (let i = 0; i < Math.min(4, remain); i++) bits.push(0);
  const data = bitsToCodewords(bits, ver.data);
  const short = Math.floor(ver.data / ver.blocks);
  const longBlocks = ver.data % ver.blocks;
  const blocks: number[][] = [];
  const ecs: number[][] = [];
  let at = 0;
  for (let i = 0; i < ver.blocks; i++) {
    const n = short + (i >= ver.blocks - longBlocks ? 1 : 0);
    const block = data.slice(at, at + n);
    at += n;
    blocks.push(block);
    ecs.push(rsEncode(block, ver.ec));
  }
  const interleaved: number[] = [];
  const maxData = Math.max(...blocks.map((b) => b.length));
  for (let i = 0; i < maxData; i++) for (const b of blocks) if (i < b.length) interleaved.push(b[i]);
  for (let i = 0; i < ver.ec; i++) for (const e of ecs) interleaved.push(e[i]);
  return { version: ver.v, codewords: interleaved };
}

function sizeOf(version: number) {
  return 21 + (version - 1) * 4;
}

function alignmentPositions(version: number) {
  if (version === 1) return [];
  return [6, sizeOf(version) - 7];
}

function placeFinders(mod: (boolean | null)[][], reserved: boolean[][]) {
  const n = mod.length;
  const draw = (r: number, c: number) => {
    for (let y = -1; y <= 7; y++)
      for (let x = -1; x <= 7; x++) {
        const rr = r + y,
          cc = c + x;
        if (rr < 0 || cc < 0 || rr >= n || cc >= n) continue;
        const on = x >= 0 && x <= 6 && y >= 0 && y <= 6 && (x === 0 || x === 6 || y === 0 || y === 6 || (x >= 2 && x <= 4 && y >= 2 && y <= 4));
        mod[rr][cc] = on;
        reserved[rr][cc] = true;
      }
  };
  draw(0, 0);
  draw(0, n - 7);
  draw(n - 7, 0);
}

function placeTiming(mod: (boolean | null)[][], reserved: boolean[][]) {
  const n = mod.length;
  for (let i = 8; i < n - 8; i++) {
    if (!reserved[6][i]) {
      mod[6][i] = i % 2 === 0;
      reserved[6][i] = true;
    }
    if (!reserved[i][6]) {
      mod[i][6] = i % 2 === 0;
      reserved[i][6] = true;
    }
  }
}

function placeAlign(mod: (boolean | null)[][], reserved: boolean[][], version: number) {
  const pos = alignmentPositions(version);
  const n = mod.length;
  for (const r of pos)
    for (const c of pos) {
      if ((r < 9 && c < 9) || (r < 9 && c > n - 10) || (r > n - 10 && c < 9)) continue;
      for (let y = -2; y <= 2; y++)
        for (let x = -2; x <= 2; x++) {
          mod[r + y][c + x] = Math.max(Math.abs(x), Math.abs(y)) !== 1;
          reserved[r + y][c + x] = true;
        }
    }
}

function reserveFormat(reserved: boolean[][], n: number) {
  for (let i = 0; i < 9; i++) {
    reserved[8][i] = true;
    reserved[i][8] = true;
  }
  for (let i = 0; i < 8; i++) {
    reserved[8][n - 1 - i] = true;
    reserved[n - 1 - i][8] = true;
  }
  reserved[n - 8][8] = true;
}

function maskBit(mask: number, r: number, c: number) {
  switch (mask) {
    case 0:
      return (r + c) % 2 === 0;
    case 1:
      return r % 2 === 0;
    case 2:
      return c % 3 === 0;
    case 3:
      return (r + c) % 3 === 0;
    case 4:
      return (Math.floor(r / 2) + Math.floor(c / 3)) % 2 === 0;
    case 5:
      return ((r * c) % 2) + ((r * c) % 3) === 0;
    case 6:
      return (((r * c) % 2) + ((r * c) % 3)) % 2 === 0;
    default:
      return (((r + c) % 2) + ((r * c) % 3)) % 2 === 0;
  }
}

function formatBits(mask: number) {
  // ECC M = 00, then mask. BCH(15,5) with generator 0x537.
  let data = (0b00 << 3) | mask;
  let bits = data << 10;
  for (let i = 14; i >= 10; i--) if ((bits >> i) & 1) bits ^= 0x537 << (i - 10);
  return ((data << 10) | bits) ^ 0x5412;
}

function placeFormat(mod: (boolean | null)[][], mask: number) {
  const n = mod.length;
  const bits = formatBits(mask);
  const get = (i: number) => ((bits >> i) & 1) === 1;
  for (let i = 0; i <= 5; i++) mod[8][i] = get(i);
  mod[8][7] = get(6);
  mod[8][8] = get(7);
  mod[7][8] = get(8);
  for (let i = 9; i <= 14; i++) mod[14 - i][8] = get(i);
  for (let i = 0; i <= 7; i++) mod[n - 1 - i][8] = get(i);
  for (let i = 8; i <= 14; i++) mod[8][n - 15 + i] = get(i);
  mod[n - 8][8] = true;
}

function placeData(mod: (boolean | null)[][], reserved: boolean[][], codewords: number[], mask: number) {
  const n = mod.length;
  const bits: number[] = [];
  for (const b of codewords) for (let i = 7; i >= 0; i--) bits.push((b >> i) & 1);
  let k = 0;
  let upward = true;
  for (let col = n - 1; col > 0; col -= 2) {
    if (col === 6) col--;
    for (let i = 0; i < n; i++) {
      const row = upward ? n - 1 - i : i;
      for (const c of [col, col - 1]) {
        if (reserved[row][c]) continue;
        const bit = k < bits.length ? bits[k++] === 1 : false;
        mod[row][c] = maskBit(mask, row, c) ? !bit : bit;
      }
    }
    upward = !upward;
  }
}

function penalty(mod: boolean[][]) {
  const n = mod.length;
  let score = 0;
  const run = (line: boolean[]) => {
    let s = 0,
      last = line[0],
      len = 1;
    for (let i = 1; i < line.length; i++) {
      if (line[i] === last) len++;
      else {
        if (len >= 5) s += len - 2;
        last = line[i];
        len = 1;
      }
    }
    if (len >= 5) s += len - 2;
    return s;
  };
  for (let r = 0; r < n; r++) score += run(mod[r]);
  for (let c = 0; c < n; c++) score += run(mod.map((row) => row[c]));
  for (let r = 0; r < n - 1; r++)
    for (let c = 0; c < n - 1; c++)
      if (mod[r][c] === mod[r][c + 1] && mod[r][c] === mod[r + 1][c] && mod[r][c] === mod[r + 1][c + 1]) score += 3;
  let dark = 0;
  for (const row of mod) for (const v of row) if (v) dark++;
  score += Math.floor(Math.abs((dark * 100) / (n * n) - 50) / 5) * 10;
  return score;
}

export function qrMatrix(text: string): boolean[][] {
  const { version, codewords } = encodeData(text);
  const n = sizeOf(version);
  let best: boolean[][] | null = null;
  let bestScore = Infinity;
  for (let mask = 0; mask < 8; mask++) {
    const mod: (boolean | null)[][] = Array.from({ length: n }, () => Array<boolean | null>(n).fill(null));
    const reserved = Array.from({ length: n }, () => Array<boolean>(n).fill(false));
    placeFinders(mod, reserved);
    placeTiming(mod, reserved);
    placeAlign(mod, reserved, version);
    reserveFormat(reserved, n);
    placeData(mod, reserved, codewords, mask);
    placeFormat(mod, mask);
    const done = mod.map((row) => row.map((v) => !!v));
    const score = penalty(done);
    if (score < bestScore) {
      bestScore = score;
      best = done;
    }
  }
  return best!;
}

export function qrSvg(text: string, px = 196) {
  const matrix = qrMatrix(text);
  const n = matrix.length;
  const quiet = 4;
  const dim = n + quiet * 2;
  let path = "";
  for (let r = 0; r < n; r++)
    for (let c = 0; c < n; c++) if (matrix[r][c]) path += `M${c + quiet} ${r + quiet}h1v1h-1z`;
  return `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 ${dim} ${dim}" width="${px}" height="${px}" shape-rendering="crispEdges" role="img" aria-label="Pairing QR code"><rect width="${dim}" height="${dim}" fill="#fff"/><path d="${path}" fill="#111"/></svg>`;
}
