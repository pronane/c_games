/*  stadium.c - lighting, static shadow map, procedural stadium, pitch and sky.
 *  #included from main.c (unity build: the build scripts still compile just
 *  main.c + game.c).
 *
 *  Look references: Croke Park (tiered blue seats under a cantilever roof,
 *  Hill 16 terrace at one end), a county ground covered stand with yellow and
 *  blue seats and open terraces, and striped mowed grass.
 *
 *  World space: pitch centre at the origin, x along the pitch (-70..70),
 *  z across it (-42.5..42.5), y up. The broadcast camera sits on +z looking
 *  toward the main (far) stand on -z.
 */
#include "rlgl.h"
#include "gaa_render_tier.h"
#include "painted_crowd.h"

/* ---- dual-tier graphics configuration -------------------------------------- */
static GaaRenderTier renderTier = GAA_RENDER_TIER_LAPTOP;
static GaaRenderConfig renderCfg;
static GaaWeatherMode weatherMode = GAA_WEATHER_DAY;
static GaaWeatherConfig weatherCfg;
static int replayDofActive = 0;
static int tierAutoMode = 1;       /* 1 = auto-detected & eligible for FPS fallback */
static int tierUserLocked = 0;     /* 1 = explicit user settings.txt or --tier */
static int noPostFx = 0;
static char gpuRendererStr[128] = "Unknown";
static char gpuGlVersionStr[128] = "Unknown";   /* #828: driver string for bench reports */

/* ---- shaders --------------------------------------------------------------- */
static const char *LIT_VS =
"#version 330\n"
"in vec3 vertexPosition; in vec2 vertexTexCoord; in vec3 vertexNormal; in vec4 vertexColor;\n"
"uniform mat4 mvp; uniform mat4 matModel; uniform mat4 matNormal;\n"
"uniform float uTime;\n"
"out vec3 fragPosition; out vec2 fragTexCoord; out vec4 fragColor; out vec3 fragNormal; out float fragEmissive;\n"
"out vec3 fragLocalPos; out vec3 fragLocalNormal; out float fragHandWeight; out float fragSurf;\n"
"void main(){\n"
"  vec3 p = vertexPosition; vec4 c = vertexColor;\n"
"  fragEmissive = 0.0; fragSurf = 0.0;\n"
"  if (abs(c.a - 253.0/255.0) < 0.002) {            /* floodlight bank */\n"
"    fragEmissive = 1.0; c.a = 1.0;\n"
"  } else if (abs(c.a - 252.0/255.0) < 0.002) {     /* venue scan: precast concrete */\n"
"    fragSurf = 1.0; c.a = 1.0;\n"
"  } else if (abs(c.a - 251.0/255.0) < 0.002) {     /* venue scan: moulded seat shell */\n"
"    fragSurf = 2.0; c.a = 1.0;\n"
"  } else if (abs(c.a - 250.0/255.0) < 0.002) {     /* venue scan: corrugated roof cladding */\n"
"    fragSurf = 3.0; c.a = 1.0;\n"
"  } else if (abs(c.a - 254.0/255.0) < 0.002) {     /* painted crowd: people move in the fragment shader */\n"
"    fragEmissive = -1.0; c.a = 1.0;\n"
"  }\n"
"  fragLocalPos = p;\n"
"  fragLocalNormal = normalize(vertexNormal);\n"
"  fragHandWeight = 0.0;\n"
"  fragPosition = vec3(matModel*vec4(p,1.0));\n"
"  fragTexCoord = vertexTexCoord; fragColor = c;\n"
"  fragNormal = normalize(vec3(matNormal*vec4(vertexNormal,0.0)));\n"
"  gl_Position = mvp*vec4(p,1.0);\n"
"}\n";

static const char *LIT_FS =
"#version 330\n"
"in vec3 fragPosition; in vec2 fragTexCoord; in vec4 fragColor; in vec3 fragNormal; in float fragEmissive;\n"
"in vec3 fragLocalPos; in vec3 fragLocalNormal; in float fragHandWeight; in float fragSurf;\n"
"uniform sampler2D texture0; uniform vec4 colDiffuse;\n"
"uniform vec3 lightDir; uniform vec3 sunColor; uniform vec3 skyColor; uniform vec3 groundColor; uniform vec3 hazeColor;\n"
"uniform vec3 viewPos; uniform mat4 lightVP; uniform sampler2D shadowMap; uniform int useShadow; uniform float shadowTexel;\n"
"uniform mat4 playerLightVP; uniform sampler2D playerShadowMap; uniform int usePlayerShadow; uniform float playerShadowTexel;\n"
"uniform int uSpecWrap; uniform float uHdrBoost; uniform float uWetness; uniform int uFloodlights;\n"
"uniform int uMaterialRole; uniform int uPbrTier; uniform int uShirtNum; uniform float uGrassStain;\n"
"uniform vec3 uKitPrimary; uniform vec3 uKitTrim; uniform float uTime; uniform float uExcite;\n"
"uniform sampler2D uNormalMap; uniform sampler2D uRoughAoMap;\n"
"uniform int uHasNormalMap; uniform int uHasRoughAoMap; uniform int uCountyId;\n"
"uniform int uKitPart; uniform int uGloveMode;\n"
"out vec4 finalColor;\n"
"const float PI_VAL = 3.14159265;\n"
"float vhash(vec2 q){ return fract(sin(dot(q, vec2(127.1, 311.7))) * 43758.5453); }\n"
"float vnoise(vec2 q){\n"
"  vec2 i = floor(q); vec2 f = fract(q); f = f*f*(3.0 - 2.0*f);\n"
"  return mix(mix(vhash(i), vhash(i + vec2(1.0, 0.0)), f.x),\n"
"             mix(vhash(i + vec2(0.0, 1.0)), vhash(i + vec2(1.0, 1.0)), f.x), f.y);\n"
"}\n"
"float dGGX(float ndh, float rough){\n"
"  float a = max(rough * rough, 0.025);\n"
"  float a2 = a * a;\n"
"  float denom = ndh * ndh * (a2 - 1.0) + 1.0;\n"
"  return a2 / max(PI_VAL * denom * denom, 1e-4);\n"
"}\n"
"float gSchlickGGX(float ndv, float rough){\n"
"  float r = rough + 1.0;\n"
"  float k = (r * r) / 8.0;\n"
"  return ndv / max(ndv * (1.0 - k) + k, 1e-4);\n"
"}\n"
"float gSmithGGX(float ndv, float ndl, float rough){\n"
"  return gSchlickGGX(ndv, rough) * gSchlickGGX(ndl, rough);\n"
"}\n"
"vec3 fSchlickRough(float cosTheta, vec3 F0, float rough){\n"
"  return F0 + (max(vec3(1.0 - rough), F0) - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);\n"
"}\n"
"vec3 envBRDFApprox(vec3 F0, float rough, float ndv){\n"
"  const vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022);\n"
"  const vec4 c1 = vec4( 1.0,  0.0425,  1.04, -0.04);\n"
"  vec4 r = rough * c0 + c1;\n"
"  float a004 = min(r.x * r.x, exp2(-9.28 * ndv)) * r.x + r.y;\n"
"  vec2 ab = vec2(-1.04, 1.04) * a004 + r.zw;\n"
"  return F0 * ab.x + ab.y;\n"
"}\n"
"vec3 sampleStadiumIBL(vec3 dir, float rough, vec3 skyCol, vec3 gndCol, int flood){\n"
"  float h = clamp(dir.y * 0.5 + 0.5, 0.0, 1.0);\n"
"  vec3 baseEnv = mix(gndCol * 0.85, skyCol * 1.15, smoothstep(0.15, 0.92, h));\n"
"  float hor = exp(-abs(dir.y) * mix(7.0, 2.2, rough));\n"
"  vec3 standTint = mix(vec3(0.20, 0.24, 0.30), skyCol, 0.45);\n"
"  baseEnv = mix(baseEnv, standTint, hor * 0.45);\n"
"  if (flood >= 1) {\n"
"    const vec3 fdirs[4] = vec3[4](\n"
"      normalize(vec3(-0.72, 0.44, -0.54)), normalize(vec3(0.72, 0.44, -0.54)),\n"
"      normalize(vec3(-0.72, 0.44,  0.54)), normalize(vec3(0.72, 0.44,  0.54))\n"
"    );\n"
"    float lobe = mix(48.0, 4.5, rough * rough);\n"
"    for (int i = 0; i < 4; i++)\n"
"      baseEnv += vec3(0.95, 0.98, 1.08) * pow(max(dot(dir, fdirs[i]), 0.0), lobe) * 0.55;\n"
"  }\n"
"  return baseEnv;\n"
"}\n"
"/* Shirt numbers: block figures with cut corners, drawn from strokes so they stay sharp at any size. */\n"
"float strokeBox(vec2 p, vec2 c, vec2 h){ vec2 q = abs(p - c) - h; return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0); }\n"
"float digitDist(int d, vec2 p){                  /* figure 1.0 wide and 1.7 tall about the origin */\n"
"  const int seg[10] = int[10](63, 6, 91, 79, 102, 109, 125, 7, 127, 111);   /* top, right x2, bottom, left x2, middle */\n"
"  const float w = 0.13;\n"
"  int m = (d < 0 || d > 9) ? 0 : seg[d];\n"
"  float r = 9.0;\n"
"  if (d == 1) return min(strokeBox(p, vec2(0.04, 0.0), vec2(w, 0.85)), strokeBox(p, vec2(-0.14, 0.68), vec2(0.18, 0.11)));\n"
"  if ((m & 1) != 0) r = min(r, strokeBox(p, vec2(0.0, 0.72), vec2(0.5, w)));\n"
"  if ((m & 2) != 0) r = min(r, strokeBox(p, vec2(0.37, 0.36), vec2(w, 0.49)));\n"
"  if ((m & 4) != 0) r = min(r, strokeBox(p, vec2(0.37, -0.36), vec2(w, 0.49)));\n"
"  if ((m & 8) != 0) r = min(r, strokeBox(p, vec2(0.0, -0.72), vec2(0.5, w)));\n"
"  if ((m & 16) != 0) r = min(r, strokeBox(p, vec2(-0.37, -0.36), vec2(w, 0.49)));\n"
"  if ((m & 32) != 0) r = min(r, strokeBox(p, vec2(-0.37, 0.36), vec2(w, 0.49)));\n"
"  if ((m & 64) != 0) r = min(r, strokeBox(p, vec2(0.0, 0.0), vec2(0.5, w)));\n"
"  return max(r, (abs(p.x) + abs(p.y) - 1.17) * 0.7071);\n"
"}\n"
"float jerseyNumFill(int num, vec2 buv, out float outline){   /* buv: figure height is 1.7 */\n"
"  float d = num < 10 ? digitDist(num, buv) :\n"
"            min(digitDist(num / 10, buv + vec2(num / 10 == 1 ? 0.40 : 0.60, 0.0)), digitDist(num - (num / 10) * 10, buv - vec2(num / 10 == 1 ? 0.42 : 0.60, 0.0)));\n"
"  float aa = clamp(fwidth(buv.y) * 0.75, 0.004, 0.25);\n"
"  float fill = 1.0 - smoothstep(-aa, aa, d);\n"
"  outline = (1.0 - smoothstep(0.10 - aa, 0.10 + aa, d)) - fill;\n"
"  return fill;\n"
"}\n"
"void main(){\n"
"  vec4 tex;\n"
"  if (fragEmissive < -0.5) {                       /* each person sways, or jumps when it gets exciting */\n"
"    float band = floor(fragTexCoord.y*8.0), h = fragTexCoord.y*8.0 - band, seat = floor(fragTexCoord.x*32.0);\n"
"    float ph = fract(sin(seat*12.9898 + floor(fragPosition.y*2.0)*78.233)*43758.5453)*6.2832;\n"
"    float wave = max(0.0, sin(uTime*2.8 - fragPosition.x*0.055 + fragPosition.z*0.03));\n"
"    h += (max(0.0, sin(uTime*(1.6 + uExcite*7.0) + ph)) + wave*uExcite)*(0.008 + 0.13*uExcite);\n"
"    tex = textureGrad(texture0, vec2(fragTexCoord.x, (band + clamp(h, 0.01, 0.99))/8.0), dFdx(fragTexCoord), dFdy(fragTexCoord))*colDiffuse*fragColor;\n"
"    if (tex.a < 0.45) discard;                     /* between two heads the next row shows */\n"
"    tex.a = 1.0;\n"
"  } else tex = texture(texture0, fragTexCoord)*colDiffuse*fragColor;\n"
"  if (tex.a < (uMaterialRole == 3 ? 0.38 : 0.02)) discard;\n"
"  if (fragEmissive > 0.5) {\n"
"    vec3 glow = uFloodlights >= 1 ? vec3(2.1, 2.25, 2.45) * max(uHdrBoost, 1.0) : vec3(0.55, 0.58, 0.64);\n"
"    finalColor = vec4(glow, 1.0);\n"
"    return;\n"
"  }\n"
"  vec3 n = normalize(fragNormal);\n"
"  if (!gl_FrontFacing) n = -n;\n"
"  bool isTurf = uMaterialRole == 0 && abs(n.y) > 0.92 && abs(fragPosition.y) < 0.08;\n"
"  if (isTurf) {\n"
"    float gx = sin(fragPosition.x*19.0 + cos(fragPosition.z*9.0)*0.7);\n"
"    float gz = cos(fragPosition.z*21.0 + sin(fragPosition.x*8.0)*0.7);\n"
"    float blade = uSpecWrap >= 1 ? 0.055 : 0.024;\n"
"    vec3 tOff = vec3(gx*blade, 0.0, gz*blade);\n"
"    if (uHasNormalMap >= 1) {\n"
"      vec3 tn = texture(uNormalMap, fragPosition.xz * 0.42).xyz * 2.0 - 1.0;\n"
"      float tAmp = uPbrTier >= 1 ? 0.14 : 0.07;\n"
"      tOff += vec3(tn.x * tAmp, 0.0, tn.y * tAmp);\n"
"    }\n"
"    n = normalize(n + tOff);\n"
"  }\n"
"  int effRole = uMaterialRole;\n"
"  if (effRole == 5) {\n"
"    if (fragLocalPos.y > 0.66 && fragLocalPos.y < 1.48) {\n"
"      float dPrim = length(tex.rgb - uKitPrimary);\n"
"      float dTrim = length(tex.rgb - uKitTrim);\n"
"      if (dPrim < 0.34 || dTrim < 0.28 || (fragLocalNormal.z < -0.25 && fragLocalPos.y > 1.05)) effRole = 1;\n"
"      else if (tex.r > 0.55 && tex.g > 0.36 && tex.r - tex.b > 0.14) effRole = 2;\n"
"    } else if (fragLocalPos.y <= 0.66 && tex.r > 0.55 && tex.g > 0.36 && tex.r - tex.b > 0.14) {\n"
"      effRole = 2;\n"
"    }\n"
"  }\n"
"  if (effRole == 2) {     /* the painted arms are far redder than the faces: hold all skin to a natural range */\n"
"    float red = clamp((tex.r - tex.b) / max(tex.r, 0.01) * 2.0 - 0.7, 0.0, 1.0);\n"
"    vec3 even = vec3(tex.r, max(tex.g, tex.r * 0.675), max(tex.b, tex.r * 0.505));\n"
"    tex.rgb = mix(tex.rgb, even, 0.9) * mix(1.0, mix(1.45, 1.0, smoothstep(0.16, 0.45, tex.r)), red);\n"
"  }\n"
"  float matAo = 1.0;\n"
"  float kitRough = 0.78;\n"
"  float stadRough = -1.0;\n"
"  if (fragSurf > 0.5 && effRole == 0) {           /* venue scan micro-structure (sforge venuescan v13) */\n"
"    vec3 an = abs(n);\n"
"    vec2 tp = an.y > 0.6 ? fragPosition.xz : (an.x > an.z ? fragPosition.zy : fragPosition.xy);\n"
"    vec3 tUpS = an.y < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(0.0, 0.0, 1.0);\n"
"    vec3 tXS = normalize(cross(tUpS, n));\n"
"    vec3 tYS = cross(n, tXS);\n"
"    float dAmp = uPbrTier >= 1 ? 1.0 : 0.55;\n"
"    if (fragSurf < 1.5) {                          /* precast concrete: aggregate + joints + rain streaks */\n"
"      float agg = vnoise(tp*14.0) - 0.5;\n"
"      float agg2 = vnoise(tp*34.0 + vec2(7.3, 2.1)) - 0.5;\n"
"      vec2 jd = abs(fract(tp/3.0 + 0.5) - 0.5) * 3.0;\n"
"      float joint = 1.0 - smoothstep(0.015, 0.05, min(jd.x, jd.y));\n"
"      float streak = an.y < 0.6 ? pow(vnoise(vec2(tp.x*2.1, tp.y*0.13)), 2.0) : 0.0;\n"
"      n = normalize(n + (tXS*agg + tYS*agg2) * 0.20 * dAmp);\n"
"      tex.rgb *= 1.0 - 0.15*joint - 0.10*streak + 0.07*agg;\n"
"      stadRough = clamp(0.80 + 0.10*agg2 + 0.10*streak, 0.62, 0.95);\n"
"    } else if (fragSurf < 2.5) {                   /* moulded seat shell: orange-peel + sun fade */\n"
"      float peel = vnoise(tp*46.0) - 0.5;\n"
"      float peel2 = vnoise(tp*46.0 + vec2(9.7, 3.3)) - 0.5;\n"
"      float fade = vnoise(tp*0.55 + vec2(3.1, 8.2));\n"
"      n = normalize(n + (tXS*peel + tYS*peel2) * 0.10 * dAmp);\n"
"      tex.rgb = mix(tex.rgb, vec3(dot(tex.rgb, vec3(0.299, 0.587, 0.114))) * 1.3 + vec3(0.05), 0.15*fade);\n"
"      stadRough = clamp(0.52 + 0.12*peel + 0.16*fade, 0.40, 0.80);\n"
"    } else {                                       /* corrugated cladding: ridges + seams + weathering */\n"
"      float ph = dot(fragPosition, tXS) * 52.36;   /* 2pi / 0.12 m ridge pitch */\n"
"      float ridge = sin(ph);\n"
"      vec2 sd = abs(fract(tp/0.72 + 0.5) - 0.5) * 0.72;\n"
"      float seam = 1.0 - smoothstep(0.008, 0.03, min(sd.x, sd.y));\n"
"      float wst = pow(vnoise(vec2(tp.x*1.7, tp.y*0.11)), 2.0);\n"
"      n = normalize(n + tXS * cos(ph) * 0.26 * dAmp);\n"
"      tex.rgb *= 1.0 - 0.10*seam - 0.08*wst + 0.035*ridge;\n"
"      stadRough = clamp(0.40 + 0.06*(1.0 - ridge) + 0.28*wst, 0.32, 0.80);\n"
"    }\n"
"  }\n"
"  if (effRole == 6) {\n"
"    if (uHasNormalMap >= 1) {\n"
"      vec3 bn = texture(uNormalMap, fragTexCoord).xyz * 2.0 - 1.0;\n"
"      vec3 tUp = abs(n.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(0.0, 0.0, 1.0);\n"
"      vec3 tX = normalize(cross(tUp, n));\n"
"      vec3 tY = cross(n, tX);\n"
"      float bAmp = uPbrTier >= 1 ? 0.34 : 0.18;\n"
"      n = normalize(n + (tX * bn.x + tY * bn.y) * bAmp);\n"
"    }\n"
"    if (uHasRoughAoMap >= 1) {\n"
"      vec3 bra = texture(uRoughAoMap, fragTexCoord).rgb;\n"
"      kitRough = bra.r;\n"
"      matAo = mix(0.42, 1.0, bra.g);\n"
"    } else {\n"
"      kitRough = 0.48;\n"
"    }\n"
"  } else if (effRole == 1) {\n"
"    if (uHasNormalMap >= 1) {\n"
"      vec3 kn = texture(uNormalMap, fragTexCoord).xyz * 2.0 - 1.0;\n"
"      vec3 tUp = abs(n.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(0.0, 0.0, 1.0);\n"
"      vec3 tX = normalize(cross(tUp, n));\n"
"      vec3 tY = cross(n, tX);\n"
"      float nAmp = (uKitPart == 4) ? 0.14 : (uPbrTier >= 1 ? 0.22 : 0.11);\n"
"      n = normalize(n + (tX * kn.x + tY * kn.y) * nAmp);\n"
"    }\n"
"    float wx = sin(fragLocalPos.x*220.0 + fragLocalPos.y*40.0);\n"
"    float wy = cos(fragLocalPos.y*220.0 - fragLocalPos.z*40.0);\n"
"    float wAmp = (uKitPart == 4) ? 0.012 : (uPbrTier >= 1 ? 0.036 : 0.018);\n"
"    n = normalize(n + vec3(wx*wAmp, wy*wAmp, 0.0));\n"
"    matAo = 0.88 + 0.12*clamp((fragLocalPos.y - 0.62)/0.85, 0.0, 1.0);\n"
"    if (uHasRoughAoMap >= 1) {\n"
"      vec3 ra = texture(uRoughAoMap, fragTexCoord).rgb;\n"
"      kitRough = ra.r;\n"
"      matAo *= mix(0.62, 1.0, ra.g);\n"
"    }\n"
"    if (uKitPart == 1) {\n"
"      kitRough = clamp(kitRough * 0.86, 0.44, 0.74);\n"
"      float neck = length(vec2(fragLocalPos.x, (fragLocalPos.z + 0.02) * 0.9));      /* a collar, not a yoke */\n"
"      float collarBand = smoothstep(1.39, 1.41, fragLocalPos.y) * (1.0 - smoothstep(0.086, 0.094, neck));\n"
"      tex.rgb = mix(tex.rgb, uKitTrim, collarBand * 0.92);\n"
"      if (fragLocalPos.y < 1.005) matAo *= mix(0.84, 1.0, smoothstep(0.91, 1.005, fragLocalPos.y));\n"
"    } else if (uKitPart == 2) {\n"
"      kitRough = clamp(kitRough * 0.96, 0.56, 0.82);\n"
"      if (fragLocalPos.y < 0.88) matAo *= 0.96;\n"
"    } else if (uKitPart == 3) {\n"
"      float rib = sin(fragLocalPos.y * 190.0);\n"
"      n = normalize(n + vec3(0.0, rib * 0.055, 0.0));\n"
"      kitRough = 0.88;\n"
"      float hoop = smoothstep(0.355, 0.365, fragLocalPos.y) * smoothstep(0.405, 0.395, fragLocalPos.y);\n"
"      tex.rgb = mix(tex.rgb, uKitTrim, hoop * 0.72);\n"
"      matAo *= 0.90 + 0.10 * smoothstep(0.08, 0.38, fragLocalPos.y);\n"
"    } else if (uKitPart == 4) {\n"
"      bool isSole = fragLocalPos.y < 0.022;\n"
"      kitRough = isSole ? 0.76 : 0.32;\n"
"      if (isSole) tex.rgb = mix(tex.rgb, vec3(0.06, 0.06, 0.07), 0.85);\n"
"      else if (fragLocalPos.y > 0.085) tex.rgb = mix(tex.rgb, uKitTrim, 0.35);\n"
"      matAo *= isSole ? 0.72 : 0.92;\n"
"    }\n"
"    if (uShirtNum > 0 && uKitPart == 1 && fragLocalPos.z < 0.0 && fragLocalNormal.z < -0.15) {\n"
"      vec2 buv = vec2(-fragLocalPos.x, fragLocalPos.y - 1.215) / 0.150;    /* about 25 cm tall, as in the rules */\n"
"      float nOut = 0.0;\n"
"      float nFill = jerseyNumFill(uShirtNum, buv, nOut);\n"
"      bool pale = dot(uKitPrimary, vec3(0.299, 0.587, 0.114)) > 0.55;\n"
"      tex.rgb = mix(tex.rgb, pale ? vec3(0.95) : vec3(0.05, 0.06, 0.08), nOut);\n"
"      tex.rgb = mix(tex.rgb, pale ? vec3(0.06, 0.07, 0.10) : vec3(0.95, 0.96, 0.97), nFill);\n"
"    }\n"
"    if (uShirtNum > 0 && fragLocalPos.z > 0.04 && fragLocalNormal.z > 0.30 && fragLocalPos.x < -0.045 && fragLocalPos.x > -0.145 && fragLocalPos.y > 0.72 && fragLocalPos.y < 0.88) {\n"
"      vec2 suv = vec2(fragLocalPos.x + 0.095, fragLocalPos.y - 0.80) / 0.050;\n"
"      float sOut = 0.0;\n"
"      float sFill = jerseyNumFill(uShirtNum, suv, sOut);\n"
"      vec3 sNumCol = length(tex.rgb - uKitPrimary) < 0.28 ? uKitTrim : uKitPrimary;\n"
"      vec3 sEdgeCol = vec3(0.06, 0.07, 0.09);\n"
"      tex.rgb = mix(tex.rgb, sEdgeCol, sOut * 0.75);\n"
"      tex.rgb = mix(tex.rgb, sNumCol, sFill * 0.94);\n"
"    }\n"
"    if (uShirtNum > 0 && fragLocalPos.z > 0.03 && fragLocalNormal.z > 0.35 && fragLocalPos.x > 0.042 && fragLocalPos.x < 0.118 && fragLocalPos.y > 1.21 && fragLocalPos.y < 1.31) {\n"
"      vec2 cuv = vec2((fragLocalPos.x - 0.080)/0.034, (fragLocalPos.y - 1.26)/0.046);\n"
"      float shDist = max(abs(cuv.x), abs(cuv.y) + max(0.0, -cuv.y)*0.35);\n"
"      if (shDist < 0.95) {\n"
"        vec3 crestCol = mix(uKitPrimary*0.65, uKitTrim, step(0.0, cuv.x*cuv.y));\n"
"        if (uCountyId == 0) {\n"
"          float castle = (abs(cuv.x + 0.38) < 0.14 || abs(cuv.x) < 0.14 || abs(cuv.x - 0.38) < 0.14) && cuv.y > -0.35 && cuv.y < 0.40 ? 1.0 : 0.0;\n"
"          crestCol = mix(vec3(0.94, 0.95, 0.97), vec3(0.73, 0.13, 0.18), castle);\n"
"        } else if (uCountyId == 1) {\n"
"          float crown = (abs(cuv.y - 0.22) < 0.16 && abs(cuv.x) < 0.55) || (abs(cuv.x) + abs(cuv.y + 0.25) < 0.42) ? 1.0 : 0.0;\n"
"          crestCol = mix(vec3(0.08, 0.42, 0.18), vec3(0.96, 0.82, 0.20), crown);\n"
"        } else if (uCountyId == 2) {\n"
"          float sail = (cuv.y > -0.10 && cuv.x > -0.40 && (cuv.x + 0.40)*0.9 + (cuv.y + 0.10) < 0.72) ? 1.0 : 0.0;\n"
"          float hull = (cuv.y < -0.15 && cuv.y > -0.45 && abs(cuv.x) < 0.55) ? 1.0 : 0.0;\n"
"          crestCol = mix(vec3(0.44, 0.08, 0.16), vec3(0.96, 0.96, 0.98), max(sail, hull * 0.7));\n"
"        } else if (uCountyId == 3) {\n"
"          float band = abs(cuv.y) < 0.24 ? 1.0 : 0.0;\n"
"          crestCol = mix(vec3(0.10, 0.46, 0.20), vec3(0.84, 0.14, 0.18), band);\n"
"          if (cuv.y > 0.26 && abs(cuv.x) < 0.42) crestCol = vec3(0.94, 0.80, 0.20);\n"
"        }\n"
"        if (shDist > 0.76) crestCol = mix(uKitTrim, vec3(0.92, 0.80, 0.24), 0.5);\n"
"        tex.rgb = mix(tex.rgb, crestCol, 0.94);\n"
"      }\n"
"    }\n"
"    if (uGrassStain > 0.01 && fragLocalPos.y < 1.15) {\n"
"      float stainZone = smoothstep(1.15, 0.65, fragLocalPos.y);\n"
"      float patchN = 0.5 + 0.5*sin(fragLocalPos.x*29.0 + fragLocalPos.z*37.0)*cos(fragLocalPos.y*24.0);\n"
"      float stain = clamp(uGrassStain * stainZone * (0.45 + 0.65*patchN), 0.0, 0.62);\n"
"      tex.rgb = mix(tex.rgb, vec3(0.18, 0.26, 0.10), stain);\n"
"    }\n"
"    if (uWetness > 0.05) {\n"
"      tex.rgb *= (1.0 - 0.18*uWetness);\n"
"    }\n"
"  } else if (effRole == 2) {\n"
"    if (uGloveMode >= 1 && fragHandWeight > 0.50) {\n"
"      float gx = sin(fragLocalPos.x * 360.0 + fragLocalPos.z * 120.0);\n"
"      float gy = cos(fragLocalPos.y * 360.0 - fragLocalPos.x * 120.0);\n"
"      n = normalize(n + vec3(gx * 0.055, gy * 0.055, 0.0));\n"
"      float cuffMask = smoothstep(0.50, 0.68, fragHandWeight);\n"
"      vec3 gloveCol = (uGloveMode == 2) ? mix(vec3(0.88, 0.90, 0.93), uKitTrim, 0.25) : vec3(0.075, 0.082, 0.095);\n"
"      tex.rgb = mix(tex.rgb, gloveCol, cuffMask);\n"
"      kitRough = (uGloveMode == 2) ? 0.44 : 0.58;\n"
"      matAo = 0.84 + 0.16 * clamp(n.y * 0.5 + 0.5, 0.0, 1.0);\n"
"    } else {\n"
"      float px = sin(fragTexCoord.x*240.0 + fragLocalPos.x*160.0) * cos(fragTexCoord.y*240.0 + fragLocalPos.y*160.0);\n"
"      float py = cos(fragTexCoord.x*210.0 - fragLocalPos.z*160.0);\n"
"      float pAmp = uPbrTier >= 1 ? 0.045 : 0.022;\n"
"      n = normalize(n + vec3(px*pAmp, py*pAmp, 0.0));\n"
"      matAo = 0.92 + 0.08*clamp(n.y*0.5 + 0.5, 0.0, 1.0);\n"
"    }\n"
"  }\n"
"  vec3 l = -lightDir;\n"
"  float rawNdl = dot(n,l);\n"
"  float ndl = (effRole == 2) ? max((rawNdl + 0.26)/1.26, 0.0) : (uSpecWrap >= 1 ? max((rawNdl + 0.16)/1.16, 0.0) : max(rawNdl, 0.0));\n"
"  float sh = 1.0;\n"
"  if (useShadow >= 1) {\n"
"    vec4 lp = lightVP*vec4(fragPosition,1.0); vec3 sc = lp.xyz/lp.w*0.5 + 0.5;\n"
"    if (sc.x > 0.0 && sc.x < 1.0 && sc.y > 0.0 && sc.y < 1.0 && sc.z < 1.0) {\n"
"      float bias = 0.0006 + 0.0012*(1.0 - max(rawNdl, 0.0)); float s = 0.0;\n"
     /* 4x4 texels weighted by position: a soft edge about half a metre wide, no stair steps */
