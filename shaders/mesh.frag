// Surface shading for every solid object. Lit materials share one physically based model:
// GGX specular with Schlick Fresnel for two lights (the star and a coloured fill), plus a
// reflection of the surroundings. The surroundings are evaluated analytically in envColor():
// nebula glow, the star's halo and the lit discs of nearby planets in space, or the light
// bars, deck and open bay door inside the hangar.
layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec3 vLocal;
layout(location = 3) in vec3 vObjN;
layout(location = 4) in vec4 vColor;
layout(location = 5) in vec4 vParams;
layout(location = 6) in vec3 vObj;
layout(location = 7) flat in vec3 vAxX;
layout(location = 8) flat in vec3 vAxY;
layout(location = 9) flat in vec3 vAxZ;
layout(location = 10) flat in vec4 vPart;
layout(location = 11) flat in vec3 vScale;
layout(location = 0) out vec4 outColor;

const float PI = 3.14159265;

layout(set = 0, binding = 1) uniform sampler2DArray envA; // rgb colour multiplier / 1.3, a roughness
layout(set = 0, binding = 2) uniform sampler2DArray envB; // rg normal, b occlusion, a wear

layout(set = 0, binding = 3) uniform sampler2DArray detailA;
layout(set = 0, binding = 4) uniform sampler2DArray detailB;

struct Surf { vec3 albedo; float rough; vec3 n; float ao; float wear; };
// Triplanar mapping: the texture is projected along the three object axes and blended by the
// surface normal, so no mesh needs texture coordinates and the pattern sticks to the object.
// `n` is the object-space normal; the returned normal is object-space too.
Surf triplanar(sampler2DArray mapsA, sampler2DArray mapsB, vec3 p, vec3 n, float layer, float bump) {
  vec3 w = pow(abs(n), vec3(4.0));
  w /= w.x + w.y + w.z;
  vec4 a = texture(mapsA, vec3(p.zy, layer)) * w.x + texture(mapsA, vec3(p.xz, layer)) * w.y + texture(mapsA, vec3(p.xy, layer)) * w.z;
  vec4 bx = texture(mapsB, vec3(p.zy, layer)), by = texture(mapsB, vec3(p.xz, layer)), bz = texture(mapsB, vec3(p.xy, layer));
  vec4 b = bx * w.x + by * w.y + bz * w.z;
  vec2 tx = (bx.rg * 2.0 - 1.0) * bump, ty = (by.rg * 2.0 - 1.0) * bump, tz = (bz.rg * 2.0 - 1.0) * bump;
  Surf s;
  s.albedo = a.rgb * 1.3;
  s.rough = a.a;
  s.ao = b.b;
  s.wear = b.a;
  s.n = normalize(vec3(n.x, tx.y + n.y, tx.x + n.z) * w.x + vec3(ty.x + n.x, n.y, ty.y + n.z) * w.y + vec3(tz.x + n.x, tz.y + n.y, n.z) * w.z);
  return s;
}
#define TO_WORLD(v) normalize(vAxX * (v).x + vAxY * (v).y + vAxZ * (v).z)

