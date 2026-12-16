import * as THREE from 'three';
import { OrbitControls } from 'three/addons/controls/OrbitControls.js';
import { GLTFLoader } from 'three/addons/loaders/GLTFLoader.js';

const $ = (id) => document.getElementById(id);
const stage = $('stage');
const status = $('loadStatus');
const errorBanner = $('errorBanner');
const lookSelect = $('lookSelect');
const presetSelect = $('presetSelect');
const primaryColor = $('primaryColor');
const trimColor = $('trimColor');
const patternSelect = $('patternSelect');
const clipSelect = $('clipSelect');
const timeSlider = $('timeSlider');
const playButton = $('playButton');

const LOOKS = [
  ...Array.from({ length: 9 }, (_, i) => ({ value: i, label: `Outfield · look ${i + 1}` })),
  { value: 9, label: 'Goalkeeper · look 10' },
  { value: 10, label: 'Referee · look 11' },
  { value: 11, label: 'Umpire · look 12' },
];
const PALETTES = {
  home: { primary: '#1844b2', trim: '#f2ce30', atlas: true },
  away: { primary: '#bc1c22', trim: '#f5f5f8', atlas: true },
  'keeper-home': { primary: '#1c9248', trim: '#f0d436', file: 'kit_gk_home.png' },
  'keeper-away': { primary: '#e47616', trim: '#f8f8fa', file: 'kit_gk_away.png' },
  official: { primary: '#20242c', trim: '#dee2ea', official: true },
};
const ASSET = '/assets/textures/';

let renderer, scene, camera, controls, mixer, activeAction, activeClip;
let modelRoot, modelHeight = 1.8, lastFrame = 0, autoRotate = false;
let baseAtlas, normalImage, roughAoImage, currentKitMap;
let kitNormalMap, kitRoughnessMap, kitAoMap;
let kitMeshes = [];
let selectedLook = 0;
let isScrubbing = false;

function setStatus(text, ready = false) {
  status.classList.toggle('ready', ready);
  status.querySelector('span:last-child').textContent = text;
}

function showError(message) {
  errorBanner.hidden = false;
  errorBanner.textContent = message;
  setStatus('Preview failed');
}

function loadImage(url) {
  return new Promise((resolve, reject) => {
    const image = new Image();
    image.onload = () => resolve(image);
    image.onerror = () => reject(new Error(`Could not load ${url}`));
    image.src = url;
  });
}

function makeCanvasTexture(image, colorSpace = THREE.NoColorSpace) {
  const texture = new THREE.CanvasTexture(image);
  texture.flipY = false;
  texture.colorSpace = colorSpace;
  texture.magFilter = THREE.LinearFilter;
  texture.minFilter = THREE.LinearMipmapLinearFilter;
  texture.generateMipmaps = true;
  texture.needsUpdate = true;
  return texture;
}

function channelTexture(image, channel) {
  const canvas = document.createElement('canvas');
  canvas.width = image.naturalWidth;
  canvas.height = image.naturalHeight;
  const ctx = canvas.getContext('2d', { willReadFrequently: true });
  ctx.drawImage(image, 0, 0);
  const pixels = ctx.getImageData(0, 0, canvas.width, canvas.height);
  for (let i = 0; i < pixels.data.length; i += 4) {
    const value = pixels.data[i + channel];
    pixels.data[i] = pixels.data[i + 1] = pixels.data[i + 2] = value;
    pixels.data[i + 3] = 255;
  }
  ctx.putImageData(pixels, 0, 0);
  return canvas;
}

function rgb(hex) {
  const value = Number.parseInt(hex.slice(1), 16);
  return [(value >> 16) & 255, (value >> 8) & 255, value & 255];
}

function clamp(value, low, high) {
  return Math.max(low, Math.min(high, value));
}

function patternIsTrim(pattern, u, v) {
  if (pattern === 'hoops') return ((v * 8) % 1) < 0.34;
  if (pattern === 'vertical') return ((u * 8) % 1) < 0.34;
  if (pattern === 'sash') return Math.abs(u - (0.12 + 0.76 * v)) < 0.075;
  return false;
}