"      vec2 st = sc.xy/shadowTexel - 0.5; vec2 fr = fract(st); vec2 b0 = (floor(st) + 0.5)*shadowTexel;\n"
"      vec4 wx = vec4(1.0 - fr.x, 1.0, 1.0, fr.x), wy = vec4(1.0 - fr.y, 1.0, 1.0, fr.y);\n"
"      for (int x = 0; x < 4; x++) for (int y = 0; y < 4; y++)\n"
"        s += (sc.z - bias > texture(shadowMap, b0 + vec2(x - 1, y - 1)*shadowTexel).r) ? wx[x]*wy[y] : 0.0;\n"
"      sh = 1.0 - s/9.0;\n"
"    }\n"
"  }\n"
"  if (usePlayerShadow >= 1 && fragPosition.y < 4.5) {\n"
"    vec4 plp = playerLightVP*vec4(fragPosition,1.0); vec3 psc = plp.xyz/plp.w*0.5 + 0.5;\n"
"    if (psc.x > 0.01 && psc.x < 0.99 && psc.y > 0.01 && psc.y < 0.99 && psc.z < 1.0) {\n"
"      float pbias = 0.0011 + 0.0016*(1.0 - max(rawNdl, 0.0)); float ps = 0.0;\n"
"      float edgeFade = smoothstep(0.01, 0.07, min(min(psc.x, 1.0 - psc.x), min(psc.y, 1.0 - psc.y)));\n"
"      if (uPbrTier >= 1) {\n"
"        const vec2 poisson[12] = vec2[12](\n"
"          vec2(-0.326, -0.406), vec2(-0.840, -0.074), vec2(-0.696,  0.457),\n"
"          vec2(-0.203,  0.621), vec2( 0.962, -0.195), vec2( 0.473, -0.480),\n"
"          vec2( 0.519,  0.767), vec2( 0.185, -0.893), vec2( 0.507,  0.064),\n"
"          vec2( 0.896,  0.412), vec2(-0.322, -0.933), vec2(-0.792, -0.598)\n"
"        );\n"
"        for (int i = 0; i < 12; i++)\n"
"          ps += (psc.z - pbias > texture(playerShadowMap, psc.xy + poisson[i]*playerShadowTexel*1.65).r) ? 1.0 : 0.0;\n"
"        sh = min(sh, 1.0 - (ps/12.0)*0.76*edgeFade);\n"
"      } else {\n"
"        for (int x = -1; x <= 1; x++) for (int y = -1; y <= 1; y++)\n"
"          ps += (psc.z - pbias > texture(playerShadowMap, psc.xy + vec2(x,y)*playerShadowTexel).r) ? 1.0 : 0.0;\n"
"        sh = min(sh, 1.0 - (ps/9.0)*0.72*edgeFade);\n"
"      }\n"
"    }\n"
"  }\n"
"  vec3 amb = mix(groundColor, skyColor, n.y*0.5 + 0.5) * matAo;\n"
"  vec3 v = normalize(viewPos - fragPosition);\n"
"  vec3 h = normalize(l + v);\n"
"  vec3 sss = vec3(0.0);\n"
"  if (effRole == 2 && !(uGloveMode >= 1 && fragHandWeight > 0.50) && uPbrTier >= 1) {\n"
"    float sssWrap = pow(clamp(0.45 - rawNdl*0.45, 0.0, 1.0), 2.0);\n"
"    float fresSss = pow(1.0 - max(dot(n, v), 0.0), 3.0);\n"
"    sss = tex.rgb * vec3(0.95, 0.44, 0.32) * (0.16 * sssWrap + 0.06 * fresSss);\n"
"  }\n"
"  vec3 floodCol = vec3(0.0);\n"
"  if (uFloodlights >= 1) {\n"
"    const vec3 towers[4] = vec3[4](\n"
"      vec3(-108.0, 46.8, -84.0), vec3(108.0, 46.8, -84.0),\n"
"      vec3(-108.0, 46.8,  72.0), vec3(108.0, 46.8,  72.0)\n"
"    );\n"
"    vec3 rDir = reflect(-v, n);\n"
"    float puddle = isTurf ? smoothstep(0.25, 0.85, 0.5 + 0.5*sin(fragPosition.x*0.19)*cos(fragPosition.z*0.23)) : 0.0;\n"
"    float nightBoost = clamp(1.15 - dot(sunColor, vec3(0.333)), 0.0, 0.85);\n"
"    float pitchPool = smoothstep(105.0, 52.0, length(fragPosition.xz * vec2(0.75, 1.15)));\n"
"    for (int ti = 0; ti < 4; ti++) {\n"
"      vec3 toT = towers[ti] - fragPosition;\n"
"      float distT = max(length(toT), 8.0);\n"
"      vec3 tl = toT / distT;\n"
"      float atten = clamp(120.0 / (distT + 45.0), 0.12, 0.95);\n"
"      float tNdl = max(dot(n, tl), 0.0);\n"
"      float tRim = pow(1.0 - max(dot(n, v), 0.0), 3.0) * max(dot(tl, -v) + 0.35, 0.0);\n"
"      vec3 tTint = vec3(0.94, 0.97, 1.06) * atten;\n"
"      float fGain = effRole > 0 ? (0.24 + 0.22*nightBoost) : (isTurf ? (0.18 + 0.34*nightBoost)*(0.35 + 0.65*pitchPool) : 0.10);\n"
"      floodCol += tex.rgb * tTint * tNdl * fGain;\n"
"      floodCol += tTint * tRim * (effRole == 2 ? 0.14 : (effRole > 0 ? 0.28 : 0.08));\n"
"      if (isTurf && uWetness > 0.04) {\n"
"        float ssr = pow(max(dot(rDir, tl), 0.0), mix(18.0, 54.0, puddle)) * uWetness * (0.28 + 0.55*puddle);\n"
"        floodCol += tTint * ssr;\n"
"      }\n"
"    }\n"
"  } else if (isTurf && uWetness > 0.04) {\n"
"    vec3 rDir = reflect(-v, n);\n"
"    float skyRef = pow(max(rDir.y, 0.0), 2.0) * pow(1.0 - max(dot(n, v), 0.0), 4.0) * uWetness * 0.45;\n"
"    floodCol += skyColor * skyRef;\n"
"  }\n"
"  vec3 col;\n"
"  if (uPbrTier >= 1) {\n"
"    float ndv = max(dot(n, v), 0.001);\n"
"    float ndh = max(dot(n, h), 0.0);\n"
"    float hdv = max(dot(h, v), 0.0);\n"
"    float rough = 0.72;\n"
"    vec3 F0 = vec3(0.04);\n"
"    if (effRole == 6) { rough = kitRough; F0 = vec3(0.045); }\n"
"    else if (effRole == 1) { rough = kitRough; F0 = (uKitPart == 4) ? vec3(0.055) : vec3(0.032); }\n"
"    else if (effRole == 2) {\n"
"      if (uGloveMode >= 1 && fragHandWeight > 0.50) { rough = kitRough; F0 = vec3(0.045); }\n"
"      else { rough = mix(0.68, 0.44, uWetness); F0 = vec3(0.028); }\n"
"    } else if (effRole == 3) { rough = 0.62; F0 = vec3(0.030); }\n"
"    else if (stadRough > 0.0) { rough = stadRough; F0 = fragSurf > 2.5 ? vec3(0.07) : vec3(0.04); }\n"
"    else if (effRole == 4) { rough = 0.10; F0 = vec3(0.060); }\n"
"    else if (isTurf) { rough = mix(0.84, 0.28, uWetness); F0 = vec3(0.030); }\n"
"    if (effRole != 4) rough = mix(rough, max(0.14, rough * 0.55), uWetness * (isTurf ? 0.85 : 0.45));\n"
"    float nVar = length(fwidth(n));\n"
"    rough = clamp(sqrt(rough * rough + clamp(nVar * nVar * 0.35, 0.0, 0.35)), 0.08, 0.96);\n"
"    float D = dGGX(ndh, rough);\n"
"    float G = gSmithGGX(ndv, max(rawNdl, 0.0), rough);\n"
"    vec3 F = fSchlickRough(hdv, F0, rough);\n"
"    vec3 specSun = (D * G * F) / max(4.0 * ndv * max(rawNdl, 0.0), 0.05);\n"
"    if (effRole == 3) {\n"
"      vec3 tang = normalize(cross(n, vec3(0.0, 1.0, 0.0)) + vec3(0.001, 0.0, 0.0));\n"
"      float td = dot(tang, h);\n"
"      specSun += (tex.rgb * 0.45 + 0.02) * pow(sqrt(max(1.0 - td*td, 0.0)), 36.0);\n"
"    }\n"
"    vec3 kD = (vec3(1.0) - F) * (1.0 - (effRole == 4 ? 0.15 : 0.0));\n"
"    vec3 Fibl = envBRDFApprox(F0, rough, ndv);\n"
"    vec3 rDir = reflect(-v, n);\n"
"    vec3 iblEnv = sampleStadiumIBL(rDir, rough, skyColor, groundColor, uFloodlights);\n"
"    vec3 directDiff = kD * tex.rgb * sunColor * uHdrBoost * ndl * sh;\n"
"    vec3 directSpec = specSun * sunColor * uHdrBoost * max(rawNdl, 0.0) * sh;\n"
"    vec3 iblDiff = (vec3(1.0) - Fibl) * tex.rgb * amb;\n"
"    vec3 iblSpec = Fibl * iblEnv * matAo * (effRole == 3 ? 0.30 : effRole == 2 && uGloveMode == 0 ? 0.45 : 0.85);\n"
"    col = directDiff + directSpec + iblDiff + iblSpec + sss + floodCol;\n"
"  } else {\n"
"    float basePow = uSpecWrap >= 1 ? 42.0 : 24.0;\n"
"    if (effRole == 1 || effRole == 6) basePow = mix(92.0, 10.0, kitRough);\n"
"    else if (effRole == 2) basePow = 12.0;\n"
"    else if (effRole == 3) basePow = 44.0;\n"
"    else if (effRole == 4) basePow = 128.0;\n"
"    float specPow = (effRole == 2) ? mix(basePow, 22.0, uWetness) : mix(basePow, 96.0, uWetness * (effRole == 4 ? 0.0 : 1.0));\n"
"    float specStr = (uSpecWrap >= 1 ? 0.22 : 0.08) + (isTurf ? uWetness*0.42 : uWetness*0.18);\n"
"    if (effRole == 1 || effRole == 6) specStr = mix(0.32, 0.07, kitRough) + uWetness*0.24;\n"
"    else if (effRole == 2) specStr = 0.05 + uWetness*0.06;\n"
"    else if (effRole == 3) specStr = 0.36;\n"
"    else if (effRole == 4) specStr = 0.55;\n"
"    float spec = pow(max(dot(n, h), 0.0), specPow) * specStr * sh * max(rawNdl, 0.0);\n"
"    float fres = pow(1.0 - max(dot(n, v), 0.0), isTurf ? 4.0 : 3.0);\n"
"    float rim = fres * ((effRole == 2 ? 0.06 : (uSpecWrap >= 1 ? 0.18 : 0.11)) + (isTurf ? uWetness*0.26 : (effRole == 2 ? uWetness*0.04 : uWetness*0.10)));\n"
"    col = tex.rgb*(amb + sunColor*uHdrBoost*ndl*sh) + sunColor*uHdrBoost*spec + rim*skyColor*(isTurf ? mix(tex.rgb, vec3(0.85), uWetness*0.55) : tex.rgb) + sss + floodCol;\n"
"  }\n"
"  float d = length(viewPos - fragPosition);\n"
"  col = mix(col, hazeColor, clamp((d - 220.0)/1400.0, 0.0, 0.65));\n"
"  finalColor = vec4(col, tex.a);\n"
"}\n";