vec3 envColor(vec3 d, float rough) {
  vec3 L = normalize(G.sunDir.xyz);
  if (G.ambient.w > 0.5) { // ---- station hangar
    vec3 col;
    if (d.y > 0.0) { // ceiling with rows of light bars
      vec2 p = d.xz / max(d.y, 0.04);
      float stripe = abs(fract(p.x * 0.5) - 0.5);
      float width = 0.065 + 0.23 * rough;
      float bar = (1.0 - smoothstep(width * 0.18, width, stripe)) * (0.065 / width);
      float seg = smoothstep(0.47, 0.40, abs(fract(p.y * 0.22) - 0.5));
      float fade = 1.0 / (1.0 + 0.05 * dot(p, p));
      float beam = bar * seg * fade;
      // A rough surface reflects a little of the whole ceiling rather than a crisp bar.
      beam = mix(beam, 0.032, smoothstep(0.27, 0.88, rough));
      col = vec3(0.07, 0.08, 0.095) + vec3(1.0, 0.96, 0.9) * 4.0 * beam;
    } else { // deck
      col = vec3(0.11, 0.115, 0.125) * (0.5 + 0.8 * -d.y) + vec3(0.25, 0.14, 0.03) * 0.25 * smoothstep(0.2, 0.9, -d.y);
    }
    float horizon = pow(1.0 - abs(d.y), 5.0);
    float az = atan(d.z, d.x);
    float strips = smoothstep(0.10 + 0.25 * rough, 0.02, abs(fract(az * 9.0 / 6.2832) - 0.5) - 0.03);
    col += vec3(0.2, 0.6, 0.9) * 0.9 * horizon * strips * (1.0 - 0.5 * rough);
    col += vec3(0.16, 0.18, 0.21) * horizon;
    // the open bay door (towards -Z) lets in cold light from space
    float door = smoothstep(0.55, 0.92, -d.z) * smoothstep(-0.25, 0.05, d.y) * smoothstep(0.75, 0.3, d.y);
    col += vec3(0.2, 0.5, 1.0) * 0.9 * door;
    return col;
  }
  // ---- open space
  float n = fbm3(d * G.nebParams.y * 0.7 + G.camFwd.w * 13.0);
  vec3 col = mix(G.nebA.rgb, G.nebB.rgb, smoothstep(0.3, 0.7, n)) * (0.2 + 1.3 * n) * (0.5 + G.nebParams.x);
  col += G.fog.rgb * 2.0 + G.ambient.rgb * 0.8;
  float cs = max(dot(d, L), 0.0);
  float haloPower = mix(40.0, 7.0, rough * rough);
  col += G.sunColor.rgb * (pow(cs, haloPower) * mix(1.2, 0.22, rough) + pow(cs, 4.0) * 0.12);
  int count = int(G.misc.x + 0.5);
  for (int i = 0; i < count; ++i) {
    vec3 pd = G.planetPos[i].xyz - vWorld;
    float R = G.planetPos[i].w;
    float b = dot(pd, d);
    float h = R * R - (dot(pd, pd) - b * b);
    if (b > 0.0 && h > 0.0) {
      vec3 pn = (d * (b - sqrt(h)) - pd) / R;
      float lit = smoothstep(-0.1, 0.45, dot(pn, L));
      vec3 pc = mix(G.planetColA[i].rgb, G.planetColB[i].rgb, 0.5) * G.sunColor.rgb * lit * 1.1;
      pc += G.planetColB[i].rgb * step(2.5, G.planetColA[i].w) * step(G.planetColA[i].w, 3.5) * 0.5; // lava glow
      float edge = smoothstep(0.0, R * R * (0.02 + 0.3 * rough), h);
      col = mix(col, pc, edge);
    }
  }
  return col;
}

// 1 while a pattern of the given spatial frequency (cycles per metre) is resolvable, 0 once it is finer than a pixel
float resolvable(float freq) { return clamp(0.35 / (length(fwidth(vLocal)) * freq + 1e-5), 0.0, 1.0); }

float ggxD(float ndh, float a) {
  float a2 = a * a;
  float d = ndh * ndh * (a2 - 1.0) + 1.0;
  return a2 / (PI * d * d);
}
float smithV(float ndl, float ndv, float a) {
  float k = a * 0.5;
  return 0.25 / ((ndl * (1.0 - k) + k) * (ndv * (1.0 - k) + k));
}
vec3 shadeLight(vec3 N, vec3 V, vec3 Ld, vec3 radiance, vec3 diffuse, vec3 F0, float rough) {
  float ndl = dot(N, Ld);
  if (ndl <= 0.0) return vec3(0.0);
  vec3 H = normalize(Ld + V);
  float ndv = max(dot(N, V), 1e-3), ndh = max(dot(N, H), 0.0), vdh = max(dot(V, H), 0.0);
  float a = max(rough * rough, 0.004);
  vec3 F = F0 + (1.0 - F0) * pow(1.0 - vdh, 5.0);
  vec3 spec = F * min(ggxD(ndh, a) * smithV(ndl, ndv, a), 40.0);
  return (diffuse + spec) * radiance * ndl;
}

// Seven-segment service number. The breaks in the strokes read as stencil bridges.
float decalBox(vec2 p, vec2 extent, float aa) {
  vec2 d = abs(p) - extent;
  return 1.0 - smoothstep(-aa, aa, max(d.x, d.y));
}
float stencilDigit(vec2 p, int segments, float aa) {
  float mark = 0.0;
  for (int i = 0; i < 7; ++i) {
    if ((segments & (1 << i)) == 0) continue;
    vec2 center;
    vec2 extent;
    if (i < 3) {
      center = vec2(0.0, float(i - 1) * 0.24);
      extent = vec2(0.084, 0.026);
    } else {
      center = vec2(i < 5 ? -0.107 : 0.107, (i % 2 == 1 ? -1.0 : 1.0) * 0.12);
      extent = vec2(0.026, 0.082);
    }
    mark = max(mark, decalBox(p - center, extent, aa));
  }
  return mark;
}