function makeRecoloredAtlas(primaryHex, trimHex, pattern) {
  const width = baseAtlas.naturalWidth;
  const height = baseAtlas.naturalHeight;
  const canvas = document.createElement('canvas');
  canvas.width = width;
  canvas.height = height;
  const ctx = canvas.getContext('2d', { willReadFrequently: true });
  ctx.drawImage(baseAtlas, 0, 0);
  const imageData = ctx.getImageData(0, 0, width, height);
  const pixels = imageData.data;
  const primary = rgb(primaryHex);
  const trim = rgb(trimHex);

  for (let y = 0; y < height; y++) {
    for (let x = 0; x < width; x++) {
      const i = (y * width + x) * 4;
      const r = pixels[i], g = pixels[i + 1], b = pixels[i + 2];
      const weave = ((x + y) & 1) ? 3 : -3;
      let baseColor = patternIsTrim(pattern, (x + 0.5) / width, (y + 0.5) / height) ? trim : primary;
      if (b > r + 24 && b > g + 10) {
        const lum = (0.299 * r + 0.587 * g + 0.114 * b) / 145;
        const scale = clamp(lum, 0.35, 1.35);
        pixels[i] = clamp(baseColor[0] * scale + weave, 0, 255);
        pixels[i + 1] = clamp(baseColor[1] * scale + weave, 0, 255);
        pixels[i + 2] = clamp(baseColor[2] * scale + weave, 0, 255);
      } else if (r > 170 && g > 130 && b < 110) {
        const lum = (0.299 * r + 0.587 * g + 0.114 * b) / 215;
        const scale = clamp(lum, 0.45, 1.25);
        pixels[i] = clamp(trim[0] * scale + weave, 0, 255);
        pixels[i + 1] = clamp(trim[1] * scale + weave, 0, 255);
        pixels[i + 2] = clamp(trim[2] * scale + weave, 0, 255);
      }
    }
  }
  ctx.putImageData(imageData, 0, 0);
  return makeCanvasTexture(canvas, THREE.SRGBColorSpace);
}

function fitModel(sceneRoot) {
  sceneRoot.updateMatrixWorld(true);
  const bounds = new THREE.Box3().setFromObject(sceneRoot);
  const size = bounds.getSize(new THREE.Vector3());
  const center = bounds.getCenter(new THREE.Vector3());
  modelHeight = Math.max(size.y, 0.5);
  sceneRoot.position.x -= center.x;
  sceneRoot.position.z -= center.z;
  sceneRoot.position.y -= bounds.min.y;
  sceneRoot.updateMatrixWorld(true);
  camera.position.set(0, modelHeight * 0.62, modelHeight * 2.95);
  controls.target.set(0, modelHeight * 0.52, 0);
  controls.minDistance = modelHeight * 1.25;
  controls.maxDistance = modelHeight * 7.0;
  controls.update();
  ground.position.y = -0.015;
  ground.scale.setScalar(Math.max(size.x, size.z, modelHeight) * 2.5);
}

const ground = new THREE.Mesh(
  new THREE.PlaneGeometry(1, 1),
  new THREE.MeshStandardMaterial({ color: 0x172229, roughness: 0.92, metalness: 0.0 }),
);
ground.rotation.x = -Math.PI / 2;
ground.receiveShadow = true;

function createRenderer() {
  renderer = new THREE.WebGLRenderer({ antialias: true, alpha: false, powerPreference: 'high-performance' });
  renderer.setPixelRatio(Math.min(window.devicePixelRatio || 1, 2));
  renderer.setSize(stage.clientWidth, stage.clientHeight);
  renderer.shadowMap.enabled = true;
  renderer.shadowMap.type = THREE.PCFSoftShadowMap;
  renderer.outputColorSpace = THREE.SRGBColorSpace;
  renderer.toneMapping = THREE.ACESFilmicToneMapping;
  renderer.toneMappingExposure = 1.12;
  stage.appendChild(renderer.domElement);

  scene = new THREE.Scene();
  scene.background = new THREE.Color(0x10191e);
  scene.add(new THREE.HemisphereLight(0xdcecff, 0x28312d, 2.1));
  const key = new THREE.DirectionalLight(0xffe2bd, 3.0);
  key.position.set(-3.5, 6.5, 4.5);
  key.castShadow = true;
  key.shadow.mapSize.set(1024, 1024);
  key.shadow.camera.left = -4;
  key.shadow.camera.right = 4;
  key.shadow.camera.top = 5;
  key.shadow.camera.bottom = -3;
  key.shadow.bias = -0.0003;
  scene.add(key);
  const fill = new THREE.DirectionalLight(0x9bc9ff, 1.35);
  fill.position.set(4, 3, -4);
  scene.add(fill);
  scene.add(ground);

  camera = new THREE.PerspectiveCamera(34, stage.clientWidth / stage.clientHeight, 0.01, 100);
  controls = new OrbitControls(camera, renderer.domElement);
  controls.enableDamping = true;
  controls.dampingFactor = 0.075;
  controls.target.set(0, 0.9, 0);
  controls.minPolarAngle = 0.16;
  controls.maxPolarAngle = Math.PI * 0.92;
  controls.autoRotate = false;
  controls.autoRotateSpeed = 0.6;

  const resize = new ResizeObserver(() => {
    if (!renderer) return;
    const width = Math.max(stage.clientWidth, 1);
    const height = Math.max(stage.clientHeight, 1);
    renderer.setSize(width, height, false);
    camera.aspect = width / height;
    camera.updateProjectionMatrix();
  });
  resize.observe(stage);
}

