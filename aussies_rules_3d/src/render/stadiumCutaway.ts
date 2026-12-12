import { Box3, Camera, Mesh, Object3D, Raycaster, Vector3 } from 'three';

/** Presentation-only foreground cutaway; never changes camera or simulation.
 * Whole intersected mesh sections are hidden, not the whole stadium. Call just
 * before every render, restoring previous visibility before evaluating again.
 */
export function createStadiumCutaway(stadium: Object3D) {
  const hidden = new Map<Mesh, boolean>();
  // Stadium architecture is static. Broad-phase world bounds avoid triangle
  // raycasts against every seat/section for each action sample.
  stadium.updateWorldMatrix(true, true);
  const sections: {mesh: Mesh; bounds: Box3}[] = [];
  stadium.traverse(object => {
    if (object instanceof Mesh) sections.push({mesh: object, bounds: new Box3().setFromObject(object)});
  });
  const ray = new Raycaster();
  const origin = new Vector3();
  const direction = new Vector3();
  return (camera: Camera, targets: readonly {x: number; y: number; z: number}[]) => {
    for (const [mesh, visible] of hidden) mesh.visible = visible;
    hidden.clear();
    camera.getWorldPosition(origin);
    stadium.updateWorldMatrix(true, true);
    // Sample actual world-space action centres plus a small context margin.
    // This is geometric occlusion, not a guarantee of clear rendered silhouettes.
    for (const target of targets) for (const [dx, dy, dz] of [[0,0,0],[-1,0,0],[1,0,0],[0,1,0],[0,0,-1],[0,0,1]]) {
      direction.set(target.x + dx, target.y + dy, target.z + dz).sub(origin);
      const distance = direction.length();
      if (!Number.isFinite(distance) || distance <= 0.1) continue;
      ray.set(origin, direction.normalize()); ray.near = 0; ray.far = distance - 0.1;
      for (const {mesh, bounds} of sections) {
        if (!mesh.visible || !ray.ray.intersectsBox(bounds)) continue;
        const hit = ray.intersectObject(mesh, false)[0];
        if (hit) hidden.set(mesh, true);
      }
    }
    for (const mesh of hidden.keys()) mesh.visible = false;
    return [...hidden.keys()].map(mesh => mesh.userData.name ?? mesh.name);
  };
}
