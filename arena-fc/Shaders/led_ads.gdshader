// Arena FC - pitch-side LED ring (Sprite Forge sforge.stadium ad_ring + sforge.adboards atlas, v11.32).
// UV.x runs once round the ground, UV.y top->bottom.  The ring is cut into boards; each shows one sponsor
// row of the atlas, scrolling, and the whole ring cuts to the next set every `cycle` seconds (a goal
// flashes the home / away colours via `flash`).
shader_type spatial;
render_mode unshaded, cull_disabled;
uniform sampler2D atlas : source_color, filter_linear_mipmap, repeat_enable;
uniform float rows = 8.0;
uniform float boards = 36.0;
uniform float cycle = 9.0;
uniform float scroll = 0.08;
uniform float brightness = 1.15;
uniform float flash = 0.0;
// #758: the boards' clock, fed from the game's frame time (the engine clock counted loading frames too, so which
// advert was up in a capture shifted with load time - a white board flipped a graphics gate); < 0: engine clock
uniform float board_time = -1.0;
uniform vec3 flash_a : source_color = vec3(0.84, 0.15, 0.24);
uniform vec3 flash_b : source_color = vec3(1.0);
float hash(float n) { return fract(sin(n * 91.7) * 43758.5); }
varying vec3 world_pos;
void vertex() { world_pos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz; }
void fragment() {
	// #758: from behind (the near touchline and goal ends on the TV camera) a board is its dark back, not a mirrored advert
	vec3 wn = cross(dFdx(world_pos), dFdy(world_pos));
	wn *= sign(dot(wn.xz, world_pos.xz));                    // the ring runs round the pitch, so this points outwards
	bool behind = dot(wn, CAMERA_POSITION_WORLD - world_pos) > 0.0;
	float t = board_time >= 0.0 ? board_time : TIME;
	// #758: the ring slides as one strip, seams and all.  Each board used to scroll its advert inside a fixed frame,
	// so the words wrapped and were cut at the seams ("ARENA FCRGY").
	float along = UV.x * boards + t * scroll;
	float b = mod(floor(along), boards);
	float in_board = fract(along);
	float set_i = floor(t / cycle);
	float row = floor(hash(b * 0.37 + set_i * 1.31) * rows);
	vec3 col = textureGrad(atlas, vec2(in_board, (row + clamp(UV.y, 0.02, 0.98)) / rows), dFdx(vec2(UV.x * boards, UV.y / rows)), dFdy(vec2(UV.x * boards, UV.y / rows))).rgb;
	// LED pixel grid and a soft edge between boards
	vec2 px = fract(vec2(UV.x * boards * 160.0, UV.y * 24.0));
	col *= 0.82 + 0.18 * step(0.18, px.x) * step(0.18, px.y);
	float edge = smoothstep(0.0, 0.004, in_board) * smoothstep(0.0, 0.004, 1.0 - in_board);
	col *= 0.4 + 0.6 * edge;
	if (flash > 0.0) col = mix(col, mod(floor(t * 4.0 + b), 2.0) < 1.0 ? flash_a : flash_b, flash);
	ALBEDO = behind ? vec3(0.03, 0.035, 0.045) : col * brightness;
}