void main() {
  int mat = int(vParams.x + 0.5);
  float dmg = vParams.y;
  float seed = vParams.z;
  float time = G.camPos.w;
  vec3 N = normalize(vNormal);
  if (!gl_FrontFacing) N = -N;
  vec3 toCam = G.camPos.xyz - vWorld;
  float dist = length(toCam);
  vec3 V = toCam / max(dist, 1e-4);
  vec3 L = normalize(G.sunDir.xyz);

  // ---- additive materials
  if (mat == 6) { // shield bubble
    float fr = pow(1.0 - abs(dot(N, V)), 2.2);
    vec3 p = vObj * 22.0;
    float pat = 0.55 + 0.45 * sin(p.x + time * 5.0) * sin(p.y - time * 3.0) * sin(p.z);
    outColor = vec4(vColor.rgb * (fr * fr * 0.55 + 0.008) * pat * vParams.w, 1.0);
    return;
  }
  if (mat == 7) { // ---- engine exhaust: a volume of glowing plasma, ray-marched inside its bounding cylinder
    if (!gl_FrontFacing) discard;
    vec3 centre = vWorld - (vAxX * vLocal.x + vAxY * vLocal.y + vAxZ * vLocal.z);
    vec3 rel = G.camPos.xyz - centre;
    vec3 ro = vec3(dot(rel, vAxX), dot(rel, vAxY), dot(rel, vAxZ)) / vScale; // camera and view ray in the cylinder's unit space
    vec3 rd = vec3(dot(-V, vAxX), dot(-V, vAxY), dot(-V, vAxZ)) / vScale;
    float qa = dot(rd.xy, rd.xy), qb = dot(ro.xy, rd.xy), qc = dot(ro.xy, ro.xy) - 0.25;
    float tExit = 1e9;
    if (qa > 1e-9) tExit = (-qb + sqrt(max(qb * qb - qa * qc, 0.0))) / qa;
    if (abs(rd.z) > 1e-9) tExit = min(tExit, max((-0.5 - ro.z) / rd.z, (0.5 - ro.z) / rd.z));
    float span = tExit - dist; // metres of plume along this ray
    if (span <= 0.0) discard;
    const int STEPS = 24;
    float dt = span / float(STEPS);
    float jitter = hash21(gl_FragCoord.xy + floor(time * 60.0) * 7.0);
    float re = dmg; // nozzle exit radius as a fraction of the bound's radius
    vec3 ion = vColor.rgb, hot = vec3(1.0, 0.97, 0.93), tail = ion * vec3(0.55, 0.4, 1.3) + vec3(0.06, 0.0, 0.14);
    vec3 acc = vec3(0.0);
    for (int i = 0; i < STEPS; ++i) {
      vec3 q = ro + rd * (dist + (float(i) + jitter) * dt);
      float a = q.z + 0.5;          // 0 at the nozzle, 1 at the tail
      float r = length(q.xy) * 2.0; // 0 on the axis, 1 at the bound
      // dense core, pinched and brightened at standing shock diamonds
      float knots = pow(0.5 + 0.5 * cos(a * 6.2832 * 6.5 + 0.9), 3.0) * exp(-a * 5.0);
      float rc = re * (0.62 - 0.4 * a) * (1.0 - 0.28 * knots);
      float core = exp(-r * r / (rc * rc)) * exp(-a * 3.4) * (1.0 + 2.4 * knots);
      // mantle: gas spreading into vacuum, thinning as it widens
      float rm = re * (0.95 + 2.3 * a);
      float turb = noise3(vec3(q.xy * 7.0 / rm, a * 13.0 - time * 17.0 + seed * 7.0));
      float mantle = exp(-r * r / (rm * rm)) * exp(-a * 5.0) * (re * re / (rm * rm)) * 3.2 * (0.5 + turb);
      float fade = smoothstep(0.0, 0.025, a) * smoothstep(1.0, 0.8, a) * smoothstep(1.0, 0.85, r);
      acc += (mix(ion, hot, clamp(core, 0.0, 1.0)) * core * 1.6 + mix(ion, tail, smoothstep(0.05, 0.6, a)) * mantle * 0.6) * fade;
    }
    float flick = 0.93 + 0.07 * sin(time * 63.0 + seed * 40.0) * sin(time * 17.0 + seed * 11.0);
    vec3 lightOut = acc * dt * vParams.w * flick * 1.5;
    outColor = vec4(1.0 - exp(-lightOut), 1.0); // soft shoulder: the core saturates to white instead of clipping
    return;
  }
  if (mat == 8) { // atmosphere-retention field across the bay door
    vec2 q = vObj.xy;
    float edge = pow(max(abs(q.x), abs(q.y)) * 2.0, 6.0);
    float scan = 0.5 + 0.5 * sin(q.y * 260.0 - time * 2.0);
    float sweep = pow(0.5 + 0.5 * sin(q.y * 9.0 + time * 0.9), 14.0);
    float hex = 0.6 + 0.4 * noise3(vec3(q * 34.0, time * 0.4));
    outColor = vec4(vColor.rgb * (0.006 + 0.012 * scan * hex + 0.22 * edge + 0.05 * sweep) * vParams.w, 1.0);
    return;
  }

  vec3 albedo = vColor.rgb;
  vec3 emissive = vec3(0.0);
  float selfLit = vColor.a;
  float metal = 0.0, rough = 0.6, F0d = 0.04, envOcc = 1.0;
  float reflectionStrength = 1.0;

  // planar texture coordinates and the matching tangent frame
  vec3 an = abs(normalize(vObjN));
  vec3 lp = vLocal;
  vec2 tuv; vec3 U, W;
  if (an.x > an.y && an.x > an.z) { tuv = lp.yz; U = vAxY; W = vAxZ; }
  else if (an.y > an.z) { tuv = lp.xz; U = vAxX; W = vAxZ; }
  else { tuv = lp.xy; U = vAxX; W = vAxY; }
  float lod = clamp(1.0 - dist / 260.0, 0.0, 1.0);

  vec3 nObj = normalize(vec3(dot(N, vAxX), dot(N, vAxY), dot(N, vAxZ)));

  int surfaceFlags = int(vPart.w);
  bool sharedMapping = (surfaceFlags & 1) != 0;
  bool kestrelFinish = (surfaceFlags & 2) != 0;
  bool weaponFinish = mat == 15 || mat == 16 || mat == 17;
  float shipLayer = weaponFinish ? 1.0 : 0.0;
  if (mat == 0 || mat == 12 || mat == 14 || mat == 15 || mat == 17) { // painted hull, with exposed substrate at chips and scuffs
    vec3 point = sharedMapping ? vLocal + vPart.xyz : vLocal;
    vec3 tp = point / (weaponFinish ? 1.5 : 6.0);
    if (!sharedMapping) tp += floor(seed * 8.0) * 0.37;
    Surf s = triplanar(detailA, detailB, tp, nObj, shipLayer, 1.0);
    Surf d = triplanar(detailA, detailB, tp * 3.3 + 0.31, nObj, shipLayer, 0.48);
    float lum = dot(albedo, vec3(0.333));
    float bare = 1.0 - smoothstep(0.065, 0.13, lum);
    // Oxidation is concentrated at rough, reddish patches in the surface map.
    float oxide = smoothstep(0.24, 0.50, s.albedo.r - s.albedo.b)
                * smoothstep(0.64, 0.84, s.rough) * smoothstep(0.26, 0.56, s.wear);
    if (weaponFinish) oxide = 0.0;
    float wear = max(s.wear, d.wear * 0.8);
    float worn = smoothstep(0.19, 0.65, wear);
    float coat = (1.0 - bare) * (1.0 - worn);
    if (mat == 12) {
      vec2 p = vObj.xz;
      float aa = max(length(fwidth(p)) * 0.54, 0.002);
      p.y -= p.x * 0.28 * (vLocal.x + vPart.x < 0.0 ? -1.0 : 1.0);
      p.x *= 0.84;
      float serial = max(stencilDigit(p + vec2(0.17, 0.03), 125, aa),
                         stencilDigit(p + vec2(-0.15, 0.03), 119, aa));
      serial *= smoothstep(0.50, 0.85, nObj.y);
      float band = decalBox(p - vec2(0, 0.34), vec2(0.38, 0.045), aa);
      float stripe = fract((p.x + p.y * 0.85) * 10.0);
      band *= smoothstep(0.20, 0.20 + aa * 10.0, stripe)
            * (1.0 - smoothstep(0.69, 0.69 + aa * 10.0, stripe));
      band *= smoothstep(0.50, 0.85, nObj.y);
      float decalWear = (1.0 - worn) * (1.0 - 0.75 * oxide);
      albedo = mix(albedo, vec3(0.84, 0.81, 0.67), serial * decalWear);
      albedo = mix(albedo, vec3(0.75, 0.42, 0.065), band * decalWear);
      coat = max(coat, max(serial, band) * decalWear);
    }
    // Machined hatches carry their own gasket line and intermittent scuffs at the lip.
    float lip = 0.0, gasket = 0.0;
    if (mat == 14 || mat == 17) {
      vec2 q = abs(vObj.xz);
      float edge = max(max(q.x, q.y), (q.x + q.y) / 1.68);
      float aa = max(fwidth(edge), 0.004);
      float face = smoothstep(0.25, 0.9, nObj.y);
      gasket = (1.0 - smoothstep(0.008, 0.008 + aa, abs(edge - 0.35))) * face;
      float scuff = noise3(vLocal * vec3(19.0, 19.0, 9.0) + seed * 4.0);
      lip = smoothstep(0.383, 0.383 + aa, edge) * smoothstep(0.35, 0.72, scuff) * face;
      coat *= 1.0 - lip;
    }
    vec3 under = mix(vec3(0.28, 0.31, 0.34), albedo * 1.45 + 0.025, bare);
    vec3 surfaceColor = s.albedo * mix(vec3(1.0), d.albedo, 0.42);
    if (kestrelFinish && !weaponFinish) {
      // Lift neutral grime selectively, leaving recessed seams and colored marks intact.
      float neutral = 1.0 - smoothstep(0.07, 0.24, s.albedo.r - s.albedo.b);
      float exposed = smoothstep(0.58, 0.92, s.ao * d.ao);
      surfaceColor = mix(surfaceColor, max(surfaceColor, vec3(0.97)), 0.68 * neutral * exposed);
    }
    albedo = mix(under, albedo, coat) * surfaceColor;
    albedo = mix(albedo, vec3(0.075, 0.036, 0.020), oxide * 0.72) * mix(1.0, s.ao * d.ao, 0.53);
    metal = mix(0.82, 0.055, coat) * vParams.w * (1.0 - oxide * 0.93);
    albedo *= 1.0 - gasket * 0.72;
    rough = mix(0.48 + 0.29 * s.rough, 0.67 + 0.26 * s.rough, coat) + (d.rough - 0.4) * 0.14;
    rough = mix(rough, 0.91, oxide);
    rough = mix(rough, 0.47, max(lip, worn * 0.6) * 0.7);
    N = TO_WORLD(normalize(s.n + (d.n - nObj)));
    envOcc = s.ao * mix(1.0, d.ao, 0.6);
    F0d = 0.034;
    reflectionStrength = mix(0.74, 0.55, coat);
    if (kestrelFinish) {
      rough -= 0.045 * (1.0 - coat) * (1.0 - oxide);
      reflectionStrength += 0.045 * (1.0 - coat);
    }
  } else if (mat == 13 || mat == 16) { // brushed alloy on exposed service hardware
    float frequency = weaponFinish ? (1.0 / 1.5) : 2.7;
    Surf s = triplanar(detailA, detailB, vLocal * frequency + seed * 4.0, nObj, shipLayer, weaponFinish ? 0.82 : 0.33);
    float grain = mix(0.5, noise3(vLocal * vec3(78.0, 91.0, 8.0)), resolvable(80.0));
    albedo = albedo * 1.8 * s.albedo * (0.91 + grain * 0.16);
    metal = 0.96;
    rough = (weaponFinish ? 0.41 : 0.46) + 0.35 * s.rough + 0.055 * (grain - 0.5);
    reflectionStrength = 0.68;
    if (kestrelFinish) { rough -= 0.055; reflectionStrength += 0.045; }
    N = TO_WORLD(s.n);
    envOcc = s.ao;
  } else if (mat == 11) { // ---- engine intake or nozzle: heat-stained metal outside, soot and glow inside
    float heat = vParams.w;                    // 1 for a nozzle, 0 for an intake
    float zrel = vObj.z + 0.5;                 // 0 at the front, 1 at the exit
    bool inner = dot(nObj.xy, vObj.xy) < -0.02;
    float petal = abs(fract(atan(vObj.y, vObj.x) * 18.0 / 6.2832) - 0.5);
    float seam = smoothstep(0.455, 0.5, petal) * smoothstep(0.2, 0.3, zrel) * heat; // overlapping nozzle petals
    Surf s = triplanar(envA, envB, vLocal * 0.8 + seed, nObj, 2.0, 0.5);
    vec3 base = mix(albedo * 1.5, vec3(0.34, 0.33, 0.32), heat) * s.albedo;
    vec3 tint = mix(vec3(1.0), vec3(1.2, 0.95, 0.6), smoothstep(0.22, 0.48, zrel)); // titanium oxide colours: straw,
    tint = mix(tint, vec3(0.8, 0.55, 0.95), smoothstep(0.5, 0.72, zrel));           // purple,
    tint = mix(tint, vec3(0.42, 0.6, 1.1), smoothstep(0.72, 0.96, zrel));           // then blue at the hot end
    base *= mix(vec3(1.0), tint, heat * 0.85) * (1.0 - 0.65 * seam);
    metal = 1.0;
    rough = 0.49 + 0.28 * s.rough - (kestrelFinish ? 0.040 : 0.0);
    reflectionStrength = 0.72;
    N = TO_WORLD(s.n);
    envOcc = s.ao;
    if (inner) {
      base *= mix(0.3, 0.1, heat);
      metal = 0.3;
      rough = 0.85;
      envOcc = 0.12;
      float deep = 1.0 - zrel, glow = vColor.a * heat;
      emissive += (vec3(1.0, 0.42, 0.1) * (0.2 + deep) + vec3(0.65, 0.8, 1.0) * deep * deep * 1.6) * glow * 1.8;
    }
    albedo = base;
    selfLit = 0.0;
  } else if (mat == 10) { // ---- station structure: plated, bolted, scuffed
    Surf s = triplanar(envA, envB, vLocal / 4.0 + floor(seed * 16.0) * 0.21, nObj, 2.0, 1.0);
    albedo *= s.albedo;
    if (G.ambient.w > 0.5) albedo *= 0.75 + 0.25 * smoothstep(0.0, 2.5, vWorld.y); // station walls are dirtier near the deck
    metal = vParams.w;
    rough = s.rough + 0.2 - 0.35 * metal;
    N = TO_WORLD(s.n);
    envOcc = s.ao;
  } else if (mat == 9) { // ---- corrugated, painted cargo container
    bool zFace = !(an.x > an.y && an.x > an.z) && !(an.y > an.z);
    float ribs = sin((zFace ? tuv.x : tuv.y) * 9.0);
    N = normalize(N + (zFace ? U : W) * ribs * 0.45 * lod);
    float wear = fbm3(vLocal * 1.3 + seed * 7.0);
    float chips = smoothstep(0.6, 0.75, fbm3(vLocal * 4.0 + seed * 3.0));
    albedo *= 0.75 + 0.35 * wear;
    float grease = smoothstep(0.52, 0.79, noise3(vLocal * vec3(3.7, 1.2, 7.3) + seed * 11.0)) * chips;
    albedo = mix(albedo, vec3(0.12, 0.105, 0.084), chips * 0.60);
    albedo *= 1.0 - 0.31 * grease;
    albedo *= 0.8 + 0.2 * ribs;
    float band = smoothstep(0.03, 0.0, abs(vObj.y - 0.18) - 0.07); // id stripe
    albedo = mix(albedo, vec3(0.85), band * 0.6 * (1.0 - chips));
    Surf s = triplanar(envA, envB, vLocal / 4.0 + seed * 3.0, nObj, 2.0, 0.0);
    albedo *= s.albedo;
    metal = 0.15 + 0.6 * chips;
    rough = 0.60 + 0.14 * wear + 0.24 * s.rough - 0.18 * grease;
    reflectionStrength = 0.66;
  } else if (mat == 1) { // ---- rock: the texture at two scales, so both mountains and pebbles have detail
    vec3 q = vObj * 2.3 + seed * 31.0;
    Surf a = triplanar(envA, envB, q, nObj, 0.0, 1.0);
    Surf b = triplanar(envA, envB, q * 5.3 + 0.37, nObj, 0.0, 0.8);
    float tone = fbm3(vObj * 2.0 + seed * 9.0);
    albedo *= a.albedo * (0.5 + 0.75 * dot(b.albedo, vec3(0.333))) * (0.6 + 0.7 * tone);
    albedo = mix(albedo, albedo * vec3(1.18, 0.96, 0.8), smoothstep(0.4, 0.7, tone));
    N = TO_WORLD(normalize(a.n + b.n - nObj));
    float crack = (1.0 - smoothstep(0.0, 0.03 + 0.03 * dmg, abs(fbm3(vObj * 4.5 + seed * 17.0) - 0.5))) * clamp(dmg * 2.2, 0.0, 1.0);
    albedo *= 1.0 - 0.85 * crack;
    rough = a.rough; F0d = 0.03; envOcc = 0.4 * a.ao * b.ao * (1.0 - crack);
  } else if (mat == 2) { // ---- canopy glass
    albedo = vColor.rgb * 0.12;
    rough = 0.19; F0d = 0.075;
  } else if (mat == 4) { // ---- ice: clear blue where bare, white where frosted, split by fracture lines
    Surf s = triplanar(envA, envB, vObj * 2.6 + seed * 31.0, nObj, 1.0, 1.0);
    albedo = mix(albedo * 0.5, vec3(0.92, 0.97, 1.0), s.wear) * s.albedo;
    N = TO_WORLD(s.n);
    float fault = abs(fbm3(vObj * 4.5 + seed * 17.0) - 0.5);
    float crack = 1.0 - smoothstep(0.006, 0.018 + 0.025 * dmg + fwidth(fault), fault);
    float layers = smoothstep(0.72, 0.96, sin((vObj.y + vObj.z * 0.38
        + fbm3(vObj * 3.0 + seed * 13.0) * 0.12) * 76.0));
    albedo = mix(albedo, vec3(0.58, 0.78, 0.92), layers * s.wear * 0.35);
    albedo *= 1.0 - (0.30 + 0.32 * dmg) * crack;
    rough = mix(0.22, 0.82, s.wear); F0d = 0.06; envOcc = s.ao;
  } else if (mat == 5) { // ---- hangar deck plating
    vec2 w = vWorld.xz;
    vec2 uv = clamp((w + vec2(50.0, 90.0)) / vec2(100.0, 140.0), vec2(0.001), vec2(0.999));
    vec4 fa = texture(detailA, vec3(uv, 2.0)), fb = texture(detailB, vec3(uv, 2.0));
    float wear = fb.a;
    albedo *= fa.rgb * 1.3;
    float r = length(w);
    // hazard ring around the service pad
    float ring = smoothstep(0.0, 0.15, r - 15.2) * smoothstep(0.0, 0.15, 16.6 - r);
    float stripes = step(0.5, fract(atan(w.y, w.x) * 28.0 / 6.2832));
    vec3 hazard = mix(vec3(0.03), vec3(0.95, 0.68, 0.05), stripes);
    float worn = smoothstep(0.35, 0.6, wear);
    albedo = mix(albedo, hazard * (0.7 + 0.3 * worn), ring * 0.92);
    // taxi lanes
    float lane = smoothstep(0.22, 0.14, abs(abs(w.x) - 27.0)) * step(0.25, fract(w.y * 0.08));
    albedo = mix(albedo, vec3(0.8), lane * 0.7 * worn);
    float lamp = smoothstep(0.32, 0.2, length(vec2(abs(w.x) - 29.0, (fract(w.y * 0.125) - 0.5) * 8.0)));
    emissive += vec3(0.1, 0.7, 1.0) * lamp * 2.5;
    // Broad contact shadow under the ship, independent of the baked wear.
    float contact = smoothstep(0.18, 1.13, length(w * vec2(0.12, 0.09)));
    albedo *= mix(0.49, 1.0, contact);
    N = normalize(N + vec3(fb.r * 2.0 - 1.0, 0.0, fb.g * 2.0 - 1.0) * step(0.9, N.y));
    metal = 0.24;
    rough = fa.a;
    reflectionStrength = 0.60;
    envOcc = mix(0.35, 1.0, smoothstep(0.3, 1.3, length(w * vec2(0.085, 0.07)))) * fb.b;
  } else if (mat == 19) { // black service tiles inside the painted safety ring
    vec2 w = vWorld.xz;
    vec2 uv = w * 0.25;
    vec4 tile = texture(envA, vec3(uv, 2.0));
    vec4 detail = texture(envB, vec3(uv, 2.0));
    vec2 deckUV = (w + vec2(50.0, 90.0)) / vec2(100.0, 140.0);
    vec4 weather = texture(detailA, vec3(deckUV, 2.0));
    float contact = smoothstep(0.18, 1.13, length(w * vec2(0.12, 0.09)));
    albedo *= tile.rgb * 1.3 * mix(vec3(0.54), weather.rgb * 1.45, 0.54) * mix(0.48, 1.0, contact);
    N = normalize(N + vec3(detail.r * 2.0 - 1.0, 0.0, detail.g * 2.0 - 1.0) * smoothstep(0.5, 0.95, N.y));
    metal = 0.44;
    rough = mix(0.53, 0.83, tile.a) - 0.12 * (1.0 - weather.a);
    reflectionStrength = 0.74;
    envOcc = detail.b * mix(0.47, 1.0, contact);
  } else if (mat == 18) { // four unique hangar walls in a 2x2 atlas
    bool sideWall = abs(N.x) > abs(N.z);
    float u = sideWall ? (vWorld.z + 72.0) / 120.0 : vWorld.x / 98.0 + 0.5;
    vec2 quadrant = sideWall ? vec2(N.x < 0.0 ? 1.0 : 0.0, 0.0)
                             : vec2(N.z < 0.0 ? 1.0 : 0.0, 1.0);
    vec2 uv = (clamp(vec2(u, vWorld.y / 38.0), vec2(0.004), vec2(0.996)) + quadrant) * 0.5;
    vec4 wa = texture(detailA, vec3(uv, 3.0)), wb = texture(detailB, vec3(uv, 3.0));
    vec2 bump = wb.rg * 2.0 - 1.0;
    N = normalize(N + (sideWall ? vec3(0.0, bump.y, bump.x) : vec3(bump.x, bump.y, 0.0)));
    albedo *= wa.rgb * 1.3;
    metal = vParams.w;
    rough = wa.a;
    envOcc = wb.b;
    reflectionStrength = 0.65;
  }

  if (mat == 3) { // self-lit
    vec3 c = albedo * (0.35 + vColor.a);
    c = mix(G.fog.rgb, c, exp(-dist * G.fog.w));
    outColor = vec4(finalize(tonemap(c)), 1.0);
    return;
  }

  // ---- battle damage: scorch marks eat across the surface as damage rises
  if (dmg > 0.01 && mat != 1 && mat != 4) {
    float bres = resolvable(6.4);
    float n = mix(0.5, fbm3(vLocal * 1.6 + seed * 13.0), bres);
    float burn = smoothstep(n - 0.12, n + 0.06, dmg * 1.15);
    albedo = mix(albedo, vec3(0.025, 0.022, 0.02), burn * 0.92);
    metal *= 1.0 - 0.9 * burn;
    rough = mix(rough, 0.9, burn);
    envOcc *= 1.0 - 0.8 * burn;
    float edge = smoothstep(0.10, 0.0, abs(n - dmg * 1.15 + 0.03));
    float flick = 0.6 + 0.4 * sin(time * 6.0 + seed * 50.0 + n * 30.0);
    emissive += vec3(1.0, 0.33, 0.05) * edge * smoothstep(0.3, 0.9, dmg) * flick * 1.6 * bres;
  }

  rough = clamp(rough, 0.05, 1.0);
  vec3 F0 = mix(vec3(F0d), albedo, metal);
  vec3 diffuse = albedo * (1.0 - metal);
  float ndv = max(dot(N, V), 1e-3);

  // key light: the local star (or the bay floodlights)
  vec3 sun = G.sunColor.rgb * G.sunColor.w * 0.5;
  vec3 col = shadeLight(N, V, L, sun, diffuse, F0, rough);
  // fill light: nebula glow from the far side
  vec3 fillDir = normalize(-L + vec3(0.0, 0.45, 0.0) + G.camRight.xyz * 0.35);
  vec3 fill = (G.nebA.rgb + G.nebB.rgb) * 0.55 + G.ambient.rgb * 1.5;
  col += shadeLight(N, V, fillDir, fill, diffuse, F0, min(rough + 0.1, 1.0));

  // surroundings: diffuse ambient plus the mirrored environment
  vec3 amb = G.ambient.rgb * (0.65 + 0.35 * N.y);
  col += diffuse * amb;
  vec3 Rv = reflect(-V, N);
  vec4 r4 = rough * vec4(-1.0, -0.0275, -0.572, 0.022) + vec4(1.0, 0.0425, 1.04, -0.04);
  float a004 = min(r4.x * r4.x, exp2(-9.28 * ndv)) * r4.x + r4.y;
  vec2 AB = vec2(-1.04, 1.04) * a004 + r4.zw;
  col += envColor(Rv, rough) * (F0 * AB.x + AB.y) * envOcc * reflectionStrength;

  col += emissive + albedo * selfLit;
  col = mix(G.fog.rgb, col, exp(-dist * G.fog.w));
  outColor = vec4(finalize(tonemap(col)), 1.0);
}
