shader_type spatial;
render_mode cull_back;
// #758 (owner, 13 Dec: "the ball doesn't look right - it spins in colours that don't look like a football").
// A real 32-panel football: 12 pentagons and 20 hexagons, the faces of a truncated icosahedron, found as the
// faces a ray from the centre meets first (the solid's radial projection), with stitched seams between panels.  The old
// pattern was a cube-projected grid of dots, and at a true roll rate (up to 30 turns a second) it strobed at 30 fps;
// spin_blur (set from the ball's turn per frame) now smears the panels the way a camera does.
uniform vec3 base_color : source_color = vec3(0.95, 0.95, 0.93);
uniform vec3 patch_color : source_color = vec3(0.06, 0.065, 0.08);
uniform float spin_blur : hint_range(0.0, 1.0) = 0.0;

varying vec3 local_pos;

void vertex() {
	local_pos = VERTEX;
}

const float PHI = 1.6180339887;

// best and second-best alignment with a set of directions (absolute dot: each axis pair covers +v and -v)
void consider(vec3 d, vec3 c, inout float best, inout float second, inout bool best_pent, bool pent) {
	// the face a ray from the centre hits first: the largest dot / inradius (truncated icosahedron, edge 1:
	// pentagon faces 2.32744 from the centre, hexagons 2.26728)
	float a = abs(dot(d, normalize(c))) / (pent ? 2.32744 : 2.26728);
	if (a > best) { second = best; best = a; best_pent = pent; }
	else if (a > second) { second = a; }
}

void fragment() {
	vec3 d = normalize(local_pos);
	float best = -1.0, second = -1.0; bool pent = false;
	// pentagon centres: the icosahedron's 12 vertices, (0, +-1, +-phi) and cyclic permutations (6 axes)
	consider(d, vec3(0.0, 1.0, PHI), best, second, pent, true);
	consider(d, vec3(0.0, -1.0, PHI), best, second, pent, true);
	consider(d, vec3(1.0, PHI, 0.0), best, second, pent, true);
	consider(d, vec3(-1.0, PHI, 0.0), best, second, pent, true);
	consider(d, vec3(PHI, 0.0, 1.0), best, second, pent, true);
	consider(d, vec3(PHI, 0.0, -1.0), best, second, pent, true);
	// hexagon centres: the dodecahedron's 20 vertices, (+-1, +-1, +-1) and (0, +-1/phi, +-phi) perms (10 axes)
	consider(d, vec3(1.0, 1.0, 1.0), best, second, pent, false);
	consider(d, vec3(-1.0, 1.0, 1.0), best, second, pent, false);
	consider(d, vec3(1.0, -1.0, 1.0), best, second, pent, false);
	consider(d, vec3(1.0, 1.0, -1.0), best, second, pent, false);
	consider(d, vec3(0.0, 1.0 / PHI, PHI), best, second, pent, false);
	consider(d, vec3(0.0, -1.0 / PHI, PHI), best, second, pent, false);
	consider(d, vec3(1.0 / PHI, PHI, 0.0), best, second, pent, false);
	consider(d, vec3(-1.0 / PHI, PHI, 0.0), best, second, pent, false);
	consider(d, vec3(PHI, 0.0, 1.0 / PHI), best, second, pent, false);
	consider(d, vec3(PHI, 0.0, -1.0 / PHI), best, second, pent, false);

	float gap = (best - second) * 2.3;               // 0 on a seam
	float w = max(fwidth(gap), 1e-4);
	float seam = 1.0 - smoothstep(0.0035, 0.0035 + 1.5 * w, gap);
	float panel = pent ? 1.0 : 0.0;

	vec3 col = mix(base_color, patch_color, panel);
	col *= 1.0 - seam * 0.45;                         // stitched seam: a dark groove

	// when it turns faster than the frame rate can show, the panels smear into a soft grey-white
	vec3 smear = mix(base_color, patch_color, 0.18) * 0.97;
	col = mix(col, smear, spin_blur);

	ALBEDO = col;
	ROUGHNESS = mix(0.42, 0.6, seam);
	SPECULAR = 0.5;
}