static const char *POST_VS =
"#version 330\n"
"in vec3 vertexPosition; in vec2 vertexTexCoord; in vec4 vertexColor;\n"
"uniform mat4 mvp;\n"
"out vec2 fragTexCoord; out vec4 fragColor;\n"
"void main(){\n"
"  fragTexCoord = vertexTexCoord; fragColor = vertexColor;\n"
"  gl_Position = mvp*vec4(vertexPosition,1.0);\n"
"}\n";

static const char *POST_FS =
"#version 330\n"
"in vec2 fragTexCoord; in vec4 fragColor;\n"
"uniform sampler2D texture0; uniform sampler2D uDepthTex;\n"
"uniform vec2 uTexel;\n"
"uniform int uFxaa; uniform int uAgx; uniform int uBloom; uniform float uSharpen; uniform float uReplayDof; uniform int uSsao;\n"
"out vec4 finalColor;\n"
"float luma(vec3 c){ return dot(c, vec3(0.299, 0.587, 0.114)); }\n"
"vec3 agxCurve(vec3 x){\n"
"  vec3 x2 = x*x; vec3 x4 = x2*x2;\n"
"  return 15.5*x4*x2 - 40.14*x4*x + 31.96*x4 - 6.868*x2*x + 0.4298*x2 + 0.1191*x - 0.00232;\n"
"}\n"
"vec3 agxToneMap(vec3 val){\n"
"  const mat3 mIn = mat3(\n"
"    0.84247906, 0.04232824, 0.04237565,\n"
"    0.07843360, 0.87846864, 0.07843360,\n"
"    0.07922375, 0.07916613, 0.87914297);\n"
"  const mat3 mOut = mat3(\n"
"    1.19687901, -0.05289685, -0.05297164,\n"
"   -0.09802088,  1.15190313, -0.09804345,\n"
"   -0.09902974, -0.09896118,  1.15107367);\n"
"  val = max(val, vec3(1e-5));\n"
"  val = mIn * val;\n"
"  val = clamp(log2(val), -12.47393, 4.026069);\n"
"  val = (val + 12.47393) / 16.5;\n"
"  val = agxCurve(val);\n"
"  return clamp(mOut * val, 0.0, 1.0);\n"
"}\n"
"float linearDepth(float d){\n"
"  float z = d*2.0 - 1.0;\n"
"  return (2.0*0.05*2500.0) / (2500.0 + 0.05 - z*(2500.0 - 0.05));\n"
"}\n"
"void main(){\n"
"  vec2 uv = fragTexCoord;\n"
"  vec3 c = texture(texture0, uv).rgb;\n"
"  vec3 n = texture(texture0, uv + vec2(0.0, -uTexel.y)).rgb;\n"
"  vec3 s = texture(texture0, uv + vec2(0.0,  uTexel.y)).rgb;\n"
"  vec3 w = texture(texture0, uv + vec2(-uTexel.x, 0.0)).rgb;\n"
"  vec3 e = texture(texture0, uv + vec2( uTexel.x, 0.0)).rgb;\n"
"  if (uFxaa >= 1) {\n"
"    float lc = luma(c), ln = luma(n), ls = luma(s), lw = luma(w), le = luma(e);\n"
"    float lmin = min(lc, min(min(ln, ls), min(lw, le)));\n"
"    float lmax = max(lc, max(max(ln, ls), max(lw, le)));\n"
"    float rng = lmax - lmin;\n"
"    if (rng > max(0.04, lmax*0.10)) {\n"
"      vec2 dir = vec2(-((ln + ls) - 2.0*lc), (lw + le) - 2.0*lc);\n"
"      float dl = max(length(dir), 1e-4);\n"
"      dir = clamp(dir/dl, vec2(-1.5), vec2(1.5))*uTexel;\n"
"      vec3 a = 0.5*(texture(texture0, uv - dir*0.5).rgb + texture(texture0, uv + dir*0.5).rgb);\n"
"      c = mix(c, a, clamp(rng*2.4, 0.0, 0.72));\n"
"    }\n"
"  }\n"
"  if (uSsao >= 1) {\n"
"    float d0 = texture(uDepthTex, uv).r;\n"
"    if (d0 < 0.9995) {\n"
"      float z0 = linearDepth(d0);\n"
"      const vec2 taps[8] = vec2[8](\n"
"        vec2(-0.707, -0.707), vec2(0.707, -0.707), vec2(-0.707, 0.707), vec2(0.707, 0.707),\n"
"        vec2(1.0, 0.0), vec2(-1.0, 0.0), vec2(0.0, 1.0), vec2(0.0, -1.0)\n"
"      );\n"
"      float occ = 0.0;\n"
"      float rad = clamp(42.0 / max(z0, 4.0), 1.5, 6.5);\n"
"      for (int i = 0; i < 8; i++) {\n"
"        float dz = linearDepth(texture(uDepthTex, clamp(uv + taps[i]*uTexel*rad, vec2(0.001), vec2(0.999))).r);\n"
"        float diff = z0 - dz;\n"
"        occ += smoothstep(0.03, 0.35, diff) * (1.0 - smoothstep(0.45, 1.55, diff));\n"
"      }\n"
"      float ao = clamp((occ / 8.0) * 0.32 * (1.0 - smoothstep(45.0, 125.0, z0)), 0.0, 0.28);\n"
"      c *= (1.0 - ao);\n"
"    }\n"
"  }\n"
"  if (uReplayDof > 0.05) {\n"
"    float edge = smoothstep(0.35, 0.95, length(uv*2.0 - 1.0)) * uReplayDof;\n"
"    vec3 blur = 0.25*(texture(texture0, uv + vec2(-2.2, -2.2)*uTexel).rgb + texture(texture0, uv + vec2(2.2, -2.2)*uTexel).rgb +\n"
"                      texture(texture0, uv + vec2(-2.2,  2.2)*uTexel).rgb + texture(texture0, uv + vec2(2.2,  2.2)*uTexel).rgb);\n"
"    c = mix(c, blur, edge*0.65);\n"
"  }\n"
"  if (uSharpen > 0.001) {\n"
"    vec3 avg4 = 0.25*(n + s + w + e);\n"
"    c = clamp(c + (c - avg4)*uSharpen, vec3(0.0), vec3(4.0));\n"
"  }\n"
"  if (uBloom >= 1) {\n"
"    vec3 bl = vec3(0.0);\n"
"    for (int i = 0; i < 4; i++) {\n"
"      float ang = float(i)*1.5707963 + 0.3927;\n"
"      vec2 off1 = vec2(cos(ang), sin(ang))*uTexel*2.5;\n"
"      vec2 off2 = vec2(cos(ang+0.785), sin(ang+0.785))*uTexel*5.5;\n"
"      vec3 b1 = texture(texture0, uv + off1).rgb;\n"
"      vec3 b2 = texture(texture0, uv + off2).rgb;\n"
"      bl += max(b1 - vec3(0.92), vec3(0.0))*0.65 + max(b2 - vec3(0.95), vec3(0.0))*0.45;\n"
"    }\n"
"    c += bl * 0.14;\n"
"  }\n"
"  if (uAgx >= 1) {\n"
"    vec3 lin = pow(max(c, vec3(0.0)), vec3(2.2)) * 1.18;\n"
"    vec3 mapped = agxToneMap(lin);\n"
"    float sat = uBloom >= 1 ? 1.07 : 1.04;\n"
"    float lm = luma(mapped);\n"
"    mapped = clamp(mix(vec3(lm), mapped, sat), 0.0, 1.0);\n"
"    vec2 vc = uv*2.0 - 1.0;\n"
"    mapped *= (1.0 - (0.05 + 0.09*uReplayDof)*dot(vc, vc));\n"
"    c = mapped;   /* the AgX curve is already display-encoded; encoding it again bleached the picture */\n"
"  }\n"
"  finalColor = vec4(clamp(c, 0.0, 1.0), 1.0);\n"
"}\n";

static const char *FLAT_VS =
"#version 330\n"
"in vec3 vertexPosition; uniform mat4 mvp;\n"
"void main(){ gl_Position = mvp*vec4(vertexPosition,1.0); }\n";
static const char *FLAT_FS =
"#version 330\n"
"uniform vec4 colDiffuse; out vec4 finalColor;\n"
"void main(){ finalColor = colDiffuse; }\n";

/* GPU-skinned characters. raylib 5.5 calls the bone uniform SHADER_LOC_BONE_MATRICES;
 * raylib 6 renamed it. The GLSL name is boneMatrices on both. */
#if RAYLIB_VERSION_MAJOR >= 6
#define GF_LOC_BONES SHADER_LOC_MATRIX_BONETRANSFORMS
#else
#define GF_LOC_BONES SHADER_LOC_BONE_MATRICES
#endif
/* Bone attributes must sit on the same locations raylib binds into the mesh VAO
 * (indices 7, weights 8). A differently named input is linked somewhere else, so the
 * shader skins every vertex with bone 0 and the body stays in the bind pose. */
#if RAYLIB_VERSION_MAJOR >= 6
#define SKIN_BONE_DECL "layout(location = 7) in vec4 vertexBoneIndices;\n"
#define SKIN_BONE_X "vertexBoneIndices.x"
#define SKIN_BONE_Y "vertexBoneIndices.y"
#define SKIN_BONE_Z "vertexBoneIndices.z"
#define SKIN_BONE_W "vertexBoneIndices.w"
#else
#define SKIN_BONE_DECL "layout(location = 7) in vec4 vertexBoneIds;\n"
#define SKIN_BONE_X "vertexBoneIds.x"
#define SKIN_BONE_Y "vertexBoneIds.y"
#define SKIN_BONE_Z "vertexBoneIds.z"
#define SKIN_BONE_W "vertexBoneIds.w"
#endif
#define SKIN_COMMON \
"#version 330\n" \
"layout(location = 0) in vec3 vertexPosition;\n" \
"layout(location = 1) in vec2 vertexTexCoord;\n" \
"layout(location = 2) in vec3 vertexNormal;\n" \
"layout(location = 3) in vec4 vertexColor;\n" \
SKIN_BONE_DECL \
"layout(location = 8) in vec4 vertexBoneWeights;\n" \
"#define MAX_BONE_NUM 64\n" \
"uniform mat4 boneMatrices[MAX_BONE_NUM];\n" \
"uniform mat4 mvp; uniform mat4 matModel; uniform mat4 matNormal;\n" \
"mat4 skinMat(){\n" \
"  return vertexBoneWeights.x*boneMatrices[int(" SKIN_BONE_X ")] + vertexBoneWeights.y*boneMatrices[int(" SKIN_BONE_Y ")]\n" \
"       + vertexBoneWeights.z*boneMatrices[int(" SKIN_BONE_Z ")] + vertexBoneWeights.w*boneMatrices[int(" SKIN_BONE_W ")];\n" \
"}\n"
static const char *SKIN_VS = SKIN_COMMON
"uniform float uTime; uniform float uClothFlutter; uniform int uKitPart;\n"
"out vec3 fragPosition; out vec2 fragTexCoord; out vec4 fragColor; out vec3 fragNormal; out float fragEmissive;\n"
"out vec3 fragLocalPos; out vec3 fragLocalNormal; out float fragHandWeight; out float fragSurf;\n"
"void main(){\n"
"  vec3 lp = vertexPosition;\n"
"  vec3 ln = normalize(vertexNormal);\n"
"  if (uKitPart == 1) {\n"
"    if (lp.y < 1.005) {\n"
"      float tuck = smoothstep(1.005, 0.90, lp.y);\n"
"      float xzLen = length(ln.xz);\n"
"      if (xzLen > 0.04) lp.xz -= (ln.xz / xzLen) * (0.0085 * tuck);\n"
"    }\n"
"    if (lp.y > 1.40 && lp.y < 1.49) {\n"
"      float collar = sin(clamp((lp.y - 1.40) / 0.09, 0.0, 1.0) * 3.14159);\n"
"      float xzLen = length(ln.xz);\n"
"      if (xzLen > 0.04) lp.xz += (ln.xz / xzLen) * (0.0042 * collar);\n"
"    }\n"
"    if (abs(lp.x) > 0.22 && lp.y > 1.24) {\n"
"      float cuff = smoothstep(0.28, 0.36, abs(lp.x)) * (1.0 - smoothstep(0.36, 0.42, abs(lp.x)));\n"
"      lp += ln * (0.0032 * cuff);\n"
"    }\n"
"    if (abs(lp.z) < 0.032 && lp.y > 0.98 && lp.y < 1.32 && abs(lp.x) > 0.11) {\n"
"      float seam = 1.0 - smoothstep(0.0, 0.025, abs(lp.z));\n"
"      lp -= ln * (0.0022 * seam);\n"
"    }\n"
"  } else if (uKitPart == 2) {\n"
"    if (lp.y > 0.88) {\n"
"      float band = smoothstep(0.88, 0.99, lp.y);\n"
"      float xzLen = length(ln.xz);\n"
"      if (xzLen > 0.04) lp.xz += (ln.xz / xzLen) * (0.0055 * band);\n"
"    } else if (lp.y < 0.79) {\n"
"      float hem = smoothstep(0.79, 0.76, lp.y);\n"
"      lp += ln * (0.0028 * hem);\n"
"    } else {\n"
"      float pleat = sin(lp.x * 38.0 + lp.z * 14.0);\n"
"      lp += ln * (0.0018 * pleat);\n"
"    }\n"
"  } else if (uKitPart == 3) {\n"
"    if (lp.y > 0.36) {\n"
"      float cuff = smoothstep(0.36, 0.41, lp.y);\n"
"      float xzLen = length(ln.xz);\n"
"      if (xzLen > 0.04) lp.xz += (ln.xz / xzLen) * (0.0045 * cuff);\n"
"    } else if (lp.y < 0.16) {\n"
"      float ankle = smoothstep(0.16, 0.08, lp.y);\n"
"      float xzLen = length(ln.xz);\n"
"      if (xzLen > 0.04) lp.xz -= (ln.xz / xzLen) * (0.0025 * ankle);\n"
"    }\n"
"  } else if (uKitPart == 4) {\n"
"    if (lp.y > 0.085) {\n"
"      float ankleCollar = smoothstep(0.085, 0.115, lp.y);\n"
"      lp += ln * (0.0038 * ankleCollar);\n"
"    } else if (lp.y < 0.025) {\n"
"      float welt = smoothstep(0.025, 0.004, lp.y);\n"
"      float xzLen = length(ln.xz);\n"
"      if (xzLen > 0.04) lp.xz += (ln.xz / xzLen) * (0.0042 * welt);\n"
"    }\n"
"  }\n"
"  if (uClothFlutter > 0.001 && uKitPart == 1) {\n"
"    float slv = smoothstep(0.18, 0.42, abs(lp.x)) * smoothstep(0.92, 1.38, lp.y);\n"
"    float hem = smoothstep(1.22, 1.04, lp.y) * smoothstep(0.99, 1.03, lp.y);\n"
"    float w = max(slv, hem);\n"
"    if (w > 0.01) {\n"
"      float wave = sin(uTime*10.5 + lp.y*16.0 + lp.x*11.0);\n"
"      lp += ln * (wave * 0.0042 * w * uClothFlutter);\n"
"    }\n"
"  }\n"
"  float hw = 0.0;\n"
"  if (int(" SKIN_BONE_X ") >= 20) hw += vertexBoneWeights.x;\n"
"  if (int(" SKIN_BONE_Y ") >= 20) hw += vertexBoneWeights.y;\n"
"  if (int(" SKIN_BONE_Z ") >= 20) hw += vertexBoneWeights.z;\n"
"  if (int(" SKIN_BONE_W ") >= 20) hw += vertexBoneWeights.w;\n"
"  fragHandWeight = hw;\n"
"  mat4 sk = skinMat();\n"
"  vec4 p = sk*vec4(lp,1.0);\n"
"  vec3 n = normalize(mat3(sk)*ln);\n"
"  fragLocalPos = vertexPosition;\n"
"  fragLocalNormal = ln;\n"
"  fragPosition = vec3(matModel*p); fragTexCoord = vertexTexCoord; fragColor = vertexColor;\n"
"  fragNormal = normalize(vec3(matNormal*vec4(n,0.0)));\n"
"  fragEmissive = 0.0; fragSurf = 0.0;\n"
"  gl_Position = mvp*p;\n"
"}\n";
static const char *FLAT_SKIN_VS = SKIN_COMMON
"void main(){ gl_Position = mvp*(skinMat()*vec4(vertexPosition,1.0)); }\n";

