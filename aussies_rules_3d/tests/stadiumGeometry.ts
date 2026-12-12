// Node-side GLTFLoader cannot decode the stadium's embedded PBR textures (no browser image
// APIs), and these specs only assert geometry/node contracts.  Load the shipped GLB with its
// texture references stripped: same meshes, nodes, names and transforms as production.
import { readFileSync } from 'node:fs';
import { GLTFLoader } from 'three/addons/loaders/GLTFLoader.js';
import type { GLTF } from 'three/addons/loaders/GLTFLoader.js';

export async function loadStadiumGeometry(path = 'public/assets/stadium.glb'): Promise<GLTF> {
  const b = readFileSync(path);
  const jsonLen = b.readUInt32LE(12);
  const json = JSON.parse(b.subarray(20, 20 + jsonLen).toString());
  delete json.images;
  delete json.textures;
  delete json.samplers;
  for (const m of json.materials ?? []) {
    delete m.normalTexture;
    delete m.occlusionTexture;
    delete m.emissiveTexture;
    if (m.pbrMetallicRoughness) {
      delete m.pbrMetallicRoughness.baseColorTexture;
      delete m.pbrMetallicRoughness.metallicRoughnessTexture;
    }
  }
  let jb = Buffer.from(JSON.stringify(json));
  if (jb.length % 4) jb = Buffer.concat([jb, Buffer.alloc(4 - (jb.length % 4), 0x20)]);
  const rest = b.subarray(20 + jsonLen); // BIN chunk (unused image bytes stay, harmlessly)
  const out = Buffer.concat([b.subarray(0, 12), Buffer.alloc(8), jb, rest]);
  out.writeUInt32LE(out.length, 8);
  out.writeUInt32LE(jb.length, 12);
  out.writeUInt32LE(0x4e4f534a, 16);
  return new GLTFLoader().parseAsync(out.buffer.slice(out.byteOffset, out.byteOffset + out.byteLength), '');
}
