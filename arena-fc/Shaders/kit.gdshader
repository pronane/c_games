// Arena FC - football kit on the Sprite Forge tailor atlas (sforge.tailor / sforge.kitdesign v11.30).
// One shader for shirt, shorts, socks and boots: the masks come from Sprite Forge, the colours,
// pattern, name and number from the player's CharacterSpec.  Layout: Data/textures/kit/kit_layout.json.
shader_type spatial;
render_mode cull_disabled, diffuse_burley, specular_schlick_ggx;

uniform sampler2D pattern_tex : hint_default_black, filter_linear_mipmap;   // L: secondary colour
uniform sampler2D detail_tex : hint_default_white, filter_linear_mipmap;    // R trim, G boot detail, B fabric
uniform sampler2D glyph_tex : hint_default_black, filter_linear_mipmap;     // R fill, G outline

// #547 / Sprite Forge v11.46 (sforge.lookmaps): per-garment surface maps from Meshy, one set for every team.
// Each map covers its garment's part of the kit atlas through a texture transform (uv * scale + offset,
// from the GLB's KHR_texture_transform, which Godot's importer drops).  Grey detail: 0.5 = unchanged, the
// team colour is multiplied by 2 x detail.  ORM: R occlusion, G roughness, B metal.  use_maps is off on
// LOD2 (broadcast distance) and when the GLB has no maps.
uniform bool use_maps = false;
uniform bool use_normal_maps = true;
uniform sampler2D jersey_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_disable;
uniform sampler2D jersey_orm : hint_default_white, filter_linear_mipmap_anisotropic, repeat_disable;
uniform sampler2D jersey_grey : hint_default_white, filter_linear_mipmap_anisotropic, repeat_disable;
uniform sampler2D shorts_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_disable;
uniform sampler2D shorts_orm : hint_default_white, filter_linear_mipmap_anisotropic, repeat_disable;
uniform sampler2D shorts_grey : hint_default_white, filter_linear_mipmap_anisotropic, repeat_disable;
uniform sampler2D socks_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_disable;
uniform sampler2D socks_orm : hint_default_white, filter_linear_mipmap_anisotropic, repeat_disable;
uniform sampler2D socks_grey : hint_default_white, filter_linear_mipmap_anisotropic, repeat_disable;
uniform sampler2D boots_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_disable;
uniform sampler2D boots_orm : hint_default_white, filter_linear_mipmap_anisotropic, repeat_disable;
uniform sampler2D boots_grey : hint_default_white, filter_linear_mipmap_anisotropic, repeat_disable;
uniform vec4 jersey_xf = vec4(1.0, 1.0, 0.0, 0.0);   // scale.xy, offset.xy
uniform vec4 shorts_xf = vec4(1.0, 1.0, 0.0, 0.0);
uniform vec4 socks_xf = vec4(1.0, 1.0, 0.0, 0.0);
uniform vec4 boots_xf = vec4(1.0, 1.0, 0.0, 0.0);
uniform float normal_strength = 1.0;
// #734 / #735 eFootball look (Forward+, RenderProfile.KitLook): kit colour vibrance; the grazing-angle rim
// (bright silhouette pixels at broadcast distance); the weave normal map's strength once its texels are smaller
// than a pixel (it only adds shimmer there)
uniform float vibrance = 1.0;
uniform float rim_scale = 1.0;
uniform float normal_far = 1.0;
uniform float albedo_scale = 1.0;   // QA / look: real cloth whites sit near 0.8 albedo, not 1.0

uniform vec3 primary : source_color = vec3(0.84, 0.15, 0.24);
uniform vec3 secondary : source_color = vec3(1.0);
uniform vec3 trim : source_color = vec3(0.08, 0.13, 0.24);
uniform vec3 shorts : source_color = vec3(0.08, 0.13, 0.24);
uniform vec3 socks : source_color = vec3(1.0);
uniform vec3 boots : source_color = vec3(0.07);
uniform vec3 boot_detail : source_color = vec3(0.92);
uniform vec3 print_fill : source_color = vec3(1.0);
uniform vec3 print_edge : source_color = vec3(0.05);
uniform float roughness_cloth = 0.78;
uniform float roughness_boot = 0.32;
uniform float wet = 0.0;          // rain darkens and glosses the cloth
uniform float dirt = 0.0;         // grass and mud stains build up on shorts and socks

// cloth flutter (Sprite Forge tailor v11.37): UV2.x = amplitude along the normal (m, negative on the
// turned-in hems), UV2.y = phase round the hem.  Zero on the collar, waistband, socks and boots.
uniform float flutter_speed = 0.0;   // 0 standing .. 1 sprinting (set per player each frame)
uniform float wind = 0.0;            // 0 calm .. 1 gale
uniform float flutter_seed = 0.0;    // de-syncs the players