static Shader litShader, flatShader, skinShader, flatSkinShader, postShader;
static int gpuSkin;                 /* 1 = characters skinned in the vertex shader */
static int gpuSkinAvailable;
static int gfxQuality = 0;          /* legacy 0 Low, 1 Medium, 2 High (synced with renderTier) */
static const char *QUALITY_NAMES[3] = { "Low", "Medium", "High" };
typedef struct {
    int view, lightVP, shadowMap, useShadow, time, excite;
    int specWrap, hdrBoost, wetness, floodlights;
    int lightDir, sunColor, skyColor, groundColor, hazeColor;
    int playerLightVP, playerShadowMap, usePlayerShadow, playerShadowTexel;
    int materialRole, pbrTier, shirtNum, grassStain, kitPrimary, kitTrim, clothFlutter, kitPart, gloveMode;
    int normalMap, roughAoMap, hasNormalMap, hasRoughAoMap, countyId;
} LitLocs;
static LitLocs litLocs[2];
typedef struct { int texel, fxaa, agx, bloom, sharpen, replayDof, depthTex, ssao; } PostLocs;
static PostLocs postLocs;
static int haveLit;
static int havePost;
static Vector3 sunDir;                       /* direction the light travels */
static RenderTexture2D shadowRT, playerShadowRT, postRT;
static int postW, postH, postHdr, postActive, postDepthTexOk;
static int playerShadowRes;
static Matrix lightVP, playerLightVP;
#define SHADOW_RES 2048
#define SHADOW_SLOT 12
#define PLAYER_SHADOW_RES 4096
#define PLAYER_SHADOW_SLOT 13
#define PBR_NORMAL_SLOT 14
#define PBR_ROUGH_AO_SLOT 15
#define POST_DEPTH_SLOT 1

static void applyRenderTier(GaaRenderTier tier, int userLocked)
{
    renderTier = tier;
    govBaseCfg = gaa_render_config_for_tier(tier);   /* #828: base before ladder */
    renderCfg = govBaseCfg;
    if (fgov.step > FG_STEP_BASE)
        gaa_governor_config_for_step(&govBaseCfg, fgov.step, &renderCfg);
    gfxQuality = gaa_render_quality_for_tier(tier);
    if (userLocked) {
        tierUserLocked = 1; tierAutoMode = 0;
        /* #828: a manually chosen tier is a manual override - governor stands down. */
        fg_set_enabled(&fgov, 0);
    }
}

static void probeGpuTier(void)
{
    const char *r = (const char *)glGetString(GL_RENDERER);
    if (r && *r) snprintf(gpuRendererStr, sizeof gpuRendererStr, "%s", r);
    TraceLog(LOG_INFO, "GAME: GL_RENDERER = %s", gpuRendererStr);
    {
        const char *v = (const char *)glGetString(GL_VERSION);   /* #828 */
        if (v && *v) snprintf(gpuGlVersionStr, sizeof gpuGlVersionStr, "%s", v);
        TraceLog(LOG_INFO, "GAME: GL_VERSION = %s", gpuGlVersionStr);
    }
    if (!tierUserLocked) {
        int isLaptop = gaa_render_detect_laptop_gpu(gpuRendererStr);
        applyRenderTier(isLaptop ? GAA_RENDER_TIER_LAPTOP : GAA_RENDER_TIER_BROADCAST, 0);
        tierAutoMode = 1;
        TraceLog(LOG_INFO, "GAME: auto-selected graphics tier: %s", renderCfg.name);
    }
}

/* ---- mesh builder -------------------------------------------------------- */
typedef struct { float *v, *n, *t; unsigned char *c; int count, cap; } MB;

static void mbVert(MB *m, Vector3 p, Vector3 n, float u, float w, Color c)
{
    if (m->count == m->cap) {
        m->cap = m->cap ? m->cap * 2 : 4096;
        m->v = RL_REALLOC(m->v, m->cap * 3 * sizeof(float));
        m->n = RL_REALLOC(m->n, m->cap * 3 * sizeof(float));
        m->t = RL_REALLOC(m->t, m->cap * 2 * sizeof(float));
        m->c = RL_REALLOC(m->c, m->cap * 4);
    }
    int i = m->count++;
    m->v[i * 3] = p.x; m->v[i * 3 + 1] = p.y; m->v[i * 3 + 2] = p.z;
    m->n[i * 3] = n.x; m->n[i * 3 + 1] = n.y; m->n[i * 3 + 2] = n.z;
    m->t[i * 2] = u; m->t[i * 2 + 1] = w;
    m->c[i * 4] = c.r; m->c[i * 4 + 1] = c.g; m->c[i * 4 + 2] = c.b; m->c[i * 4 + 3] = c.a;
}

/* quad a-b-c-d (any winding); 'face' is the direction it should face */
static void mbQuad(MB *m, Vector3 a, Vector3 b, Vector3 c, Vector3 d, Vector3 face, Color col)
{
    Vector3 n = Vector3CrossProduct(Vector3Subtract(b, a), Vector3Subtract(c, a));
    if (Vector3DotProduct(n, face) < 0) { Vector3 t = b; b = d; d = t; n = Vector3Negate(n); }
    n = Vector3Normalize(n);
    mbVert(m, a, n, 0, 0, col); mbVert(m, b, n, 1, 0, col); mbVert(m, c, n, 1, 1, col);
    mbVert(m, a, n, 0, 0, col); mbVert(m, c, n, 1, 1, col); mbVert(m, d, n, 0, 1, col);
}

static Color shade(Color c, float k)
{
    return (Color){ (unsigned char)Clamp(c.r * k, 0, 255), (unsigned char)Clamp(c.g * k, 0, 255), (unsigned char)Clamp(c.b * k, 0, 255), c.a };
}

/* axis-aligned box (min corner lo, max corner hi) */
static void mbBox(MB *m, Vector3 lo, Vector3 hi, Color c)
{
    Vector3 p[8];
    for (int i = 0; i < 8; i++) p[i] = (Vector3){ i & 1 ? hi.x : lo.x, i & 2 ? hi.y : lo.y, i & 4 ? hi.z : lo.z };
    mbQuad(m, p[2], p[3], p[7], p[6], (Vector3){ 0, 1, 0 }, c);
    mbQuad(m, p[0], p[1], p[3], p[2], (Vector3){ 0, 0, -1 }, shade(c, 0.95f));
    mbQuad(m, p[4], p[5], p[7], p[6], (Vector3){ 0, 0, 1 }, shade(c, 0.95f));
    mbQuad(m, p[0], p[4], p[6], p[2], (Vector3){ -1, 0, 0 }, shade(c, 0.9f));
    mbQuad(m, p[1], p[5], p[7], p[3], (Vector3){ 1, 0, 0 }, shade(c, 0.9f));
}

static Model mbModel(MB *m)
{
    Mesh mesh = { 0 };
    mesh.vertexCount = m->count; mesh.triangleCount = m->count / 3;
    mesh.vertices = m->v; mesh.normals = m->n; mesh.texcoords = m->t; mesh.colors = m->c;
    UploadMesh(&mesh, false);
    Model mo = LoadModelFromMesh(mesh);
    if (haveLit) mo.materials[0].shader = litShader;
    memset(m, 0, sizeof *m);
    return mo;
}

/* ---- deterministic hash noise ---------------------------------------------- */
static unsigned int hsh(unsigned int x) { x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16; return x; }
static float rnd01(unsigned int a, unsigned int b) { return (float)(hsh(a * 73856093U ^ hsh(b + 0x9e3779b9U)) & 0xFFFFFF) / 16777215.0f; }

/* ---- stands ------------------------------------------------------------------ */
typedef struct { int rows; float depth, rise, start, y0; } Tier;
typedef struct { Vector3 p, out; } PathPt;

/* seat colour schemes */
enum { SEATS_CROKE, SEATS_COUNTY, SEATS_TERRACE, SEATS_HILL };

/* ---- crowd: one painted strip of people per row, all in one mesh ---------------------------------------------
 * From a TV camera a person is a few pixels, so rows of painted heads and shoulders read as a full house where separate
 * box figures read as scattered dots.  The painter is shared (painted_crowd.h). */
static MB crowdMB;
static Model crowdModel;
static Texture2D crowdTex;

/* One row of one straight piece of stand: a0-b0 is the front of the tread. */
static void crowdStrip(Vector3 a, Vector3 b, Vector3 fwd, float bottom, float height, int band, float u0, float u1)
{
    Color tag = { 255, 255, 255, 254 };
    Vector3 n = Vector3Normalize((Vector3){ fwd.x, 1.0f, fwd.z });          /* lit from above as much as from the front */
    Vector3 q[4] = { a, b, b, a };
    float v0 = (float)band / CROWD_BANDS, v1 = (float)(band + 1) / CROWD_BANDS;
    float uv[4][2] = { { u0, v1 }, { u1, v1 }, { u1, v0 }, { u0, v0 } };
    static const int order[2][6] = { { 0, 1, 2, 0, 2, 3 }, { 0, 2, 1, 0, 3, 2 } };
    Vector3 along = Vector3Subtract(b, a);
    int flip = along.x * fwd.z - along.z * fwd.x > 0.0f ? 0 : 1;            /* wind it towards the pitch */
    q[0].y += bottom; q[1].y += bottom; q[2].y += bottom + height; q[3].y += bottom + height;
    for (int k = 0; k < 6; k++) { int o = order[flip][k]; mbVert(&crowdMB, q[o], n, uv[o][0], uv[o][1], tag); }
}

static Color seatColor(int scheme, int row, int seg, int tier)
{
    switch (scheme) {
    case SEATS_CROKE: return tier == 1 ? (Color){ 24, 52, 128, 251 } : (Color){ 30, 66, 150, 251 };
    case SEATS_COUNTY: return ((seg / 6) + (row / 7)) % 2 ? (Color){ 232, 196, 30, 251 } : (Color){ 28, 70, 165, 251 };
    default: return (Color){ 150, 148, 140, 252 };
    }
}

/* Build tiers of rows along a sampled path (front edge, outward normals).
 * Every row is a tread + riser per path segment; spectators are small
 * two-tone figures. 'aisleEvery' segments a grey stair aisle is left. */
static void buildStand(MB *m, const PathPt *path, int np, const Tier *tiers, int nt, int scheme,
                       float fill, int standing, int aisleEvery, unsigned int seed)
{
    Color concrete = { 150, 148, 140, 252 };
    for (int ti = 0; ti < nt; ti++) {
        const Tier *T = &tiers[ti];
        /* tier front wall */
        for (int i = 0; i + 1 < np; i++) {
            Vector3 a = Vector3Add(path[i].p, Vector3Scale(path[i].out, T->start));
            Vector3 b = Vector3Add(path[i + 1].p, Vector3Scale(path[i + 1].out, T->start));
            float yb = ti == 0 ? 0.0f : T->y0 - 2.6f;
            Vector3 face = Vector3Negate(path[i].out);
            mbQuad(m, (Vector3){ a.x, yb, a.z }, (Vector3){ b.x, yb, b.z }, (Vector3){ b.x, T->y0, b.z }, (Vector3){ a.x, T->y0, a.z }, face,
                   ti == 0 ? (Color){ 40, 90, 60, 255 } : (Color){ 210, 210, 205, 252 });
            if (ti > 0) {   /* soffit under the tier front */
                Vector3 a2 = Vector3Add(a, Vector3Scale(path[i].out, 6.0f)), b2 = Vector3Add(b, Vector3Scale(path[i + 1].out, 6.0f));
                mbQuad(m, (Vector3){ a.x, yb, a.z }, (Vector3){ b.x, yb, b.z }, (Vector3){ b2.x, yb, b2.z }, (Vector3){ a2.x, yb, a2.z }, (Vector3){ 0, -1, 0 }, (Color){ 120, 120, 125, 252 });
            }
        }
        for (int r = 0; r < T->rows; r++) {
            float d0 = T->start + r * T->depth, d1 = d0 + T->depth;
            float y = T->y0 + (r + 1) * T->rise, yPrev = T->y0 + r * T->rise;
            for (int i = 0; i + 1 < np; i++) {
                Vector3 o0 = path[i].out, o1 = path[i + 1].out;
                Vector3 a0 = Vector3Add(path[i].p, Vector3Scale(o0, d0)), b0 = Vector3Add(path[i + 1].p, Vector3Scale(o1, d0));
                Vector3 a1 = Vector3Add(path[i].p, Vector3Scale(o0, d1)), b1 = Vector3Add(path[i + 1].p, Vector3Scale(o1, d1));
                int aisle = aisleEvery > 0 && (i % aisleEvery) == 0;
                Color sc = aisle ? concrete : seatColor(scheme, r, i, ti);
                if (standing && !aisle) sc = (r % 2) ? (Color){ 140, 138, 132, 252 } : (Color){ 156, 154, 148, 252 };
                a0.y = b0.y = a1.y = b1.y = y;
                mbQuad(m, a0, b0, b1, a1, (Vector3){ 0, 1, 0 }, sc);
                Vector3 ra = { a0.x, yPrev, a0.z }, rb = { b0.x, yPrev, b0.z };
                mbQuad(m, ra, rb, b0, a0, Vector3Negate(o0), shade(sc, 0.7f));
                /* crush barriers on terraces */
                if (standing && r % 6 == 5 && !aisle) {
                    Vector3 c0 = Vector3Add(a0, Vector3Scale(o0, T->depth * 0.3f)), c1 = Vector3Add(b0, Vector3Scale(o1, T->depth * 0.3f));
                    mbQuad(m, (Vector3){ c0.x, y + 0.95f, c0.z }, (Vector3){ c1.x, y + 0.95f, c1.z }, (Vector3){ c1.x, y + 1.05f, c1.z }, (Vector3){ c0.x, y + 1.05f, c0.z },
                           Vector3Negate(o0), (Color){ 60, 80, 110, 255 });
                }
                if (aisle) continue;
                {   /* people: supporters sit in blocks, one block between two aisles */
                    int block = aisleEvery > 0 ? i / aisleEvery : i / 12;
                    unsigned int id = seed * 100003U + (unsigned)ti * 4099U + (unsigned)block * 31U;
                    float lean = rnd01(id, 3), len = Vector3Distance(a0, b0) / (CROWD_SEAT_W * CROWD_SEATS);
                    int mixed = rnd01(id + (unsigned)r * 977U, 5) > 0.35f + 0.65f * fill;
                    int band = mixed ? 6 + (r & 1) : (lean < 0.5f ? 0 : 3) + (int)(rnd01(id + (unsigned)r * 53U, 7) * 2.99f);
                    float u = rnd01(id + (unsigned)r * 311U, 9) + (float)i * len;
                    crowdStrip(Vector3Add(a0, Vector3Scale(o0, T->depth * 0.45f)), Vector3Add(b0, Vector3Scale(o1, T->depth * 0.45f)),
                               Vector3Negate(Vector3Normalize(Vector3Add(o0, o1))), standing ? 0.50f : 0.0f, 1.25f, band, u, u + len);
                }
            }
        }
        /* end walls of the tier (profile closed off) */
        for (int e = 0; e < 2; e++) {
            const PathPt *pp = &path[e ? np - 1 : 0];
            Vector3 along = e ? Vector3Subtract(path[np - 1].p, path[np - 2].p) : Vector3Subtract(path[0].p, path[1].p);
            along = Vector3Normalize(along);
            for (int r = 0; r < T->rows; r++) {
                float d0 = T->start + r * T->depth, d1 = d0 + T->depth, y = T->y0 + (r + 1) * T->rise;
                Vector3 a = Vector3Add(pp->p, Vector3Scale(pp->out, d0)), b = Vector3Add(pp->p, Vector3Scale(pp->out, d1));
                float yb = ti == 0 ? 0.0f : T->y0 - 2.6f;
                mbQuad(m, (Vector3){ a.x, yb, a.z }, (Vector3){ b.x, yb, b.z }, (Vector3){ b.x, y, b.z }, (Vector3){ a.x, y, a.z }, along, (Color){ 175, 172, 165, 252 });
            }
        }
    }
}

/* glazed corporate-box band between tiers + back facade + cantilever roof */
static void buildBand(MB *m, const PathPt *path, int np, float d, float y0, float y1, Color c)
{
    for (int i = 0; i + 1 < np; i++) {
        Vector3 a = Vector3Add(path[i].p, Vector3Scale(path[i].out, d)), b = Vector3Add(path[i + 1].p, Vector3Scale(path[i + 1].out, d));
        Color cc = (i % 3 == 0) ? shade(c, 0.75f) : c;
        mbQuad(m, (Vector3){ a.x, y0, a.z }, (Vector3){ b.x, y0, b.z }, (Vector3){ b.x, y1, b.z }, (Vector3){ a.x, y1, a.z }, Vector3Negate(path[i].out), cc);
    }
}

static void buildRoof(MB *m, const PathPt *path, int np, float dFront, float dBack, float yFront, float yBack,
                      int columns, float colD, int translucentEdge)
{
    Color top = { 175, 178, 182, 250 }, under = { 92, 96, 104, 255 }, fascia = { 225, 228, 230, 255 };
    for (int i = 0; i + 1 < np; i++) {
        Vector3 o0 = path[i].out, o1 = path[i + 1].out;
        Vector3 f0 = Vector3Add(path[i].p, Vector3Scale(o0, dFront)), f1 = Vector3Add(path[i + 1].p, Vector3Scale(o1, dFront));
        Vector3 k0 = Vector3Add(path[i].p, Vector3Scale(o0, dBack)), k1 = Vector3Add(path[i + 1].p, Vector3Scale(o1, dBack));
        f0.y = f1.y = yFront; k0.y = k1.y = yBack;
        mbQuad(m, f0, f1, k1, k0, (Vector3){ 0, 1, 0 }, top);
        Vector3 f0u = { f0.x, yFront - 1.2f, f0.z }, f1u = { f1.x, yFront - 1.2f, f1.z };
        Vector3 k0u = { k0.x, yBack - 1.2f, k0.z }, k1u = { k1.x, yBack - 1.2f, k1.z };
        mbQuad(m, f0u, f1u, k1u, k0u, (Vector3){ 0, -1, 0 }, under);
        mbQuad(m, f0u, f1u, f1, f0, Vector3Negate(o0), fascia);
        /* back facade down to the ground */
        mbQuad(m, (Vector3){ k0.x, 0, k0.z }, (Vector3){ k1.x, 0, k1.z }, k1, k0, o0, (i % 2) ? (Color){ 160, 162, 168, 252 } : (Color){ 150, 152, 158, 252 });
        if (translucentEdge) {
            Vector3 e0 = Vector3Add(f0, Vector3Scale(o0, -5.0f)), e1 = Vector3Add(f1, Vector3Scale(o1, -5.0f));
            e0.y = e1.y = yFront - 0.4f;
            mbQuad(m, e0, e1, f1, f0, (Vector3){ 0, 1, 0 }, (Color){ 205, 215, 225, 150 });
            mbQuad(m, e0, e1, f1, f0, (Vector3){ 0, -1, 0 }, (Color){ 170, 180, 190, 150 });
        }
        if (columns && i % columns == 0) {
            Vector3 c = Vector3Add(path[i].p, Vector3Scale(o0, colD));
            mbBox(m, (Vector3){ c.x - 0.15f, 0, c.z - 0.15f }, (Vector3){ c.x + 0.15f, yFront + (yBack - yFront) * ((colD - dFront) / (dBack - dFront)) - 1.0f, c.z + 0.15f }, (Color){ 40, 70, 55, 255 });
        }
    }
}

/* straight path from a to b, outward normal 'out', segment length 'step' */
static int pathLine(PathPt *pp, int max, Vector3 a, Vector3 b, Vector3 out, float step)
{
    int n = (int)ceilf(Vector3Distance(a, b) / step);
    if (n + 1 > max) n = max - 1;
    for (int i = 0; i <= n; i++) { pp[i].p = Vector3Lerp(a, b, (float)i / n); pp[i].out = out; }
    return n + 1;
}

