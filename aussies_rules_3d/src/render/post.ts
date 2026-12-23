import * as THREE from 'three';
import { EffectComposer } from 'three/addons/postprocessing/EffectComposer.js';
import { RenderPass } from 'three/addons/postprocessing/RenderPass.js';
import { UnrealBloomPass } from 'three/addons/postprocessing/UnrealBloomPass.js';
import { ShaderPass } from 'three/addons/postprocessing/ShaderPass.js';
import { SSAOPass } from 'three/addons/postprocessing/SSAOPass.js';
import { OutputPass } from 'three/addons/postprocessing/OutputPass.js';

/**
 * Bloom works on linear light before tone mapping. Sunlit white paint reaches
 * about 1.0 there and the dugout roofs, which are part metal, about twice that.
 * The floodlights are at 6, so only real light sources pass the threshold.
 */
export const BLOOM = { threshold: 3, strength: { high: 0.2, ultra: 0.32 }, radius: 0.4 } as const;

const vignetteShader = {
  uniforms: { tDiffuse: { value: null as unknown as THREE.Texture }, amount: { value: 0.35 } },
  vertexShader: `varying vec2 vUv; void main(){ vUv=uv; gl_Position=projectionMatrix*modelViewMatrix*vec4(position,1.0); }`,
  fragmentShader: `uniform sampler2D tDiffuse; uniform float amount; varying vec2 vUv;
    void main(){
      vec4 c = texture2D(tDiffuse, vUv);
      float d = distance(vUv, vec2(0.5));
      float vig = smoothstep(0.75, 0.45, d);
      c.rgb *= mix(1.0 - amount*0.55, 1.0, vig);
      // slight warm grade
      c.rgb = mix(c.rgb, c.rgb * vec3(1.04,1.02,0.98), 0.12);
      // Gentle broadcast S-curve: ACES alone leaves a sunlit oval pale and flat.
      c.rgb = clamp(c.rgb, 0.0, 1.0);
      c.rgb = mix(c.rgb, c.rgb * c.rgb * (3.0 - 2.0 * c.rgb), 0.55);
      c.rgb *= 0.95;
      gl_FragColor = c;
    }`,
};

export interface PostStack {
  composer: EffectComposer;
  bloom: UnrealBloomPass;
  vignette: ShaderPass;
  ssao: SSAOPass | null;
  setSize(w: number, h: number): void;
  render(): void;
}

export function createPostStack(
  renderer: THREE.WebGLRenderer,
  scene: THREE.Scene,
  camera: THREE.PerspectiveCamera,
  tier: 'ultra' | 'high' | 'performance',
): PostStack | null {
  if (tier === 'performance') return null;
  const strength = BLOOM.strength[tier];
  const composer = new EffectComposer(renderer);
  composer.addPass(new RenderPass(scene, camera));
  const bloom = new UnrealBloomPass(
    new THREE.Vector2(renderer.domElement.width, renderer.domElement.height),
    strength, BLOOM.radius, BLOOM.threshold,
  );
  composer.addPass(bloom);
  let ssao: SSAOPass | null = null;
  if (tier === 'ultra') {
    ssao = new SSAOPass(scene, camera, renderer.domElement.width, renderer.domElement.height);
    ssao.kernelRadius = 0.85;
    ssao.minDistance = 0.002;
    ssao.maxDistance = 0.12;
    // keep SSAO subtle for sports readability — not cinematic
    (ssao as any).output = (SSAOPass as any).OUTPUT?.Default ?? 0;
    composer.addPass(ssao);
  }
  // Passes draw into linear buffers, where three skips tone mapping and sRGB
  // encoding. Without this the whole picture reached the screen as raw linear light.
  composer.addPass(new OutputPass());
  const vignette = new ShaderPass(new THREE.ShaderMaterial(vignetteShader as any));
  vignette.material.uniforms.amount.value = tier === 'ultra' ? 0.38 : 0.30;
  composer.addPass(vignette);
  return {
    composer,
    bloom,
    vignette,
    ssao,
    setSize(w: number, h: number) { composer.setSize(w, h); if (ssao) ssao.setSize(w, h); },
    render() { composer.render(); },
  };
}