uniform int number = 10;
uniform int name_len = 0;
uniform int name_chars[14];

// glyph grid (kit_layout.json)
const vec2 GRID = vec2(8.0, 5.0);
const float CELL_ASPECT = 96.0 / 144.0;
// print rectangles (u0, v0, u1, v1)
const vec4 BACK_NAME = vec4(0.60, 0.075, 0.90, 0.135);
const vec4 BACK_NUMBER = vec4(0.58, 0.15, 0.92, 0.42);   // Sprite Forge tailor.PRINT (6 Dec: a third taller, eFootball-size backs)
const vec4 FRONT_NUMBER = vec4(0.21, 0.17, 0.29, 0.25);
const vec4 SHORTS_NUMBER = vec4(0.53, 0.60, 0.58, 0.65);   // Sprite Forge tailor.PRINT (v11.46: on the panel, not the gap)
const vec4 CREST = vec4(0.31, 0.065, 0.37, 0.125);

float hash12(vec2 p) { return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453); }

// sample one glyph cell at local coords q (0..1)
vec2 glyph(int idx, vec2 q) {
	vec2 cell = vec2(float(idx % 8), float(idx / 8));
	vec2 uv = (cell + clamp(q, vec2(0.0), vec2(1.0))) / GRID;
	return texture(glyph_tex, uv).rg;
}

// text in a rect: returns (fill, outline)
vec2 print_text(vec2 uv, vec4 r, int count, int which) {
	if (uv.x < r.x || uv.x >= r.z || uv.y < r.y || uv.y >= r.w || count <= 0) return vec2(0.0);
	float w = r.z - r.x, h = r.w - r.y;
	float cw = min(w / float(count), h * CELL_ASPECT);
	float x0 = r.x + (w - cw * float(count)) * 0.5;
	float k = floor((uv.x - x0) / cw);
	if (k < 0.0 || k >= float(count)) return vec2(0.0);
	vec2 q = vec2((uv.x - x0 - k * cw) / cw, (uv.y - r.y) / h);
	int ki = int(k);
	int idx = 39;
	if (which == 0) {
		idx = name_chars[min(ki, 13)];
	} else {
		int tens = number / 10;
		idx = count == 2 ? (ki == 0 ? tens : number - tens * 10) : number;
	}
	return glyph(idx, q);
}

void vertex() {
	float a = UV2.x;
	if (a != 0.0) {
		float ph = UV2.y * 6.2831853;
		float drive = clamp(flutter_speed + wind * 0.6, 0.0, 1.4);
		float t = TIME * (4.0 + 10.0 * flutter_speed) + flutter_seed * 17.0;
		// a ripple running round the hem plus a slower billow; barely there standing still
		float w = sin(t + ph * 3.0) * 0.6 + sin(t * 1.63 - ph * 5.0 + 1.3) * 0.4;
		VERTEX += NORMAL * a * (0.12 + 0.88 * drive) * w;
	}
}

// (normal, orm, grey) for the garment at uv; gradients taken outside the branch keep mips stable at panel edges
void garment_maps(vec2 uv, bool shirt, bool is_shorts, bool is_socks, out vec3 nrm, out vec3 orm, out float grey) {
	vec2 dx = dFdx(uv), dy = dFdy(uv);
	vec4 xf = shirt ? jersey_xf : (is_shorts ? shorts_xf : (is_socks ? socks_xf : boots_xf));
	vec2 m = uv * xf.xy + xf.zw;
	vec2 mdx = dx * xf.xy, mdy = dy * xf.xy;
	if (shirt) {
		nrm = textureGrad(jersey_normal, m, mdx, mdy).rgb; orm = textureGrad(jersey_orm, m, mdx, mdy).rgb; grey = textureGrad(jersey_grey, m, mdx, mdy).r;
	} else if (is_shorts) {
		nrm = textureGrad(shorts_normal, m, mdx, mdy).rgb; orm = textureGrad(shorts_orm, m, mdx, mdy).rgb; grey = textureGrad(shorts_grey, m, mdx, mdy).r;
	} else if (is_socks) {
		nrm = textureGrad(socks_normal, m, mdx, mdy).rgb; orm = textureGrad(socks_orm, m, mdx, mdy).rgb; grey = textureGrad(socks_grey, m, mdx, mdy).r;
	} else {
		nrm = textureGrad(boots_normal, m, mdx, mdy).rgb; orm = textureGrad(boots_orm, m, mdx, mdy).rgb; grey = textureGrad(boots_grey, m, mdx, mdy).r;
	}
}