/* arc around centre c, radius r, angles in radians (angle 0 = +x, pi/2 = +z) */
static int pathArc(PathPt *pp, int max, Vector3 c, float r, float a0, float a1, float stepDeg)
{
    int n = (int)ceilf(fabsf(a1 - a0) * RAD2DEG / stepDeg);
    if (n + 1 > max) n = max - 1;
    for (int i = 0; i <= n; i++) {
        float a = a0 + (a1 - a0) * i / n;
        pp[i].out = (Vector3){ cosf(a), 0, sinf(a) };
        pp[i].p = Vector3Add(c, Vector3Scale(pp[i].out, r));
    }
    return n + 1;
}

/* ---- stadium state ------------------------------------------------------- */
#define MAX_STATIC 24
static Model staticModels[MAX_STATIC];
static int staticCount;
static Model pitchModel, apronModel, groundModel, skyModel, ballModel;
static Texture2D pitchTex, apronTex, skyTex;
static Texture2D kitNormalTex, kitRoughAoTex, turfNormalTex, ballNormalTex, ballRoughAoTex;
static int haveKitNormal, haveKitRoughAo, haveTurfNormal, haveBallNormal, haveBallRoughAo;
static int haveStadium;
static __attribute__((unused)) Model postModel;
static float crowdExcite = 0.15f;

static long staticVerts;
static void addStatic(MB *m) { if (m->count && staticCount < MAX_STATIC) { staticVerts += m->count; staticModels[staticCount++] = mbModel(m); } }

#define PITCH_TEX_W 3072
#define PITCH_TEX_H 1946
#define PITCH_TEX_MARGIN 5.0f
#define PITCH_PX ((float)PITCH_TEX_W / (GAME_PITCH_LENGTH + 2 * PITCH_TEX_MARGIN))

/* anti-aliased line painter in game coordinates (x 0..140, z 0..85) */
static void paintSeg(Color *px, float x0, float z0, float x1, float z1, float width)
{
    float s = PITCH_PX;
    float ax = (x0 + PITCH_TEX_MARGIN) * s, ay = (z0 + PITCH_TEX_MARGIN) * s;
    float bx = (x1 + PITCH_TEX_MARGIN) * s, by = (z1 + PITCH_TEX_MARGIN) * s;
    float hw = width * 0.5f * s;
    int minx = (int)fmaxf(0, fminf(ax, bx) - hw - 2), maxx = (int)fminf(PITCH_TEX_W - 1, fmaxf(ax, bx) + hw + 2);
    int miny = (int)fmaxf(0, fminf(ay, by) - hw - 2), maxy = (int)fminf(PITCH_TEX_H - 1, fmaxf(ay, by) + hw + 2);
    float dx = bx - ax, dy = by - ay, L2 = dx * dx + dy * dy;
    for (int y = miny; y <= maxy; y++)
        for (int x = minx; x <= maxx; x++) {
            float t = L2 > 0 ? Clamp(((x + 0.5f - ax) * dx + (y + 0.5f - ay) * dy) / L2, 0, 1) : 0;
            float ex = ax + t * dx - (x + 0.5f), ey = ay + t * dy - (y + 0.5f);
            float cov = Clamp(hw + 0.5f - sqrtf(ex * ex + ey * ey), 0, 1);
            if (cov <= 0) continue;
            Color *p = &px[y * PITCH_TEX_W + x];
            p->r = (unsigned char)Lerp(p->r, 236, cov); p->g = (unsigned char)Lerp(p->g, 238, cov); p->b = (unsigned char)Lerp(p->b, 230, cov);
        }
}

static void paintArc(Color *px, float cx, float cz, float r, float a0, float a1, float width)
{
    int n = (int)(fabsf(a1 - a0) * r / 0.4f) + 2;
    for (int i = 0; i < n; i++) {
        float t0 = a0 + (a1 - a0) * i / n, t1 = a0 + (a1 - a0) * (i + 1) / n;
        paintSeg(px, cx + r * cosf(t0), cz + r * sinf(t0), cx + r * cosf(t1), cz + r * sinf(t1), width);
    }
}

/* Striped grass with every GAA marking baked in (Rule Book 2026, football;
 * the 65 m lines are hurling lines, shown as on shared county pitches). */
static Texture2D makePitchTexture(void)
{
    Color *px = RL_MALLOC(sizeof(Color) * PITCH_TEX_W * PITCH_TEX_H);
    float s = PITCH_PX;
    for (int y = 0; y < PITCH_TEX_H; y++)
        for (int x = 0; x < PITCH_TEX_W; x++) {
            float gx = x / s - PITCH_TEX_MARGIN, gz = y / s - PITCH_TEX_MARGIN;
            int band = (int)floorf((gx + 70.0f) / 7.0f);           /* mown bands across the pitch */
            int cross = (int)floorf((gz + 85.0f) / 10.625f);
            float k = (band % 2 ? 1.0f : 0.86f) * (cross % 2 ? 1.0f : 0.965f);
            float n = 0.92f + 0.16f * rnd01((unsigned)x, (unsigned)y) * 0.6f + 0.05f * rnd01((unsigned)(x / 7), (unsigned)(y / 7));
            float wear = 1.0f;
            {   /* goalmouth wear */
                float ex = fminf(gx, 140 - gx), ez = gz - 42.5f;
                float d2 = ex * ex * 0.5f + ez * ez * 0.15f;
                if (ex > -1 && d2 < 30.0f) wear = 0.86f + 0.14f * d2 / 30.0f;
            }
            float r = 84 * k * n, g = 122 * k * n * wear, b = 52 * k * n;
            if (wear < 1.0f) { r += (1 - wear) * 120; b += (1 - wear) * 60; }
            px[y * PITCH_TEX_W + x] = (Color){ (unsigned char)Clamp(r, 0, 255), (unsigned char)Clamp(g, 0, 255), (unsigned char)Clamp(b, 0, 255), 255 };
        }
    const float LW = 0.10f, L = GAME_PITCH_LENGTH, Wd = GAME_PITCH_WIDTH, cz = Wd * 0.5f;
    /* boundary */
    paintSeg(px, 0, 0, L, 0, LW); paintSeg(px, 0, Wd, L, Wd, LW);
    paintSeg(px, 0, 0, 0, Wd, LW); paintSeg(px, L, 0, L, Wd, LW);
    /* 13, 20, 45 (football) and 65 (hurling) lines from each end */
    float lines[] = { 13, 20, 45, 65 };
    for (int e = 0; e < 2; e++)
        for (int i = 0; i < 4; i++) { float x = e ? L - lines[i] : lines[i]; paintSeg(px, x, 0, x, Wd, LW); }
    /* halfway: 10 m centre line plus 5 m dashes at 5 m intervals */
    paintSeg(px, L * 0.5f, cz - 5, L * 0.5f, cz + 5, LW);
    for (float z = 0; z < cz - 5; z += 10) { paintSeg(px, L * 0.5f, z, L * 0.5f, z + 5, LW); paintSeg(px, L * 0.5f, Wd - z - 5, L * 0.5f, Wd - z, LW); }
    for (int e = 0; e < 2; e++) {
        float gx = e ? L : 0, sg = e ? -1.0f : 1.0f;
        /* small rectangle 14 m x 4.5 m, large rectangle 19 m x 13 m */
        paintSeg(px, gx, cz - 7, gx + sg * 4.5f, cz - 7, LW); paintSeg(px, gx, cz + 7, gx + sg * 4.5f, cz + 7, LW);
        paintSeg(px, gx + sg * 4.5f, cz - 7, gx + sg * 4.5f, cz + 7, LW);
        paintSeg(px, gx, cz - GAME_LARGE_RECT_HALF, gx + sg * 13, cz - GAME_LARGE_RECT_HALF, LW);
        paintSeg(px, gx, cz + GAME_LARGE_RECT_HALF, gx + sg * 13, cz + GAME_LARGE_RECT_HALF, LW);
        /* penalty mark at 11 m */
        paintSeg(px, gx + sg * GAME_PENALTY_SPOT - 0.15f, cz, gx + sg * GAME_PENALTY_SPOT + 0.15f, cz, 0.3f);
        /* 20 m D: 13 m semicircle off the 20 m line */
        if (e == 0) paintArc(px, 20, cz, 13, -PI / 2, PI / 2, LW);
        else paintArc(px, L - 20, cz, 13, PI / 2, 3 * PI / 2, LW);
        /* 40 m two-point arc from the centre of the goal to the end line */
        if (e == 0) paintArc(px, 0, cz, GAME_SCORING_ARC, -PI / 2, PI / 2, LW);
        else paintArc(px, L, cz, GAME_SCORING_ARC, PI / 2, 3 * PI / 2, LW);
    }
    Image img = { px, PITCH_TEX_W, PITCH_TEX_H, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 };
    Texture2D t = LoadTextureFromImage(img);
    GenTextureMipmaps(&t);
    SetTextureFilter(t, TEXTURE_FILTER_ANISOTROPIC_8X);
    SetTextureWrap(t, TEXTURE_WRAP_CLAMP);
    UnloadImage(img);
    return t;
}

static Texture2D makeNoiseGrass(int w, int h, Color base, float stripe)
{
    Color *px = RL_MALLOC(sizeof(Color) * w * h);
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        float n = 0.9f + 0.2f * rnd01((unsigned)x + 7, (unsigned)y + 3);
        float k = ((x / (w / 4)) % 2) ? 1.0f : stripe;
        px[y * w + x] = (Color){ (unsigned char)Clamp(base.r * n * k, 0, 255), (unsigned char)Clamp(base.g * n * k, 0, 255), (unsigned char)Clamp(base.b * n * k, 0, 255), 255 };
    }
    Image img = { px, w, h, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 };
    Texture2D t = LoadTextureFromImage(img);
    GenTextureMipmaps(&t); SetTextureFilter(t, TEXTURE_FILTER_TRILINEAR); SetTextureWrap(t, TEXTURE_WRAP_REPEAT);
    UnloadImage(img);
    return t;
}

/* sky dome texture: blue gradient with soft fair-weather cumulus */
static Texture2D makeSkyTexture(void)
{
    int w = 1024, h = 512;
    Image noise = GenImagePerlinNoise(w, h, 0, 0, 6.0f);
    Color *np = LoadImageColors(noise);
    Color *px = RL_MALLOC(sizeof(Color) * w * h);
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        float v = (float)y / (h - 1);                  /* 0 = top pole, 0.5 = horizon */
        float up = Clamp(1.0f - v * 2.0f, 0.0f, 1.0f); /* 1 at zenith, 0 at horizon */
        Vector3 zen = { 58, 112, 196 }, hor = { 186, 210, 232 };
        float t = powf(up, 0.55f);
        Vector3 c = Vector3Lerp(hor, zen, t);
        float cl = Clamp((np[y * w + x].r / 255.0f - 0.52f) * 3.2f, 0, 1) * Clamp(up * 4.0f, 0, 1) * Clamp((1 - up) * 3.0f, 0, 1);
        c = Vector3Lerp(c, (Vector3){ 246, 246, 248 }, cl * 0.85f);
        if (v > 0.5f) c = (Vector3){ 150, 160, 150 };
        px[y * w + x] = (Color){ (unsigned char)c.x, (unsigned char)c.y, (unsigned char)c.z, 255 };
    }
    UnloadImageColors(np); UnloadImage(noise);
    Image img = { px, w, h, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 };
    Texture2D t = LoadTextureFromImage(img);
    SetTextureFilter(t, TEXTURE_FILTER_BILINEAR);
    UnloadImage(img);
    return t;
}

static Model planeModel(float w, float d, float y, float uvRepeat, Texture2D tex)
{
    Mesh m = GenMeshPlane(w, d, 1, 1);
    for (int i = 0; i < m.vertexCount; i++) { m.vertices[i * 3 + 1] = y; m.texcoords[i * 2] *= uvRepeat; m.texcoords[i * 2 + 1] *= uvRepeat; }
    UpdateMeshBuffer(m, 0, m.vertices, m.vertexCount * 3 * sizeof(float), 0);
    UpdateMeshBuffer(m, 1, m.texcoords, m.vertexCount * 2 * sizeof(float), 0);
    Model mo = LoadModelFromMesh(m);
    mo.materials[0].maps[MATERIAL_MAP_DIFFUSE].texture = tex;
    if (haveLit) mo.materials[0].shader = litShader;
    return mo;
}

static void buildPosts(MB *m)
{
    for (int e = 0; e < 2; e++) {
        float x = e ? HL : -HL, hw = GAME_GOAL_WIDTH * 0.5f;
        Color white = { 245, 245, 245, 255 };
        for (int k = -1; k <= 1; k += 2) {
            mbBox(m, (Vector3){ x - 0.06f, 0, k * hw - 0.06f }, (Vector3){ x + 0.06f, 7.5f, k * hw + 0.06f }, white);
            mbBox(m, (Vector3){ x - 0.2f, 0, k * hw - 0.2f }, (Vector3){ x + 0.2f, 1.6f, k * hw + 0.2f }, e ? (Color){ 200, 20, 40, 255 } : (Color){ 40, 70, 200, 255 });   /* base padding */
        }
        mbBox(m, (Vector3){ x - 0.06f, GAME_CROSSBAR_HEIGHT - 0.06f, -hw }, (Vector3){ x + 0.06f, GAME_CROSSBAR_HEIGHT + 0.06f, hw }, white);
        /* net support stanchions behind the goal */
        float s = e ? 1.0f : -1.0f;
        for (int k = -1; k <= 1; k += 2)
            mbBox(m, (Vector3){ x + s * 2.0f - 0.03f, 0, k * hw - 0.03f }, (Vector3){ x + s * 2.0f + 0.03f, 1.0f, k * hw + 0.03f }, (Color){ 180, 180, 180, 255 });
    }
    /* sideline flags at 13, 20, 45, 65 and halfway, and the corners */
    float fx[] = { 0, 13, 20, 45, 65, 70, 75, 95, 120, 127, 140 };
    for (int i = 0; i < 11; i++)
        for (int k = 0; k < 2; k++) {
            float x = fx[i] - HL, z = k ? HW + 1.2f : -HW - 1.2f;
            Color fc = (i == 0 || i == 10) ? (Color){ 250, 140, 20, 255 } : (i == 5) ? (Color){ 250, 250, 250, 255 } : (Color){ 240, 220, 40, 255 };
            mbBox(m, (Vector3){ x - 0.02f, 0, z - 0.02f }, (Vector3){ x + 0.02f, 1.5f, z + 0.02f }, (Color){ 230, 230, 230, 255 });
            mbBox(m, (Vector3){ x, 1.15f, z - 0.01f }, (Vector3){ x + 0.4f, 1.48f, z + 0.01f }, fc);
        }
    /* four corner broadcast floodlight pylons + luminaire banks (alpha 253 = emissive tag) */
    {
        static const float px[4] = { -HL - 38.0f, HL + 38.0f, -HL - 38.0f, HL + 38.0f };
        static const float pz[4] = { -HW - 42.0f, -HW - 42.0f, HW + 30.0f, HW + 30.0f };
        for (int p = 0; p < 4; p++) {
            float x = px[p], z = pz[p], sx = x < 0 ? 1.0f : -1.0f, sz = z < 0 ? 1.0f : -1.0f;
            mbBox(m, (Vector3){ x - 0.85f, 0.0f, z - 0.85f }, (Vector3){ x + 0.85f, 44.0f, z + 0.85f }, (Color){ 72, 78, 86, 255 });
            mbBox(m, (Vector3){ x - 1.2f, 44.0f, z - 1.2f }, (Vector3){ x + 1.2f, 45.6f, z + 1.2f }, (Color){ 58, 62, 70, 255 });
            Vector3 c = { x + sx * 1.1f, 46.8f, z + sz * 1.1f };
            mbBox(m, (Vector3){ c.x - 4.2f, c.y - 2.0f, c.z - 2.2f }, (Vector3){ c.x + 4.2f, c.y + 2.0f, c.z + 2.2f }, (Color){ 48, 52, 58, 255 });
            mbBox(m, (Vector3){ c.x - 3.6f, c.y - 1.5f, c.z - 1.6f }, (Vector3){ c.x + 3.6f, c.y + 1.5f, c.z + 1.6f }, (Color){ 246, 248, 255, 253 });
        }
    }
}

/* Boards carry invented names only: no real sponsor. */
#define BOARDS 6
static MB boardMB;
static Model boardModel;
static Texture2D boardTex;

static Image paintBoards(void)
{
    enum { BW = 640, BH = 96 };
    static const struct { const char *text; Color back, ink; } B[BOARDS] = {
        { "KESTREL & VANE", { 20, 52, 120, 255 }, { 245, 245, 245, 255 } }, { "BOGLIGHT TEA", { 176, 30, 38, 255 }, { 250, 226, 150, 255 } },
        { "HAWTHORN DAIRY", { 236, 237, 238, 255 }, { 24, 84, 60, 255 } }, { "MUDLARK BOOTS", { 22, 112, 62, 255 }, { 245, 245, 245, 255 } },
        { "COPPERBEECH BUS", { 226, 176, 34, 255 }, { 34, 34, 40, 255 } }, { "TOWNLAND RADIO", { 28, 30, 38, 255 }, { 120, 208, 226, 255 } } };
    Image im = GenImageColor(BW, BH * BOARDS, BLACK);
    for (int b = 0; b < BOARDS; b++) {
        Image t = ImageText(B[b].text, 40, B[b].ink);
        float k = fminf((BW - 70.0f) / t.width, 1.9f);
        int w = (int)(t.width * k), h = (int)(t.height * 1.75f);
        ImageDrawRectangle(&im, 0, b * BH, BW, BH, B[b].back);
        ImageDrawRectangle(&im, 0, b * BH + BH - 7, BW, 7, B[b].ink);
        ImageResize(&t, w, h);
        ImageFormat(&t, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
            Color c = ((Color *)t.data)[y * w + x];
            pc_blend(&((Color *)im.data)[(b * BH + (BH - 7 - h) / 2 + y) * BW + (BW - w) / 2 + x], B[b].ink, c.a / 255.0f);
        }
        UnloadImage(t);
    }
    return im;
}

/* A board from a to b (left to right as seen from the pitch), leaning back a little. */
static void board(Vector3 a, Vector3 b, Vector3 face, int name)
{
    Vector3 lean = Vector3Scale(face, -0.12f), up = { 0, 0.95f, 0 }, n = Vector3Normalize((Vector3){ face.x, 0.13f, face.z });
    Vector3 q[4] = { a, b, Vector3Add(Vector3Add(b, up), lean), Vector3Add(Vector3Add(a, up), lean) };
    float v0 = (float)name / BOARDS, v1 = (float)(name + 1) / BOARDS, uv[4][2] = { { 0, v1 }, { 1, v1 }, { 1, v0 }, { 0, v0 } };
    static const int order[6] = { 0, 1, 2, 0, 2, 3 };
    for (int k = 0; k < 6; k++) { int o = order[k]; mbVert(&boardMB, q[o], n, uv[o][0], uv[o][1], WHITE); }
}

/* Bench under a low roof: open to the pitch, see-through ends, substitutes sitting in it. */
static void buildDugout(MB *m, float x0, float x1, int band)
{
    float back = -HW - 7.6f, front = -HW - 5.7f;
    Color frame = { 206, 210, 214, 255 }, wall = { 58, 66, 78, 255 }, seat = { 34, 40, 52, 255 };
    mbBox(m, (Vector3){ x0, 0, back }, (Vector3){ x1, 0.12f, front }, (Color){ 104, 106, 110, 255 });
    mbBox(m, (Vector3){ x0, 0.12f, back }, (Vector3){ x1, 1.95f, back + 0.08f }, wall);
    mbBox(m, (Vector3){ x0, 1.95f, back }, (Vector3){ x1, 2.03f, back + 0.95f }, frame);       /* roof covers the bench, not the front */
    mbBox(m, (Vector3){ x0 + 0.3f, 0.12f, back + 0.25f }, (Vector3){ x1 - 0.3f, 0.52f, back + 0.75f }, seat);
    for (int k = 0; k <= 5; k++) {
        float x = x0 + (x1 - x0) * k / 5.0f;
        mbBox(m, (Vector3){ x - 0.04f, 0.12f, back + 0.86f }, (Vector3){ x + 0.04f, 1.95f, back + 0.94f }, frame);
    }
    crowdStrip((Vector3){ x0 + 0.5f, 0.45f, back + 0.52f }, (Vector3){ x1 - 0.5f, 0.45f, back + 0.52f }, (Vector3){ 0, 0, 1 }, 0.0f, 1.12f, band,
               0.0f, (x1 - x0 - 1.0f) / (0.62f * CROWD_SEATS));
}