function addKitMaps(mesh) {
  const materialList = Array.isArray(mesh.material) ? mesh.material : [mesh.material];
  mesh.material = materialList.map((original) => {
    const material = original.clone();
    material.color.set(0xffffff);
    material.map = null;
    material.normalMap = kitNormalMap;
    material.normalScale.set(0.62, 0.62);
    material.roughnessMap = kitRoughnessMap;
    material.aoMap = kitAoMap;
    material.aoMapIntensity = 0.55;
    material.roughness = 0.84;
    material.metalness = 0.0;
    material.needsUpdate = true;
    return material;
  });
  if (mesh.geometry.attributes.uv && !mesh.geometry.attributes.uv2) {
    mesh.geometry.setAttribute('uv2', mesh.geometry.attributes.uv);
  }
  mesh.castShadow = true;
  mesh.receiveShadow = true;
  kitMeshes.push(mesh);
}

function setLook(value) {
  selectedLook = Number(value);
  for (const child of modelRoot.children) {
    child.traverse((object) => {
      const match = object.name.match(/^v(\d+)_(body|skin|kit|eyes|lashes|brows|hair)$/i);
      if (match) object.visible = Number(match[1]) === selectedLook;
    });
  }
  const look = LOOKS[selectedLook];
  $('lookName').textContent = look?.label ?? 'Squad look';
  if (selectedLook === 9) presetSelect.value = 'keeper-home';
  if (selectedLook === 10 || selectedLook === 11) presetSelect.value = 'official';
  applyPreset(presetSelect.value);
}

function applyPreset(name) {
  const palette = PALETTES[name] || PALETTES.home;
  if (name !== 'custom') {
    primaryColor.value = palette.primary;
    trimColor.value = palette.trim;
  }
  const editable = palette.atlas === true;
  primaryColor.disabled = trimColor.disabled = patternSelect.disabled = !editable;
  $('renderLabel').textContent = editable ? 'Game-atlas recolor · browser PBR approximation' : 'Static role texture · browser PBR approximation';

  if (currentKitMap) currentKitMap.dispose();
  if (palette.atlas) {
    currentKitMap = makeRecoloredAtlas(primaryColor.value, trimColor.value, patternSelect.value);
  } else {
    const filename = palette.official
      ? (selectedLook === 11 ? 'kit_umpire.png' : 'kit_referee.png')
      : palette.file;
    currentKitMap = new THREE.TextureLoader().load(`${ASSET}${filename}`);
    currentKitMap.colorSpace = THREE.SRGBColorSpace;
    currentKitMap.flipY = false;
    currentKitMap.magFilter = THREE.LinearFilter;
    currentKitMap.minFilter = THREE.LinearMipmapLinearFilter;
    currentKitMap.generateMipmaps = true;
  }
  for (const mesh of kitMeshes) {
    const mats = Array.isArray(mesh.material) ? mesh.material : [mesh.material];
    for (const material of mats) {
      material.map = currentKitMap;
      material.needsUpdate = true;
    }
  }
}

function fillControls(animations) {
  for (const look of LOOKS) {
    const option = document.createElement('option');
    option.value = look.value;
    option.textContent = look.label;
    lookSelect.appendChild(option);
  }
  for (const clip of animations) {
    const option = document.createElement('option');
    option.value = clip.name;
    option.textContent = clip.name.replaceAll('_', ' ').replace(/\b\w/g, (letter) => letter.toUpperCase());
    clipSelect.appendChild(option);
  }
}

function selectClip(name) {
  if (!mixer) return;
  activeClip = animationClips.find((item) => item.name === name);
  if (!activeClip) return;
  mixer.stopAllAction();
  activeAction = mixer.clipAction(activeClip);
  activeAction.reset();
  activeAction.setLoop(THREE.LoopRepeat, Infinity);
  activeAction.clampWhenFinished = false;
  activeAction.play();
  activeAction.paused = playButton.dataset.paused === 'true';
  timeSlider.max = String(activeClip.duration);
  timeSlider.value = '0';
  $('clipDuration').textContent = `${activeClip.duration.toFixed(2)} s`;
  $('clipTime').textContent = '0.00 s';
}

let animationClips = [];

function setCamera(view) {
  const radius = modelHeight * 2.95;
  const target = controls.target.clone();
  const positions = {
    front: [0, modelHeight * 0.62, radius],
    side: [radius, modelHeight * 0.62, 0],
    back: [0, modelHeight * 0.62, -radius],
  };
  const position = positions[view] || positions.front;
  camera.position.set(...position);
  controls.target.copy(target);
  controls.update();
  document.querySelectorAll('.view-button').forEach((button) => {
    button.classList.toggle('selected', button.dataset.view === view);
  });
}

