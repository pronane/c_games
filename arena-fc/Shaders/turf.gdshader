// Arena FC - turf from Sprite Forge sforge.pitch (v11.33): R line markings, G mowing band, B wear.
// The mowing bands are a fixed light and dark; wear browns the goalmouths and the assistants' channels; rain darkens and glosses it.
shader_type spatial;
render_mode cull_back, diffuse_burley, specular_schlick_ggx;

uniform sampler2D turf : filter_linear_mipmap_anisotropic, repeat_disable;
uniform vec2 extent = vec2(56.5, 38.0);          // half size the texture covers (m)
uniform vec3 grass : source_color = vec3(0.06, 0.205, 0.08);
uniform vec3 worn : source_color = vec3(0.20, 0.21, 0.11);
uniform vec3 paint : source_color = vec3(0.93, 0.95, 0.93);
uniform float mow_contrast = 0.13;
uniform float wear_amount : hint_range(0.0, 1.0) = 0.35;
uniform float wetness : hint_range(0.0, 1.0) = 0.0;
// #734 / #735 (eFootball look): the blade noise was hard-edged cells - pixel-size squares at broadcast distance, the
// grain; noise_amount scales it and soft_noise interpolates it; line_soft thins the widened lines and greys the paint
uniform float noise_amount = 1.0;
uniform float soft_noise = 0.0;
uniform float line_soft = 0.0;
// #734: paint weight from the filtered (mipmapped) line coverage rather than a re-sharpening smoothstep (all paths)
uniform float line_aa = 1.0;

varying vec3 world_pos;
float hash(vec2 p) { return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453); }
float vnoise(vec2 p) {          // value noise: the same cells, bilinearly blended (no hard squares)
	vec2 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f);
	return mix(mix(hash(i), hash(i + vec2(1.0, 0.0)), f.x), mix(hash(i + vec2(0.0, 1.0)), hash(i + vec2(1.0, 1.0)), f.x), f.y);
}
float cell(vec2 p) { return mix(hash(floor(p)), vnoise(p), soft_noise); }

void vertex() { world_pos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz; }

void fragment() {
	vec2 uv = (world_pos.xz + extent) / (2.0 * extent);
	vec3 t = texture(turf, uv).rgb;
	// a 12 cm line is under a pixel far away: widen the lookup by the pixel's footprint so distant lines
	// stay solid instead of breaking into dashes
	vec2 fw = fwidth(uv) * 0.6 * (1.0 - 0.6 * line_soft);
	float lines = max(t.r, max(max(texture(turf, uv + vec2(fw.x, 0.0)).r, texture(turf, uv - vec2(fw.x, 0.0)).r),
	                          max(texture(turf, uv + vec2(0.0, fw.y)).r, texture(turf, uv - vec2(0.0, fw.y)).r)));
	// cut grass: the blade lean flips the band's brightness with the view direction along the pitch
	// #758 (owner, 23 Dec: "the pitch is disappearing in the lining"): the flip was a hard switch at the point straight in
	// front of the camera, so a seam slid across the pitch with every pan and cut a stripe into slivers.  The bands
	// now keep their shade, as on eFootball's pitch.
	float band = t.g * 2.0 - 1.0;
	vec3 g = grass * (1.0 + mow_contrast * band);
	// blades: fine multi-scale variation and a micro-normal
	// #734: each octave fades out once its cells are smaller than about two pixels (px = metres per pixel).
	// Unfiltered, a 61-per-metre hash and the 28-per-metre micro-normal gave every pixel at broadcast distance
	// an unrelated value - single-pixel salt and pepper on the grass that shimmered as the camera moved (the grain)
	float px = max(length(fwidth(world_pos.xz)), 1e-4);
	float f1 = clamp(2.0 - 7.0 * px * 2.0, 0.0, 1.0), f2 = clamp(2.0 - 23.0 * px * 2.0, 0.0, 1.0);
	float f3 = clamp(2.0 - 61.0 * px * 2.0, 0.0, 1.0), fm = clamp(2.0 - 28.0 * px * 2.0, 0.0, 1.0);
	float n1 = cell(world_pos.xz * 7.0), n2 = cell(world_pos.xz * 23.0 + 3.1), n3 = cell(world_pos.xz * 61.0 + 7.7);
	g *= 1.0 + noise_amount * (0.05 * f1 * (n1 - 0.5) + 0.04 * f2 * (n2 - 0.5) + 0.03 * f3 * (n3 - 0.5));
	vec2 micro = world_pos.xz * 28.0;
	float h1 = hash(floor(micro)), h2 = hash(floor(micro + vec2(1.0, 0.0))), h3 = hash(floor(micro + vec2(0.0, 1.0)));
	NORMAL_MAP = vec3(0.5 + (h2 - h1) * 0.3 * fm * noise_amount, 0.5 + (h3 - h1) * 0.3 * fm * noise_amount, 1.0);
	float w = clamp(t.b * wear_amount * 1.6, 0.0, 1.0);
	g = mix(g, worn * (1.0 + 0.2 * f2 * (n2 - 0.5)), w * 0.75);
	g *= 1.0 - wetness * 0.18;
	vec3 c = mix(g, paint * (0.97 + 0.06 * f3 * (n3 - 0.5)) * (1.0 - 0.12 * line_soft), mix(smoothstep(0.2, 0.7, lines), clamp(lines * 1.6, 0.0, 1.0), max(line_soft, line_aa)) * (1.0 - 0.15 * line_soft));
	// #734: with line_soft the paint weight is the filtered (mipmapped) line coverage, not a 0.2-0.7 smoothstep -
	// the smoothstep re-sharpened every line edge into a one-pixel stair
	ALBEDO = c;
	ROUGHNESS = mix(0.92, 0.38, wetness) + w * 0.05;
	SPECULAR = mix(0.18, 0.55, wetness);
}