static void buildPerimeter(MB *m)
{
    float bx = HL + 6.5f, bzN = HW + 6.0f, bzF = -HW - 8.0f;
    int k = 0;
    for (float x = -bx; x < bx; x += 6.0f, k++) {
        board((Vector3){ x + 5.95f, 0, bzN }, (Vector3){ x + 0.05f, 0, bzN }, (Vector3){ 0, 0, -1 }, k % BOARDS);
        board((Vector3){ x + 0.05f, 0, bzF }, (Vector3){ x + 5.95f, 0, bzF }, (Vector3){ 0, 0, 1 }, (k + 3) % BOARDS);
    }
    k = 0;
    for (float z = -HW - 6.0f; z < HW + 5.0f; z += 6.0f, k++) {
        board((Vector3){ bx, 0, z + 0.05f }, (Vector3){ bx, 0, z + 5.95f }, (Vector3){ -1, 0, 0 }, k % BOARDS);
        board((Vector3){ -bx, 0, z + 5.95f }, (Vector3){ -bx, 0, z + 0.05f }, (Vector3){ 1, 0, 0 }, (k + 2) % BOARDS);
    }
    /* dugouts on the far side, either side of halfway: home on the left */
    buildDugout(m, -21.0f, -6.0f, 1);
    buildDugout(m, 6.0f, 21.0f, 4);
}

/* distant city roofs and hills, with haze from the shader */
static void buildBackdrop(MB *m)
{
    for (int i = 0; i < 260; i++) {
        float a = rnd01(i, 1) * 2 * PI, r = 175 + rnd01(i, 2) * 420;
        float w = 8 + rnd01(i, 3) * 22, d = 8 + rnd01(i, 4) * 18, h = 5 + rnd01(i, 5) * (r > 350 ? 30 : 14);
        if (rnd01(i, 8) < 0.04f) h = 40 + rnd01(i, 9) * 40;      /* a few taller blocks / church spires */
        float x = cosf(a) * r * 1.2f, z = sinf(a) * r;
        static const Color cols[] = { { 150, 90, 75, 255 }, { 170, 165, 155, 255 }, { 120, 115, 110, 255 }, { 190, 180, 160, 255 }, { 95, 100, 110, 255 } };
        mbBox(m, (Vector3){ x - w / 2, 0, z - d / 2 }, (Vector3){ x + w / 2, h, z + d / 2 }, cols[i % 5]);
        mbBox(m, (Vector3){ x - w / 2 - 0.3f, h, z - d / 2 - 0.3f }, (Vector3){ x + w / 2 + 0.3f, h + 1.2f, z + d / 2 + 0.3f }, (Color){ 80, 70, 70, 255 });
    }
    /* trees */
    for (int i = 0; i < 160; i++) {
        float a = rnd01(i, 21) * 2 * PI, r = 160 + rnd01(i, 22) * 300;
        float x = cosf(a) * r * 1.2f, z = sinf(a) * r, s = 3 + rnd01(i, 23) * 4;
        mbBox(m, (Vector3){ x - s, 2, z - s }, (Vector3){ x + s, 2 + s * 2.2f, z + s }, (Color){ 52, 92, 48, 255 });
    }
    /* hills ring */
    int N = 96;
    for (int i = 0; i < N; i++) {
        float a0 = 2 * PI * i / N, a1 = 2 * PI * (i + 1) / N, R = 1500;
        float h0 = 30 + 90 * (0.5f + 0.5f * sinf(a0 * 3 + 1)) * rnd01(i, 31) + 40 * rnd01(i / 4, 33);
        float h1 = 30 + 90 * (0.5f + 0.5f * sinf(a1 * 3 + 1)) * rnd01((i + 1) % N, 31) + 40 * rnd01(((i + 1) % N) / 4, 33);
        Vector3 p0 = { cosf(a0) * R, 0, sinf(a0) * R }, p1 = { cosf(a1) * R, 0, sinf(a1) * R };
        mbQuad(m, p0, p1, (Vector3){ p1.x, h1, p1.z }, (Vector3){ p0.x, h0, p0.z }, (Vector3){ -p0.x, 0, -p0.z }, (Color){ 96, 128, 104, 255 });
    }
}

static void buildStadium(void)
{
    PathPt *pp = RL_MALLOC(sizeof(PathPt) * 4096);
    MB m = { 0 };
    int np;
    const float fz = -HW - 9.5f;            /* far stand front edge */
    const float ex = HL + 10.0f;            /* end stands front edge */
    const float rc = 16.0f;                 /* bowl corner radius */
    /* Croke Park bowl: lower tier, boxes, middle tier, boxes, upper tier, roof */
    Tier bowl[3] = {
        { 24, 0.82f, 0.36f, 0.0f, 1.3f },
        { 10, 0.85f, 0.52f, 17.5f, 15.5f },
        { 26, 0.90f, 0.58f, 24.5f, 25.0f } };
    /* far side straight */
    np = pathLine(pp, 4096, (Vector3){ -ex + rc, 0, fz }, (Vector3){ ex - rc, 0, fz }, (Vector3){ 0, 0, -1 }, 1.2f);
    buildStand(&m, pp, np, bowl, 3, SEATS_CROKE, 0.78f, 0, 12, 1);
    buildBand(&m, pp, np, 19.9f, 9.9f, 15.5f, (Color){ 60, 78, 100, 255 });
    buildBand(&m, pp, np, 26.9f, 20.7f, 25.0f, (Color){ 60, 78, 100, 255 });
    buildRoof(&m, pp, np, 30.0f, 52.0f, 46.0f, 48.5f, 0, 0, 1);
    addStatic(&m);
    /* corners */
    for (int c = 0; c < 2; c++) {
        Vector3 cc = { c ? ex - rc : -ex + rc, 0, fz + rc };
        np = c ? pathArc(pp, 4096, cc, rc, -PI / 2, 0, 3.0f) : pathArc(pp, 4096, cc, rc, -PI, -PI / 2, 3.0f);
        if (c == 1) {   /* east corner steps down toward the Hill */
            Tier low[1] = { { 24, 0.82f, 0.36f, 0.0f, 1.3f } };
            buildStand(&m, pp, np, low, 1, SEATS_CROKE, 0.75f, 0, 6, 2);
            buildRoof(&m, pp, np, 12.0f, 21.0f, 15.0f, 16.0f, 0, 0, 0);
        } else {
            buildStand(&m, pp, np, bowl, 3, SEATS_CROKE, 0.72f, 0, 6, 3);
            buildBand(&m, pp, np, 19.9f, 9.9f, 15.5f, (Color){ 60, 78, 100, 255 });
            buildBand(&m, pp, np, 26.9f, 20.7f, 25.0f, (Color){ 60, 78, 100, 255 });
            buildRoof(&m, pp, np, 30.0f, 52.0f, 46.0f, 48.5f, 0, 0, 1);
        }
    }
    addStatic(&m);
    /* west (Canal) end: same bowl section */
    np = pathLine(pp, 4096, (Vector3){ -ex, 0, HW + 4.0f }, (Vector3){ -ex, 0, fz + rc }, (Vector3){ -1, 0, 0 }, 1.2f);
    buildStand(&m, pp, np, bowl, 3, SEATS_CROKE, 0.7f, 0, 12, 4);
    buildBand(&m, pp, np, 19.9f, 9.9f, 15.5f, (Color){ 60, 78, 100, 255 });
    buildBand(&m, pp, np, 26.9f, 20.7f, 25.0f, (Color){ 60, 78, 100, 255 });
    buildRoof(&m, pp, np, 30.0f, 52.0f, 46.0f, 48.5f, 0, 0, 1);
    addStatic(&m);
    /* Hill 16: open terrace, standing, packed */
    {
        Tier hill[1] = { { 34, 0.56f, 0.30f, 0.0f, 1.0f } };
        np = pathLine(pp, 4096, (Vector3){ ex, 0, fz + rc }, (Vector3){ ex, 0, HW + 6.0f }, (Vector3){ 1, 0, 0 }, 1.2f);
        buildStand(&m, pp, np, hill, 1, SEATS_HILL, 0.9f, 1, 15, 5);
        /* back wall + big screen in the corner */
        buildBand(&m, pp, np, 19.1f, 0.0f, 12.0f, (Color){ 120, 118, 112, 252 });
        mbBox(&m, (Vector3){ ex + 14, 13, -38 }, (Vector3){ ex + 15, 22, -22 }, (Color){ 25, 25, 30, 255 });
        mbBox(&m, (Vector3){ ex + 14.6f, 0, -31 }, (Vector3){ ex + 15.2f, 13, -29 }, (Color){ 90, 90, 95, 255 });
        addStatic(&m);
    }
    /* near side: county covered stand (yellow/blue seats) and open terraces */
    {
        float nz = HW + 9.0f;
        Tier cs[1] = { { 22, 0.80f, 0.40f, 0.0f, 1.4f } };
        np = pathLine(pp, 4096, (Vector3){ -46, 0, nz }, (Vector3){ 46, 0, nz }, (Vector3){ 0, 0, 1 }, 1.2f);
        buildStand(&m, pp, np, cs, 1, SEATS_COUNTY, 0.62f, 0, 14, 6);
        buildRoof(&m, pp, np, -1.0f, 19.5f, 13.5f, 14.8f, 13, 0.4f, 0);
        addStatic(&m);
        Tier tr[1] = { { 11, 0.60f, 0.26f, 0.0f, 0.6f } };
        np = pathLine(pp, 4096, (Vector3){ -ex - 2, 0, nz }, (Vector3){ -47, 0, nz }, (Vector3){ 0, 0, 1 }, 1.2f);
        buildStand(&m, pp, np, tr, 1, SEATS_TERRACE, 0.45f, 1, 0, 7);
        np = pathLine(pp, 4096, (Vector3){ 47, 0, nz }, (Vector3){ ex + 2, 0, nz }, (Vector3){ 0, 0, 1 }, 1.2f);
        buildStand(&m, pp, np, tr, 1, SEATS_TERRACE, 0.45f, 1, 0, 8);
        /* terrace cover (low roof on posts) over the eastern terrace, like the county ground */
        buildRoof(&m, pp, np, 0.5f, 8.0f, 5.6f, 6.4f, 8, 0.7f, 0);
        addStatic(&m);
    }
    buildPerimeter(&m);
    buildPosts(&m);
    addStatic(&m);
    buildBackdrop(&m);
    addStatic(&m);
    RL_FREE(pp);
    if (boardMB.count) {
        Image im = paintBoards();
        boardModel = mbModel(&boardMB);
        boardTex = LoadTextureFromImage(im);
        UnloadImage(im);
        GenTextureMipmaps(&boardTex);
        SetTextureFilter(boardTex, TEXTURE_FILTER_ANISOTROPIC_8X);
        boardModel.materials[0].maps[MATERIAL_MAP_DIFFUSE].texture = boardTex;
    }
    if (crowdMB.count) {
        Image im = pc_paint_crowd();
        TraceLog(LOG_INFO, "GAME: crowd %d vertices, %d rows of people", crowdMB.count, CROWD_BANDS);
        crowdModel = mbModel(&crowdMB);
        crowdTex = LoadTextureFromImage(im);
        UnloadImage(im);
        GenTextureMipmaps(&crowdTex);
        SetTextureFilter(crowdTex, TEXTURE_FILTER_ANISOTROPIC_8X);
        crowdModel.materials[0].maps[MATERIAL_MAP_DIFFUSE].texture = crowdTex;
    }
}

static void loadShadowMap(void)
{
    shadowRT.id = rlLoadFramebuffer();
    shadowRT.texture.width = SHADOW_RES; shadowRT.texture.height = SHADOW_RES;
    if (shadowRT.id > 0) {
        rlEnableFramebuffer(shadowRT.id);
        shadowRT.depth.id = rlLoadTextureDepth(SHADOW_RES, SHADOW_RES, false);
        shadowRT.depth.width = SHADOW_RES; shadowRT.depth.height = SHADOW_RES;
        shadowRT.depth.format = 19; shadowRT.depth.mipmaps = 1;
        rlFramebufferAttach(shadowRT.id, shadowRT.depth.id, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_TEXTURE2D, 0);
        if (!rlFramebufferComplete(shadowRT.id)) { TraceLog(LOG_WARNING, "GAME: shadow map FBO incomplete"); shadowRT.id = 0; }
        rlDisableFramebuffer();
    }
}

/* The stadium is static, so its shadow map is rendered once. */
static void renderShadowMap(void)
{
    if (!shadowRT.id) return;
    Camera3D lc = { 0 };
    lc.target = (Vector3){ 0, 0, 0 };
    lc.position = Vector3Scale(sunDir, -400.0f);
    lc.up = (Vector3){ 0, 1, 0 };
    lc.projection = CAMERA_ORTHOGRAPHIC;
    lc.fovy = 330.0f;
    Shader def = { rlGetShaderIdDefault(), rlGetShaderLocsDefault() };
    BeginTextureMode(shadowRT);
    ClearBackground(WHITE);
    rlClearScreenBuffers();
    BeginMode3D(lc);
    Matrix v = rlGetMatrixModelview(), p = rlGetMatrixProjection();
    rlDisableBackfaceCulling();
    for (int i = 0; i < staticCount - 1; i++) {       /* not the backdrop */
        Shader keep = staticModels[i].materials[0].shader;
        staticModels[i].materials[0].shader = def;
        DrawModel(staticModels[i], (Vector3){ 0, 0, 0 }, 1.0f, WHITE);
        staticModels[i].materials[0].shader = keep;
    }
    rlEnableBackfaceCulling();
    EndMode3D();
    EndTextureMode();
    lightVP = MatrixMultiply(v, p);
}

static void unloadPlayerShadowMap(void)
{
    if (playerShadowRT.id > 0) {
        if (playerShadowRT.depth.id > 0) rlUnloadTexture(playerShadowRT.depth.id);
        rlUnloadFramebuffer(playerShadowRT.id);
        playerShadowRT = (RenderTexture2D){ 0 };
    }
    playerShadowRes = 0;
}

static void loadPlayerShadowMap(void)
{
    int reqRes = renderCfg.player_shadow_res > 0 ? renderCfg.player_shadow_res : 2048;
    if (!renderCfg.dynamic_player_shadows) {
        unloadPlayerShadowMap();
        return;
    }
    if (playerShadowRT.id > 0 && playerShadowRes == reqRes) return;
    unloadPlayerShadowMap();
    int tries[2] = { reqRes, 2048 };
    for (int t = 0; t < (reqRes > 2048 ? 2 : 1); t++) {
        int res = tries[t];
        playerShadowRT.id = rlLoadFramebuffer();
        playerShadowRT.texture.width = res; playerShadowRT.texture.height = res;
        if (playerShadowRT.id > 0) {
            rlEnableFramebuffer(playerShadowRT.id);
            playerShadowRT.depth.id = rlLoadTextureDepth(res, res, false);
            playerShadowRT.depth.width = res; playerShadowRT.depth.height = res;
            playerShadowRT.depth.format = 19; playerShadowRT.depth.mipmaps = 1;
            rlFramebufferAttach(playerShadowRT.id, playerShadowRT.depth.id, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_TEXTURE2D, 0);
            if (rlFramebufferComplete(playerShadowRT.id)) {
                playerShadowRes = res;
                rlDisableFramebuffer();
                break;
            }
            rlDisableFramebuffer();
            if (playerShadowRT.depth.id > 0) rlUnloadTexture(playerShadowRT.depth.id);
            rlUnloadFramebuffer(playerShadowRT.id);
            playerShadowRT = (RenderTexture2D){ 0 };
        }
    }
    if (playerShadowRT.id == 0) {
        TraceLog(LOG_WARNING, "GAME: dynamic player shadow FBO incomplete");
    } else if (haveLit) {
        float ptexel = 1.0f / (float)playerShadowRes;
        for (int k = 0; k < (gpuSkinAvailable ? 2 : 1); k++) {
            Shader sh = k ? skinShader : litShader;
            if (litLocs[k].playerShadowTexel >= 0)
                SetShaderValue(sh, litLocs[k].playerShadowTexel, &ptexel, SHADER_UNIFORM_FLOAT);
        }
    }
}

static int beginPlayerShadowPass(Vector3 focus)
{
    if (!haveLit || !renderCfg.dynamic_player_shadows || (benchSkip & 2)) return 0;
    if (playerShadowRT.id == 0 || playerShadowRes != renderCfg.player_shadow_res) loadPlayerShadowMap();
    if (!playerShadowRT.id || playerShadowRes <= 0) return 0;
    float span = renderCfg.player_shadow_span > 1.0f ? renderCfg.player_shadow_span : 96.0f;
    float texelWorld = span / (float)playerShadowRes;
    float fx = floorf(focus.x / texelWorld) * texelWorld;
    float fz = floorf(focus.z / texelWorld) * texelWorld;
    Camera3D lc = { 0 };
    lc.target = (Vector3){ fx, 0.0f, fz };
    lc.position = Vector3Add(lc.target, Vector3Scale(sunDir, -220.0f));
    lc.up = (Vector3){ 0, 1, 0 };
    lc.projection = CAMERA_ORTHOGRAPHIC;
    lc.fovy = span;
    BeginTextureMode(playerShadowRT);
    ClearBackground(WHITE);
    rlClearScreenBuffers();
    BeginMode3D(lc);
    Matrix v = rlGetMatrixModelview(), p = rlGetMatrixProjection();
    playerLightVP = MatrixMultiply(v, p);
    return 1;
}

static void endPlayerShadowPass(void)
{
    EndMode3D();
    EndTextureMode();
}

static void unloadPostTarget(void)
{
    if (postRT.id > 0) {
        UnloadRenderTexture(postRT);
        postRT = (RenderTexture2D){ 0 };
    }
    postW = postH = postHdr = postDepthTexOk = 0;
}