function animate(now) {
  requestAnimationFrame(animate);
  const delta = Math.min((now - lastFrame) / 1000, 0.05);
  lastFrame = now;
  if (mixer && activeAction && !isScrubbing) {
    mixer.update(delta);
    const duration = activeClip?.duration || 1;
    $('clipTime').textContent = `${(activeAction.time % duration).toFixed(2)} s`;
    if (playButton.dataset.paused !== 'true') timeSlider.value = String(activeAction.time % duration);
  }
  controls.autoRotate = autoRotate;
  controls.update();
  renderer.render(scene, camera);
}

lookSelect.addEventListener('change', () => setLook(lookSelect.value));
presetSelect.addEventListener('change', () => applyPreset(presetSelect.value));
primaryColor.addEventListener('input', () => {
  presetSelect.value = 'custom';
  // Custom uses the same dynamically recolored base atlas and user-selected colors.
  applyPreset('custom');
});
trimColor.addEventListener('input', () => {
  presetSelect.value = 'custom';
  applyPreset('custom');
});
patternSelect.addEventListener('change', () => applyPreset(presetSelect.value === 'custom' ? 'custom' : presetSelect.value));
clipSelect.addEventListener('change', () => selectClip(clipSelect.value));
$('speedSelect').addEventListener('change', (event) => {
  if (activeAction) activeAction.timeScale = Number(event.target.value);
});
playButton.addEventListener('click', () => {
  const paused = playButton.dataset.paused !== 'true';
  playButton.dataset.paused = String(paused);
  playButton.textContent = paused ? '▶' : 'Ⅱ';
  playButton.setAttribute('aria-label', paused ? 'Play animation' : 'Pause animation');
  if (activeAction) activeAction.paused = paused;
});
timeSlider.addEventListener('pointerdown', () => { isScrubbing = true; });
timeSlider.addEventListener('pointerup', () => { isScrubbing = false; });
timeSlider.addEventListener('pointercancel', () => { isScrubbing = false; });
timeSlider.addEventListener('input', () => {
  if (!activeAction || !activeClip) return;
  activeAction.time = Number(timeSlider.value);
  mixer.update(0);
  $('clipTime').textContent = `${activeAction.time.toFixed(2)} s`;
});
document.querySelectorAll('.view-button').forEach((button) => button.addEventListener('click', () => setCamera(button.dataset.view)));
$('autoRotate').addEventListener('click', (event) => {
  autoRotate = !autoRotate;
  event.currentTarget.classList.toggle('active', autoRotate);
});

try {
  fillControls([]);
  createRenderer();
  setStatus('Loading checked-in GLB…');
  [baseAtlas, normalImage, roughAoImage] = await Promise.all([
    loadImage(`${ASSET}kit_home.png`),
    loadImage(`${ASSET}kit_normal.png`),
    loadImage(`${ASSET}kit_rough_ao.png`),
  ]);
  kitNormalMap = makeCanvasTexture(normalImage, THREE.NoColorSpace);
  kitRoughnessMap = makeCanvasTexture(channelTexture(roughAoImage, 0), THREE.NoColorSpace);
  kitAoMap = makeCanvasTexture(channelTexture(roughAoImage, 1), THREE.NoColorSpace);
  const loader = new GLTFLoader();
  const gltf = await loader.loadAsync('/assets/hurler_squad.glb');
  modelRoot = gltf.scene;
  modelRoot.traverse((object) => {
    if (!object.isMesh) return;
    object.castShadow = true;
    object.receiveShadow = true;
    if (/^v\d+_kit$/i.test(object.name)) addKitMaps(object);
    else if (object.material) {
      const mats = Array.isArray(object.material) ? object.material : [object.material];
      for (const material of mats) {
        if ('roughness' in material) material.roughness = Math.max(material.roughness, 0.74);
      }
    }
  });
  scene.add(modelRoot);
  fitModel(modelRoot);
  ground.scale.set(Math.max(modelHeight * 4, 4), Math.max(modelHeight * 4, 4), 1);

  animationClips = gltf.animations || [];
  fillControls(animationClips);
  mixer = new THREE.AnimationMixer(modelRoot);
  clipSelect.value = animationClips.find((clip) => clip.name === 'idle')?.name || animationClips[0]?.name;
  selectClip(clipSelect.value);
  lookSelect.value = '0';
  setLook(lookSelect.value);
  setStatus(`Ready · ${kitMeshes.length} kit meshes · ${animationClips.length} clips`, true);
  requestAnimationFrame(animate);
} catch (error) {
  console.error(error);
  showError(error?.message || 'Could not load the Hurling review assets.');
}