void fragment() {
	vec2 uv = UV;
	vec3 det = texture(detail_tex, uv).rgb;
	bool shirt = uv.y < 0.5 || (uv.y < 0.75 && uv.x < 0.5);
	bool is_shorts = uv.y >= 0.5 && uv.y < 0.75 && uv.x >= 0.5;
	bool is_socks = uv.y >= 0.75 && uv.x < 0.5;
	bool is_boot = uv.y >= 0.75 && uv.x >= 0.5;
	vec3 col;
	float rough = roughness_cloth;
	if (shirt) {
		float m = texture(pattern_tex, uv).r;
		col = mix(primary, secondary, m);
	} else if (is_shorts) {
		col = shorts;
	} else if (is_socks) {
		col = socks;
	} else {
		col = boots;
		rough = roughness_boot;
	}
	if (!is_boot) col = mix(col, trim, det.r);
	else col = mix(col, boot_detail, step(0.2, det.g));
	// printing: number on the back, front and shorts, name across the shoulders
	int ndig = number >= 10 ? 2 : (number > 0 ? 1 : 0);   // 0 = no number (officials)
	vec2 p = print_text(uv, BACK_NUMBER, ndig, 1);
	p = max(p, print_text(uv, FRONT_NUMBER, ndig, 1));
	// #547: the shorts number is off until Sprite Forge's decal atlas gives it a print area: on the v11.46
	// shorts island the rect still splits the two digits across both legs (see #546)
	// p = max(p, print_text(uv, SHORTS_NUMBER, ndig, 1));
	p = max(p, print_text(uv, BACK_NAME, name_len, 0));
	col = mix(col, print_edge, p.g * (1.0 - p.r));
	col = mix(col, print_fill, p.r);
	// crest: an original shield in the trim colour with the secondary inside
	if (uv.x >= CREST.x && uv.x < CREST.z && uv.y >= CREST.y && uv.y < CREST.w) {
		vec2 q = (uv - CREST.xy) / (CREST.zw - CREST.xy) * 2.0 - 1.0;
		float shield = step(abs(q.x), 0.8 - max(q.y, 0.0) * 0.7) * step(-0.85, q.y);
		float inner = step(abs(q.x), 0.58 - max(q.y, 0.0) * 0.6) * step(-0.62, q.y);
		col = mix(col, trim, shield);
		col = mix(col, secondary, inner * 0.9);
		rough = mix(rough, 0.45, shield);
	}
	// cloth weave + seams (the Meshy fabric detail when the GLB has it); grass stains on the shorts and
	// socks as the match goes on
	vec3 nrm = vec3(0.5, 0.5, 1.0), orm = vec3(1.0, rough, 0.0);
	float grey = 0.5;
	if (use_maps) {
		garment_maps(uv, shirt, is_shorts, is_socks, nrm, orm, grey);
		col *= clamp(2.0 * grey, 0.0, 1.6);
		// the map's roughness carries the weave; the boot keeps its glossier upper
		rough = is_boot ? mix(rough, orm.g, 0.5) : orm.g;
	} else {
		col *= det.b;
	}
	if (dirt > 0.0 && (is_shorts || is_socks)) {
		float n = hash12(floor(uv * 160.0)) * 0.6 + hash12(floor(uv * 23.0)) * 0.4;
		float s = smoothstep(1.0 - dirt * 0.6, 1.0, n);
		col = mix(col, vec3(0.24, 0.30, 0.13), s * 0.55);
	}
	col *= 1.0 - wet * 0.22;
	float luma = dot(col, vec3(0.2126, 0.7152, 0.0722));
	col = clamp(mix(vec3(luma), col, vibrance), 0.0, 1.0);
	col *= albedo_scale;
	ALBEDO = col;
	if (use_maps) {
		AO = orm.r;
		AO_LIGHT_AFFECT = 0.25;
		if (use_normal_maps) {
			NORMAL_MAP = nrm;
			float tpp = max(length(dFdx(UV)), length(dFdy(UV))) * 2048.0;   // atlas texels per pixel
			NORMAL_MAP_DEPTH = normal_strength * mix(1.0, normal_far, clamp((tpp - 1.0) / 3.0, 0.0, 1.0));
		}
	}
	// specular anti-aliasing: where the surface normal swings within a pixel, raise the roughness so the
	// highlight can't break up into single bright pixels (the "frazzled" edge at broadcast distance)
	vec3 dn = fwidth(NORMAL);
	float variance = clamp(dot(dn, dn), 0.0, 0.18);
	rough = sqrt(clamp(rough * rough + variance, 0.0, 1.0));
	ROUGHNESS = mix(rough, rough * 0.55, wet);
	SPECULAR = is_boot ? 0.6 : 0.35;
	// a sheen at grazing angles reads as knitted polyester under floodlights
	float fres = pow(1.0 - clamp(dot(NORMAL, VIEW), 0.0, 1.0), 3.0);
	RIM = (is_boot ? 0.1 : 0.35 * fres + 0.1) * rim_scale;
	RIM_TINT = 0.5;
}