static int ensurePostTarget(int sw, int sh)
{
    int tw = (int)((float)sw * renderCfg.render_scale + 0.5f);
    int th = (int)((float)sh * renderCfg.render_scale + 0.5f);
    int wantHdr = renderCfg.hdr_fbo ? 1 : 0;
    if (tw < 320) tw = 320;
    if (th < 180) th = 180;
    if (postRT.id > 0 && postW == tw && postH == th && postHdr == wantHdr) return 1;
    unloadPostTarget();
    if (wantHdr) {
        for (int pass = 0; pass < 2 && postRT.id == 0; pass++) {
            int depthAsTex = (pass == 0);
            unsigned int fbo = rlLoadFramebuffer();
            if (fbo > 0) {
                rlEnableFramebuffer(fbo);
                unsigned int col = rlLoadTexture(NULL, tw, th, PIXELFORMAT_UNCOMPRESSED_R16G16B16A16, 1);
                unsigned int dep = rlLoadTextureDepth(tw, th, !depthAsTex);
                if (col > 0 && dep > 0) {
                    rlFramebufferAttach(fbo, col, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
                    rlFramebufferAttach(fbo, dep, RL_ATTACHMENT_DEPTH,
                                        depthAsTex ? RL_ATTACHMENT_TEXTURE2D : RL_ATTACHMENT_RENDERBUFFER, 0);
                    if (rlFramebufferComplete(fbo)) {
                        postRT.id = fbo;
                        postRT.texture.id = col; postRT.texture.width = tw; postRT.texture.height = th;
                        postRT.texture.format = PIXELFORMAT_UNCOMPRESSED_R16G16B16A16; postRT.texture.mipmaps = 1;
                        postRT.depth.id = dep; postRT.depth.width = tw; postRT.depth.height = th;
                        postRT.depth.format = 19; postRT.depth.mipmaps = 1;
                        postDepthTexOk = depthAsTex;
                    }
                }
                rlDisableFramebuffer();
                if (postRT.id == 0) {
                    if (col > 0) rlUnloadTexture(col);
                    if (dep > 0) rlUnloadTexture(dep);
                    rlUnloadFramebuffer(fbo);
                }
            }
        }
    }
    if (postRT.id == 0) {
        postRT = LoadRenderTexture(tw, th);
        wantHdr = 0;
        postDepthTexOk = 0;
    }
    if (postRT.id == 0) return 0;
    SetTextureFilter(postRT.texture, TEXTURE_FILTER_BILINEAR);
    SetTextureWrap(postRT.texture, TEXTURE_WRAP_CLAMP);
    postW = tw; postH = th; postHdr = wantHdr;
    return 1;
}

static int postBegin(int sw, int sh)
{
    if (noPostFx || gfxQuality == 0 || (benchSkip & 3) == 3 || !havePost || !ensurePostTarget(sw, sh)) {
        postActive = 0;
        return 0;
    }
    BeginTextureMode(postRT);
    ClearBackground((Color){ weatherCfg.clear_rgb[0], weatherCfg.clear_rgb[1], weatherCfg.clear_rgb[2], 255 });
    postActive = 1;
    return 1;
}

static void postEnd(void)
{
    if (!postActive) return;
    EndTextureMode();
    postActive = 0;
}

static void postPresent(int sw, int sh)
{
    if (!havePost || postRT.id == 0) return;
    float texel[2] = { 1.0f / (float)postW, 1.0f / (float)postH };
    float dof = (replayDofActive && renderCfg.tier >= GAA_RENDER_TIER_BROADCAST) ? 0.85f : 0.0f;
    int useSsao = (renderCfg.ssao && postDepthTexOk && postRT.depth.id > 0) ? 1 : 0;
    SetShaderValue(postShader, postLocs.texel, texel, SHADER_UNIFORM_VEC2);
    SetShaderValue(postShader, postLocs.fxaa, &renderCfg.fxaa, SHADER_UNIFORM_INT);
    SetShaderValue(postShader, postLocs.agx, &renderCfg.agx_tonemap, SHADER_UNIFORM_INT);
    SetShaderValue(postShader, postLocs.bloom, &renderCfg.bloom, SHADER_UNIFORM_INT);
    SetShaderValue(postShader, postLocs.sharpen, &renderCfg.sharpen, SHADER_UNIFORM_FLOAT);
    if (postLocs.replayDof >= 0) SetShaderValue(postShader, postLocs.replayDof, &dof, SHADER_UNIFORM_FLOAT);
    if (postLocs.ssao >= 0) SetShaderValue(postShader, postLocs.ssao, &useSsao, SHADER_UNIFORM_INT);
    if (useSsao && postLocs.depthTex >= 0) {
        int slot = POST_DEPTH_SLOT;
        rlEnableShader(postShader.id);
        rlSetUniform(postLocs.depthTex, &slot, SHADER_UNIFORM_INT, 1);
        rlActiveTextureSlot(POST_DEPTH_SLOT);
        rlEnableTexture(postRT.depth.id);
        rlActiveTextureSlot(0);
    }
    BeginShaderMode(postShader);
    DrawTexturePro(postRT.texture,
                   (Rectangle){ 0.0f, 0.0f, (float)postRT.texture.width, -(float)postRT.texture.height },
                   (Rectangle){ 0.0f, 0.0f, (float)sw, (float)sh },
                   (Vector2){ 0.0f, 0.0f }, 0.0f, WHITE);
    EndShaderMode();
    if (useSsao) {
        rlActiveTextureSlot(POST_DEPTH_SLOT);
        rlDisableTexture();
        rlActiveTextureSlot(0);
    }
}

static void applyWeatherMode(GaaWeatherMode mode)
{
    weatherMode = mode;
    weatherCfg = gaa_weather_config_for_mode(mode);
    sunDir = Vector3Normalize((Vector3){ weatherCfg.sun_dir[0], weatherCfg.sun_dir[1], weatherCfg.sun_dir[2] });
    if (haveLit) {
        for (int k = 0; k < (gpuSkinAvailable ? 2 : 1); k++) {
            Shader sh = k ? skinShader : litShader;
            LitLocs *L = &litLocs[k];
            if (L->lightDir >= 0) SetShaderValue(sh, L->lightDir, &sunDir, SHADER_UNIFORM_VEC3);
            if (L->sunColor >= 0) SetShaderValue(sh, L->sunColor, weatherCfg.sun_color, SHADER_UNIFORM_VEC3);
            if (L->skyColor >= 0) SetShaderValue(sh, L->skyColor, weatherCfg.sky_color, SHADER_UNIFORM_VEC3);
            if (L->groundColor >= 0) SetShaderValue(sh, L->groundColor, weatherCfg.ground_color, SHADER_UNIFORM_VEC3);
            if (L->hazeColor >= 0) SetShaderValue(sh, L->hazeColor, weatherCfg.haze_color, SHADER_UNIFORM_VEC3);
            if (L->wetness >= 0) SetShaderValue(sh, L->wetness, &weatherCfg.wetness, SHADER_UNIFORM_FLOAT);
            if (L->floodlights >= 0) SetShaderValue(sh, L->floodlights, &weatherCfg.floodlights, SHADER_UNIFORM_INT);
        }
        if (haveStadium && shadowRT.id > 0) renderShadowMap();
    }
    if (skyModel.meshCount > 0) {
        skyModel.materials[0].maps[MATERIAL_MAP_DIFFUSE].color = (Color){
            weatherCfg.sky_tint[0], weatherCfg.sky_tint[1], weatherCfg.sky_tint[2], 255
        };
    }
}

static void setCharacterShaderUniforms(int role, int pbrTier, int shirtNum, float grassStain, float clothFlutter, Color prim, Color trim, int countyId)
{
    if (!haveLit) return;
    int k = gpuSkin ? 1 : 0;
    Shader sh = k ? skinShader : litShader;
    LitLocs *L = &litLocs[k];
    float pCol[3] = { prim.r / 255.0f, prim.g / 255.0f, prim.b / 255.0f };
    float tCol[3] = { trim.r / 255.0f, trim.g / 255.0f, trim.b / 255.0f };
    int hasNorm = (role == 1 || role == 5) && haveKitNormal ? 1 : 0;
    int hasRough = (role == 1 || role == 5) && haveKitRoughAo ? 1 : 0;
    if (L->materialRole >= 0) SetShaderValue(sh, L->materialRole, &role, SHADER_UNIFORM_INT);
    if (L->pbrTier >= 0) SetShaderValue(sh, L->pbrTier, &pbrTier, SHADER_UNIFORM_INT);
    if (L->shirtNum >= 0) SetShaderValue(sh, L->shirtNum, &shirtNum, SHADER_UNIFORM_INT);
    if (L->grassStain >= 0) SetShaderValue(sh, L->grassStain, &grassStain, SHADER_UNIFORM_FLOAT);
    if (L->kitPrimary >= 0) SetShaderValue(sh, L->kitPrimary, pCol, SHADER_UNIFORM_VEC3);
    if (L->kitTrim >= 0) SetShaderValue(sh, L->kitTrim, tCol, SHADER_UNIFORM_VEC3);
    if (L->clothFlutter >= 0) SetShaderValue(sh, L->clothFlutter, &clothFlutter, SHADER_UNIFORM_FLOAT);
    if (L->hasNormalMap >= 0) SetShaderValue(sh, L->hasNormalMap, &hasNorm, SHADER_UNIFORM_INT);
    if (L->hasRoughAoMap >= 0) SetShaderValue(sh, L->hasRoughAoMap, &hasRough, SHADER_UNIFORM_INT);
    if (L->countyId >= 0) SetShaderValue(sh, L->countyId, &countyId, SHADER_UNIFORM_INT);
    if (hasNorm) {
        int nslot = PBR_NORMAL_SLOT;
        rlEnableShader(sh.id);
        rlSetUniform(L->normalMap, &nslot, SHADER_UNIFORM_INT, 1);
        rlActiveTextureSlot(PBR_NORMAL_SLOT);
        rlEnableTexture(kitNormalTex.id);
    }
    if (hasRough) {
        int rslot = PBR_ROUGH_AO_SLOT;
        rlEnableShader(sh.id);
        rlSetUniform(L->roughAoMap, &rslot, SHADER_UNIFORM_INT, 1);
        rlActiveTextureSlot(PBR_ROUGH_AO_SLOT);
        rlEnableTexture(kitRoughAoTex.id);
    }
    if (hasNorm || hasRough) rlActiveTextureSlot(0);
}

static void setCharacterKitPart(int kitPart)
{
    if (!haveLit) return;
    int k = gpuSkin ? 1 : 0;
    Shader sh = k ? skinShader : litShader;
    LitLocs *L = &litLocs[k];
    if (L->kitPart >= 0) SetShaderValue(sh, L->kitPart, &kitPart, SHADER_UNIFORM_INT);
}

static void setCharacterGloveMode(int gloveMode)
{
    if (!haveLit) return;
    int k = gpuSkin ? 1 : 0;
    Shader sh = k ? skinShader : litShader;
    LitLocs *L = &litLocs[k];
    if (L->gloveMode >= 0) SetShaderValue(sh, L->gloveMode, &gloveMode, SHADER_UNIFORM_INT);
}

static void resetCharacterShaderUniforms(void)
{
    if (!haveLit) return;
    int zero = 0, neg1 = -1;
    float fzero = 0.0f;
    int hasTurf = haveTurfNormal ? 1 : 0;
    for (int k = 0; k < (gpuSkinAvailable ? 2 : 1); k++) {
        Shader sh = k ? skinShader : litShader;
        LitLocs *L = &litLocs[k];
        if (L->materialRole >= 0) SetShaderValue(sh, L->materialRole, &zero, SHADER_UNIFORM_INT);
        if (L->pbrTier >= 0) SetShaderValue(sh, L->pbrTier, &renderCfg.pbr_detail, SHADER_UNIFORM_INT);
        if (L->shirtNum >= 0) SetShaderValue(sh, L->shirtNum, &zero, SHADER_UNIFORM_INT);
        if (L->grassStain >= 0) SetShaderValue(sh, L->grassStain, &fzero, SHADER_UNIFORM_FLOAT);
        if (L->clothFlutter >= 0) SetShaderValue(sh, L->clothFlutter, &fzero, SHADER_UNIFORM_FLOAT);
        if (L->kitPart >= 0) SetShaderValue(sh, L->kitPart, &zero, SHADER_UNIFORM_INT);
        if (L->gloveMode >= 0) SetShaderValue(sh, L->gloveMode, &zero, SHADER_UNIFORM_INT);
        if (L->hasNormalMap >= 0) SetShaderValue(sh, L->hasNormalMap, &hasTurf, SHADER_UNIFORM_INT);
        if (L->hasRoughAoMap >= 0) SetShaderValue(sh, L->hasRoughAoMap, &zero, SHADER_UNIFORM_INT);
        if (L->countyId >= 0) SetShaderValue(sh, L->countyId, &neg1, SHADER_UNIFORM_INT);
        if (hasTurf && L->normalMap >= 0) {
            int nslot = PBR_NORMAL_SLOT;
            rlEnableShader(sh.id);
            rlSetUniform(L->normalMap, &nslot, SHADER_UNIFORM_INT, 1);
        }
    }
    if (hasTurf) {
        rlActiveTextureSlot(PBR_NORMAL_SLOT);
        rlEnableTexture(turfNormalTex.id);
        rlActiveTextureSlot(0);
    }
}

static void stadiumInit(void)
{
    probeGpuTier();
    weatherCfg = gaa_weather_config_for_mode(weatherMode);
    sunDir = Vector3Normalize((Vector3){ weatherCfg.sun_dir[0], weatherCfg.sun_dir[1], weatherCfg.sun_dir[2] });
    litShader = LoadShaderFromMemory(LIT_VS, LIT_FS);
    haveLit = litShader.id > 0 && litShader.id != rlGetShaderIdDefault();
    postShader = LoadShaderFromMemory(POST_VS, POST_FS);
    havePost = postShader.id > 0 && postShader.id != rlGetShaderIdDefault();
    if (havePost) {
        postLocs.texel = GetShaderLocation(postShader, "uTexel");
        postLocs.fxaa = GetShaderLocation(postShader, "uFxaa");
        postLocs.agx = GetShaderLocation(postShader, "uAgx");
        postLocs.bloom = GetShaderLocation(postShader, "uBloom");
        postLocs.sharpen = GetShaderLocation(postShader, "uSharpen");
        postLocs.replayDof = GetShaderLocation(postShader, "uReplayDof");
        postLocs.depthTex = GetShaderLocation(postShader, "uDepthTex");
        postLocs.ssao = GetShaderLocation(postShader, "uSsao");
    }
    if (haveLit) {
        flatShader = LoadShaderFromMemory(FLAT_VS, FLAT_FS);
        skinShader = LoadShaderFromMemory(SKIN_VS, LIT_FS);
        flatSkinShader = LoadShaderFromMemory(FLAT_SKIN_VS, FLAT_FS);
        TraceLog(LOG_INFO, "GAME: skin attribs bone-id %d bone-wt %d bone-uniform %d",
                 skinShader.locs[SHADER_LOC_VERTEX_BONEIDS],
                 skinShader.locs[SHADER_LOC_VERTEX_BONEWEIGHTS],
                 skinShader.locs[GF_LOC_BONES]);
        gpuSkinAvailable = skinShader.id > 0 && skinShader.id != rlGetShaderIdDefault() && skinShader.locs[GF_LOC_BONES] >= 0 &&
                           flatSkinShader.id > 0 && flatSkinShader.id != rlGetShaderIdDefault();
        gpuSkin = gpuSkinAvailable && !forceCpuSkin;
        TraceLog(LOG_INFO, "GAME: character skinning on the %s (GPU path %s)", gpuSkin ? "GPU" : "CPU", gpuSkinAvailable ? "available" : "unavailable");
        for (int k = 0; k < (gpuSkinAvailable ? 2 : 1); k++) {
            Shader *sh = k ? &skinShader : &litShader;
            LitLocs *L = &litLocs[k];
            L->view = sh->locs[SHADER_LOC_VECTOR_VIEW] = GetShaderLocation(*sh, "viewPos");
            L->lightVP = GetShaderLocation(*sh, "lightVP");
            L->shadowMap = GetShaderLocation(*sh, "shadowMap");
            L->useShadow = GetShaderLocation(*sh, "useShadow");
            L->time = GetShaderLocation(*sh, "uTime");
            L->excite = GetShaderLocation(*sh, "uExcite");
            L->specWrap = GetShaderLocation(*sh, "uSpecWrap");
            L->hdrBoost = GetShaderLocation(*sh, "uHdrBoost");
            L->wetness = GetShaderLocation(*sh, "uWetness");
            L->floodlights = GetShaderLocation(*sh, "uFloodlights");
            L->lightDir = GetShaderLocation(*sh, "lightDir");
            L->sunColor = GetShaderLocation(*sh, "sunColor");
            L->skyColor = GetShaderLocation(*sh, "skyColor");
            L->groundColor = GetShaderLocation(*sh, "groundColor");
            L->hazeColor = GetShaderLocation(*sh, "hazeColor");
            L->playerLightVP = GetShaderLocation(*sh, "playerLightVP");
            L->playerShadowMap = GetShaderLocation(*sh, "playerShadowMap");
            L->usePlayerShadow = GetShaderLocation(*sh, "usePlayerShadow");
            L->playerShadowTexel = GetShaderLocation(*sh, "playerShadowTexel");
            L->materialRole = GetShaderLocation(*sh, "uMaterialRole");
            L->pbrTier = GetShaderLocation(*sh, "uPbrTier");
            L->shirtNum = GetShaderLocation(*sh, "uShirtNum");
            L->grassStain = GetShaderLocation(*sh, "uGrassStain");
            L->kitPrimary = GetShaderLocation(*sh, "uKitPrimary");
            L->kitTrim = GetShaderLocation(*sh, "uKitTrim");
            L->clothFlutter = GetShaderLocation(*sh, "uClothFlutter");
            L->kitPart = GetShaderLocation(*sh, "uKitPart");
            L->gloveMode = GetShaderLocation(*sh, "uGloveMode");
            L->normalMap = GetShaderLocation(*sh, "uNormalMap");
            L->roughAoMap = GetShaderLocation(*sh, "uRoughAoMap");
            L->hasNormalMap = GetShaderLocation(*sh, "uHasNormalMap");
            L->hasRoughAoMap = GetShaderLocation(*sh, "uHasRoughAoMap");
            L->countyId = GetShaderLocation(*sh, "uCountyId");
            float texel = 1.0f / SHADOW_RES;
            float ptexel = 1.0f / (renderCfg.player_shadow_res > 0 ? (float)renderCfg.player_shadow_res : 2048.0f);
            SetShaderValue(*sh, GetShaderLocation(*sh, "shadowTexel"), &texel, SHADER_UNIFORM_FLOAT);
            SetShaderValue(*sh, L->playerShadowTexel, &ptexel, SHADER_UNIFORM_FLOAT);
        }
        resetCharacterShaderUniforms();
    } else TraceLog(LOG_WARNING, "GAME: lit shader failed, using unlit fallback");

    double t0 = GetTime();
    pitchTex = makePitchTexture();
    apronTex = makeNoiseGrass(256, 256, (Color){ 74, 106, 47, 255 }, 0.92f);
    skyTex = makeSkyTexture();
    if (FileExists("assets/textures/kit_normal.png")) {
        kitNormalTex = LoadTexture("assets/textures/kit_normal.png");
        GenTextureMipmaps(&kitNormalTex); SetTextureFilter(kitNormalTex, TEXTURE_FILTER_TRILINEAR);
        haveKitNormal = kitNormalTex.id > 0;
    }
    if (FileExists("assets/textures/kit_rough_ao.png")) {
        kitRoughAoTex = LoadTexture("assets/textures/kit_rough_ao.png");
        GenTextureMipmaps(&kitRoughAoTex); SetTextureFilter(kitRoughAoTex, TEXTURE_FILTER_TRILINEAR);
        haveKitRoughAo = kitRoughAoTex.id > 0;
    }
    if (FileExists("assets/textures/turf_normal.png")) {
        turfNormalTex = LoadTexture("assets/textures/turf_normal.png");
        GenTextureMipmaps(&turfNormalTex); SetTextureFilter(turfNormalTex, TEXTURE_FILTER_TRILINEAR);
        SetTextureWrap(turfNormalTex, TEXTURE_WRAP_REPEAT);
        haveTurfNormal = turfNormalTex.id > 0;
    }
    if (FileExists("assets/textures/ball_normal.png")) {
        ballNormalTex = LoadTexture("assets/textures/ball_normal.png");
        GenTextureMipmaps(&ballNormalTex); SetTextureFilter(ballNormalTex, TEXTURE_FILTER_TRILINEAR);
        haveBallNormal = ballNormalTex.id > 0;
    }
    if (FileExists("assets/textures/ball_rough_ao.png")) {
        ballRoughAoTex = LoadTexture("assets/textures/ball_rough_ao.png");
        GenTextureMipmaps(&ballRoughAoTex); SetTextureFilter(ballRoughAoTex, TEXTURE_FILTER_TRILINEAR);
        haveBallRoughAo = ballRoughAoTex.id > 0;
    }
    pitchModel = planeModel(GAME_PITCH_LENGTH + 2 * PITCH_TEX_MARGIN, GAME_PITCH_WIDTH + 2 * PITCH_TEX_MARGIN, 0.0f, 1.0f, pitchTex);
    apronModel = planeModel(2 * HL + 60, 2 * HW + 60, -0.02f, 24.0f, apronTex);
    {
        Texture2D white = { rlGetTextureIdDefault(), 1, 1, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 };
        groundModel = planeModel(4000, 4000, -0.06f, 1.0f, white);
        groundModel.materials[0].maps[MATERIAL_MAP_DIFFUSE].color = (Color){ 88, 112, 80, 255 };
    }
    {
        Mesh sm = GenMeshSphere(1900.0f, 24, 32);
        skyModel = LoadModelFromMesh(sm);
        skyModel.materials[0].maps[MATERIAL_MAP_DIFFUSE].texture = skyTex;
    }
    if (FileExists("assets/models/gaelic_ball.glb")) {
        ballModel = LoadModel("assets/models/gaelic_ball.glb");
        for (int mi = 0; mi < ballModel.materialCount; mi++) {
            if (ballModel.materials[mi].maps[MATERIAL_MAP_DIFFUSE].texture.id > 0)
                SetTextureFilter(ballModel.materials[mi].maps[MATERIAL_MAP_DIFFUSE].texture, TEXTURE_FILTER_TRILINEAR);
            if (haveLit) ballModel.materials[mi].shader = litShader;
        }
    }
    if (ballModel.meshCount <= 0) {
        Mesh bm = GenMeshSphere(BALL_R, 24, 32);
        Image ball = GenImageColor(128, 64, (Color){ 244, 240, 230, 255 });
        int x, y;
        /* White leather, dark seams. No maker's mark: the panels are drawn here. */
        for (y = 0; y < 64; y++) for (x = 0; x < 128; x++) {
            int col = (x / 32 + y / 16) & 1;
            int seam = (x % 32) < 2 || (y % 16) < 2;
            float wave = fabsf((float)y - 32.0f - 10.0f * sinf((float)x * 0.09f));
            Color c = col ? (Color){ 250, 246, 236, 255 } : (Color){ 228, 222, 206, 255 };
            if (seam || wave < 1.4f) c = (Color){ 42, 42, 46, 255 };
            ImageDrawPixel(&ball, x, y, c);
        }
        ballModel = LoadModelFromMesh(bm);
        ballModel.materials[0].maps[MATERIAL_MAP_DIFFUSE].texture = LoadTextureFromImage(ball);
        UnloadImage(ball);
        if (haveLit) ballModel.materials[0].shader = litShader;
    }
    buildStadium();
    TraceLog(LOG_INFO, "GAME: stadium %d static meshes, %ld vertices", staticCount, staticVerts);
    if (haveLit) { loadShadowMap(); loadPlayerShadowMap(); }
    int verts = 0;
    for (int i = 0; i < staticCount; i++) verts += staticModels[i].meshes[0].vertexCount;
    TraceLog(LOG_INFO, "GAME: stadium built: %d meshes, %d vertices, %.2fs", staticCount, verts, GetTime() - t0);
    haveStadium = 1;
    applyWeatherMode(weatherMode);
}

static float stadiumTime = 0.0f;
static float stadiumWindX = 1.8f, stadiumWindZ = 0.7f;

/* per-frame uniforms + bind the shadow map on its own texture slot */
static void lightingBegin(Camera3D c, float time)
{
    stadiumTime = time;
    if (!haveLit) return;
    resetCharacterShaderUniforms();
    int use = shadowRT.id > 0 ? (gfxQuality > 0 ? gfxQuality : renderCfg.shadow_mode) : 0;
    int usePlayer = (playerShadowRT.id > 0 && renderCfg.dynamic_player_shadows) ? 1 : 0;
    float hdrBoost = (postActive && postHdr) ? 1.25f : 1.0f;
    for (int k = 0; k < (gpuSkinAvailable ? 2 : 1); k++) {
        Shader sh = k ? skinShader : litShader;
        LitLocs *L = &litLocs[k];
        SetShaderValue(sh, L->view, &c.position, SHADER_UNIFORM_VEC3);
        SetShaderValue(sh, L->time, &time, SHADER_UNIFORM_FLOAT);
        SetShaderValue(sh, L->excite, &crowdExcite, SHADER_UNIFORM_FLOAT);
        SetShaderValue(sh, L->useShadow, &use, SHADER_UNIFORM_INT);
        SetShaderValue(sh, L->usePlayerShadow, &usePlayer, SHADER_UNIFORM_INT);
        SetShaderValue(sh, L->specWrap, &renderCfg.specular_wrap, SHADER_UNIFORM_INT);
        SetShaderValue(sh, L->hdrBoost, &hdrBoost, SHADER_UNIFORM_FLOAT);
        if (L->wetness >= 0) SetShaderValue(sh, L->wetness, &weatherCfg.wetness, SHADER_UNIFORM_FLOAT);
        if (L->floodlights >= 0) SetShaderValue(sh, L->floodlights, &weatherCfg.floodlights, SHADER_UNIFORM_INT);
        if (use) {
            SetShaderValueMatrix(sh, L->lightVP, lightVP);
            int slot = SHADOW_SLOT;
            rlEnableShader(sh.id);
            rlSetUniform(L->shadowMap, &slot, SHADER_UNIFORM_INT, 1);
        }
        if (usePlayer) {
            SetShaderValueMatrix(sh, L->playerLightVP, playerLightVP);
            int pslot = PLAYER_SHADOW_SLOT;
            rlEnableShader(sh.id);
            rlSetUniform(L->playerShadowMap, &pslot, SHADER_UNIFORM_INT, 1);
        }
    }
    if (use) {
        rlActiveTextureSlot(SHADOW_SLOT);
        rlEnableTexture(shadowRT.depth.id);
    }
    if (usePlayer) {
        rlActiveTextureSlot(PLAYER_SHADOW_SLOT);
        rlEnableTexture(playerShadowRT.depth.id);
    }
    rlActiveTextureSlot(0);
}

static void drawSky(Camera3D c)
{
    rlDisableBackfaceCulling();
    rlDisableDepthMask();
    DrawModel(skyModel, c.position, 1.0f, WHITE);
    rlEnableDepthMask();
    rlEnableBackfaceCulling();
}

static void drawFlutterFlag(Vector3 base, float height, float len, float hFrac, Color c1, Color c2, float phase)
{
    float wx = stadiumWindX, wz = stadiumWindZ;
    float wlen = sqrtf(wx * wx + wz * wz);
    float dx = wlen > 0.1f ? wx / wlen : 1.0f;
    float dz = wlen > 0.1f ? wz / wlen : 0.25f;
    float px = -dz, pz = dx;
    float spd = 4.5f + fminf(wlen, 12.0f) * 0.55f;
    float amp = 0.08f + fminf(wlen, 12.0f) * 0.015f;
    float y0 = base.y + height * (1.0f - hFrac), y1 = base.y + height;
    int segs = 4;
    Vector3 prevB = { base.x, y0, base.z }, prevT = { base.x, y1, base.z };
    for (int s = 1; s <= segs; s++) {
        float u = (float)s / (float)segs;
        float flut = sinf(stadiumTime * spd - u * 3.8f + phase) * amp * u;
        float droop = (1.0f - fminf(wlen / 10.0f, 1.0f)) * 0.14f * u * u;
        Vector3 curB = { base.x + dx * len * u + px * flut, y0 - droop, base.z + dz * len * u + pz * flut };
        Vector3 curT = { curB.x, y1 - droop * 0.8f, curB.z };
        Color col = (s % 2 == 1) ? c1 : c2;
        DrawTriangle3D(prevB, curB, curT, col);
        DrawTriangle3D(prevB, curT, prevT, col);
        prevB = curB;
        prevT = curT;
    }
}

static void drawStadium(void)
{
    DrawModel(groundModel, (Vector3){ 0, 0, 0 }, 1.0f, WHITE);
    DrawModel(apronModel, (Vector3){ 0, 0, 0 }, 1.0f, WHITE);
    DrawModel(pitchModel, (Vector3){ 0, 0, 0 }, 1.0f, WHITE);
    rlDisableBackfaceCulling();      /* thin roofs/boards are seen from both sides */
    for (int i = 0; i < staticCount; i++) DrawModel(staticModels[i], (Vector3){ 0, 0, 0 }, 1.0f, WHITE);
    if (boardModel.meshCount > 0) DrawModel(boardModel, (Vector3){ 0, 0, 0 }, 1.0f, WHITE);
    if (crowdModel.meshCount > 0) DrawModel(crowdModel, (Vector3){ 0, 0, 0 }, 1.0f, (Color){ 205, 205, 205, 255 });   /* held back: the players are the picture */
    /* wind-driven fluttering county corner flags & Hill-16 terrace flags */
    {
        CountyColors hc = COUNTY_COLORS[game.home_team];
        CountyColors ac = COUNTY_COLORS[game.away_team];
        drawFlutterFlag((Vector3){ -HL, 0.0f, -HW - 1.2f }, 1.85f, 0.90f, 0.36f, hc.primary, hc.trim, 0.2f);
        drawFlutterFlag((Vector3){ -HL, 0.0f,  HW + 1.2f }, 1.85f, 0.90f, 0.36f, hc.primary, hc.trim, 1.3f);
        drawFlutterFlag((Vector3){  HL, 0.0f, -HW - 1.2f }, 1.85f, 0.90f, 0.36f, ac.primary, ac.trim, 2.4f);
        drawFlutterFlag((Vector3){  HL, 0.0f,  HW + 1.2f }, 1.85f, 0.90f, 0.36f, ac.primary, ac.trim, 3.5f);
        for (int f = 0; f < 4; f++) {
            float fz = -24.0f + f * 16.0f;
            drawFlutterFlag((Vector3){ HL + 11.5f, 1.8f, fz }, 2.6f, 1.25f, 0.42f, hc.primary, hc.trim, f * 0.9f);
            drawFlutterFlag((Vector3){ -HL - 11.5f, 1.8f, fz }, 2.6f, 1.25f, 0.42f, ac.primary, ac.trim, f * 1.1f + 0.7f);
        }
    }
    rlEnableBackfaceCulling();
    /* atmospheric floodlight glow beams during dusk / floodlit night */
    if (weatherCfg.floodlights >= 1 && (benchSkip & 3) != 3) {
        static const float px[4] = { -HL - 38.0f, HL + 38.0f, -HL - 38.0f, HL + 38.0f };
        static const float pz[4] = { -HW - 42.0f, -HW - 42.0f, HW + 30.0f, HW + 30.0f };
        Color beam = weatherMode == GAA_WEATHER_DUSK ? (Color){ 255, 224, 175, 16 } :
                     weatherMode == GAA_WEATHER_FLOODLIGHT ? (Color){ 215, 234, 255, 28 } :
                     (Color){ 210, 226, 245, 14 };
        rlDisableDepthMask();
        for (int p = 0; p < 4; p++) {
            Vector3 top = { px[p] + (px[p] < 0 ? 1.1f : -1.1f), 46.8f, pz[p] + (pz[p] < 0 ? 1.1f : -1.1f) };
            Vector3 tgt = { px[p] * 0.30f, 0.2f, pz[p] * 0.25f };
            DrawCylinderEx(top, tgt, 1.8f, 22.0f, 8, beam);
        }
        rlEnableDepthMask();
    }
    /* nets (thin lines, unlit) */
    Color net = { 255, 255, 255, 90 };
    for (int e = 0; e < 2; e++) {
        float x = e ? HL : -HL, s = e ? 1.0f : -1.0f, hw = GAME_GOAL_WIDTH * 0.5f, cb = GAME_CROSSBAR_HEIGHT;
        for (float z = -hw; z <= hw + 0.01f; z += 0.3f) DrawLine3D((Vector3){ x, cb, z }, (Vector3){ x + s * 2.0f, 0, z }, net);
        for (float h = 0; h <= cb + 0.01f; h += 0.3f) {
            float bx = x + s * 2.0f * (1 - h / cb);
            DrawLine3D((Vector3){ bx, h, -hw }, (Vector3){ bx, h, hw }, net);
            DrawLine3D((Vector3){ x, h, -hw }, (Vector3){ bx, h, -hw }, net);
            DrawLine3D((Vector3){ x, h, hw }, (Vector3){ bx, h, hw }, net);
        }
    }
}

/* Planar projected shadow of the currently posed skinned model onto the grass.
 * Each pixel is darkened once, however many limbs or players overlap: by stencil on the back buffer,
 * and in the post target, which has none, by using up its otherwise unused alpha. `dist` is how far
 * off he looks through the lens. */
static void drawPlanarShadow(Model *mo, Vector3 pos, float yawDeg, float dist)
{
    if (!haveLit || gfxQuality == 0 || dist > renderCfg.planar_shadow_dist || (postActive && renderCfg.dynamic_player_shadows)) {
        DrawCylinder((Vector3){ pos.x, 0.02f, pos.z }, 0.48f, 0.48f, 0.004f, 14, (Color){ 0, 0, 0, 82 });
        DrawCylinder((Vector3){ pos.x, 0.021f, pos.z }, 0.30f, 0.30f, 0.004f, 14, (Color){ 0, 0, 0, 58 });
        return;
    }
    const float h = 0.03f;
    float lx = sunDir.x / sunDir.y, lz = sunDir.z / sunDir.y;
    Matrix S = { 1, -lx, 0, lx * h,
                 0, 0, 0, h,
                 0, -lz, 1, lz * h,
                 0, 0, 0, 1 };
    Matrix T = MatrixMultiply(MatrixMultiply(MatrixRotateY(yawDeg * DEG2RAD), MatrixTranslate(pos.x, pos.y, pos.z)), S);
    Shader keep = mo->materials[mo->meshMaterial[0]].shader;
    Color kc = mo->materials[mo->meshMaterial[0]].maps[MATERIAL_MAP_DIFFUSE].color;
    mo->materials[mo->meshMaterial[0]].shader = gpuSkin ? flatSkinShader : flatShader;
    if (postActive) {
        float sun = Clamp((weatherCfg.sun_color[0] + weatherCfg.sun_color[1] + weatherCfg.sun_color[2]) / 3.0f, 0.25f, 1.0f);
        mo->materials[mo->meshMaterial[0]].maps[MATERIAL_MAP_DIFFUSE].color =
            (Color){ (unsigned char)(38 * sun), (unsigned char)(56 * sun), (unsigned char)(28 * sun), 255 };
    } else mo->materials[mo->meshMaterial[0]].maps[MATERIAL_MAP_DIFFUSE].color = (Color){ 8, 18, 6, 150 };
    T = MatrixMultiply(mo->transform, T);
    if (gpuSkin) {
        int loc = flatSkinShader.locs[GF_LOC_BONES];
        Matrix *mats = NULL;
        int nb = 0;
#if RAYLIB_VERSION_MAJOR >= 6
        mats = model.boneMatrices;
        nb = (int)model.skeleton.boneCount;
#else
        if (mo->meshCount > 0) { mats = mo->meshes[0].boneMatrices; nb = mo->meshes[0].boneCount; }
#endif
        if (loc >= 0 && mats && nb > 0) {
            rlEnableShader(flatSkinShader.id);
            rlSetUniformMatrices(loc, mats, nb);
        }
    }
    rlDrawRenderBatchActive();
    rlDisableBackfaceCulling();
    /* stencil: each shadow pixel is darkened once, however many limbs/players overlap */
    if (postActive) {       /* picture -= shade x alpha, then alpha = 0 */
        rlSetBlendFactorsSeparate(RL_DST_ALPHA, RL_ONE, RL_ZERO, RL_ZERO, RL_FUNC_REVERSE_SUBTRACT, RL_FUNC_ADD);
        rlSetBlendMode(RL_BLEND_CUSTOM_SEPARATE);
    } else {
        glEnable(GL_STENCIL_TEST);
        glStencilFunc(GL_NOTEQUAL, 1, 0xFF);
        glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    }
    rlDisableDepthMask();
    for (int i = 0; i < mo->meshCount; i++) DrawMesh(mo->meshes[i], mo->materials[mo->meshMaterial[0]], T);
    rlEnableDepthMask();
    if (postActive) rlSetBlendMode(RL_BLEND_ALPHA);
    else glDisable(GL_STENCIL_TEST);
    rlEnableBackfaceCulling();
    mo->materials[mo->meshMaterial[0]].shader = keep;
    mo->materials[mo->meshMaterial[0]].maps[MATERIAL_MAP_DIFFUSE].color = kc;
}

static void drawBallLit(Vector3 p, Matrix rot, float scale)
{
    if (haveLit) {
        int role = 6;
        int pbr = renderCfg.pbr_detail;
        int hasNorm = haveBallNormal ? 1 : 0;
        int hasRough = haveBallRoughAo ? 1 : 0;
        LitLocs *L = &litLocs[0];
        if (L->materialRole >= 0) SetShaderValue(litShader, L->materialRole, &role, SHADER_UNIFORM_INT);
        if (L->pbrTier >= 0) SetShaderValue(litShader, L->pbrTier, &pbr, SHADER_UNIFORM_INT);
        if (L->hasNormalMap >= 0) SetShaderValue(litShader, L->hasNormalMap, &hasNorm, SHADER_UNIFORM_INT);
        if (L->hasRoughAoMap >= 0) SetShaderValue(litShader, L->hasRoughAoMap, &hasRough, SHADER_UNIFORM_INT);
        if (hasNorm) {
            int nslot = PBR_NORMAL_SLOT;
            rlEnableShader(litShader.id);
            rlSetUniform(L->normalMap, &nslot, SHADER_UNIFORM_INT, 1);
            rlActiveTextureSlot(PBR_NORMAL_SLOT);
            rlEnableTexture(ballNormalTex.id);
        }
        if (hasRough) {
            int rslot = PBR_ROUGH_AO_SLOT;
            rlEnableShader(litShader.id);
            rlSetUniform(L->roughAoMap, &rslot, SHADER_UNIFORM_INT, 1);
            rlActiveTextureSlot(PBR_ROUGH_AO_SLOT);
            rlEnableTexture(ballRoughAoTex.id);
        }
        if (hasNorm || hasRough) rlActiveTextureSlot(0);
        Matrix keepT = ballModel.transform;
        ballModel.transform = MatrixMultiply(keepT, rot);
        DrawModel(ballModel, p, scale, WHITE);
        ballModel.transform = keepT;
        resetCharacterShaderUniforms();
    } else {
        DrawSphere(p, BALL_R * scale, (Color){ 238, 232, 214, 255 });
    }
    /* shadow along the sun direction */
    float k = (p.y - 0.02f) / -sunDir.y;
    Vector3 s = { p.x + sunDir.x * k, 0.03f, p.z + sunDir.z * k };
    DrawCylinder(s, BALL_R * 0.9f * scale, BALL_R * 0.9f * scale, 0.004f, 10, (Color){ 0, 0, 0, 80 });
}

static void drawWeatherFX(Camera3D c, float time)
{
    if (weatherCfg.rain_intensity < 0.02f || (benchSkip & 3) == 3) return;
    int count = (renderCfg.tier >= GAA_RENDER_TIER_BROADCAST) ? 180 : 75;
    float areaX = 64.0f, areaZ = 48.0f;
    Color streak = { 205, 222, 240, 110 };
    Color splash = { 215, 230, 245, 70 };
    for (int i = 0; i < count; i++) {
        float rx = rnd01(i, 401) - 0.5f;
        float rz = rnd01(i, 402) - 0.5f;
        float phase = rnd01(i, 403);
        float fall = fmodf(time * 2.4f + phase, 1.0f);
        float x = c.target.x + rx * areaX - fall * 2.2f;
        float z = c.target.z + rz * areaZ;
        float y = 26.0f * (1.0f - fall);
        DrawLine3D((Vector3){ x, y, z }, (Vector3){ x + 0.28f, y + 1.45f, z + 0.06f }, streak);
        if (i % 5 == 0 && fall > 0.90f && fabsf(x) < HL && fabsf(z) < HW) {
            float rad = (fall - 0.90f) * 2.4f;
            DrawCircle3D((Vector3){ x, 0.03f, z }, rad, (Vector3){ 1, 0, 0 }, 90.0f, splash);
        }
    }
}
