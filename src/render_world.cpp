#include "render_world.h"
#include <cstring>

namespace {
void set4(float* d, const Vec3& v, float w) { d[0] = v.x; d[1] = v.y; d[2] = v.z; d[3] = w; }

void addParticle(FrameData& fd, const Vec3& pos, float size, const float* rgba, const Vec3& axis, int kind) {
  ParticleData p;
  p.pos[0] = pos.x; p.pos[1] = pos.y; p.pos[2] = pos.z; p.size = size;
  std::memcpy(p.color, rgba, sizeof(float) * 4);
  p.axis[0] = axis.x; p.axis[1] = axis.y; p.axis[2] = axis.z; p.kind = (float)kind;
  fd.particles.push_back(p);
}
void addGlow(FrameData& fd, const Vec3& pos, float size, const Vec3& c, const Vec3& axis = Vec3(0, 0, 0), int kind = 0) {
  float rgba[4] = {c.x, c.y, c.z, 0};
  addParticle(fd, pos, size, rgba, axis, kind);
}
} // namespace

void addInstance(FrameData& fd, bool additive, int mesh, const Mat4& m, Vec3 color, float emissive, int material, float damage, float seed, float intensity,
                 Vec3 local, float surfaceFlags) {
  InstanceData d;
  std::memcpy(d.model, m.m, sizeof(d.model));
  d.color[0] = color.x; d.color[1] = color.y; d.color[2] = color.z; d.color[3] = emissive;
  d.params[0] = (float)material; d.params[1] = damage; d.params[2] = seed; d.params[3] = intensity;
  d.local[0] = local.x; d.local[1] = local.y; d.local[2] = local.z; d.local[3] = surfaceFlags;
  (additive ? fd.additive : fd.opaque)[mesh].push_back(d);
}

void renderEnvironment(FrameData& fd, const Sector& s, const Camera& cam, float time, bool hangar) {
  GlobalUBO& u = fd.ubo;
  std::memset(&u, 0, sizeof(u));
  std::memcpy(u.viewProj, cam.viewProj.m, sizeof(u.viewProj));
  float tanY = std::tan(cam.fovY * 0.5f);
  set4(u.camPos, cam.pos, time);
  set4(u.camRight, cam.right, tanY * cam.aspect);
  set4(u.camUp, cam.up, tanY);
  set4(u.camFwd, cam.fwd, s.skySeed);
  set4(u.sunDir, s.sunDir, s.sunSize);
  set4(u.skySun, s.sunDir, 0.0f);
  set4(u.sunColor, s.sunColor, s.sunIntensity);
  set4(u.ambient, s.ambient, 0.0f);
  set4(u.fog, s.fogColor, s.fogDensity);
  set4(u.nebA, s.nebA, 0); set4(u.nebB, s.nebB, 0); set4(u.nebC, s.nebC, 0);
  u.nebParams[0] = s.nebDensity; u.nebParams[1] = s.nebScale;
  // far planets first so nearer ones draw over them
  std::vector<const Planet*> order;
  for (auto& p : s.planets) order.push_back(&p);
  std::sort(order.begin(), order.end(), [&](const Planet* a, const Planet* b) { return length2(a->pos - cam.pos) > length2(b->pos - cam.pos); });
  int n = std::min((int)order.size(), 4);
  for (int i = 0; i < n; ++i) {
    const Planet& p = *order[i];
    set4(u.planetPos[i], p.pos, p.radius);
    set4(u.planetColA[i], p.colA, (float)p.type);
    set4(u.planetColB[i], p.colB, p.atmo);
    u.planetParams[i][0] = p.ring ? 1.0f : 0.0f; u.planetParams[i][1] = p.tiltX; u.planetParams[i][2] = p.tiltZ; u.planetParams[i][3] = p.seed;
  }
  u.misc[0] = (float)n;
  u.misc[1] = s.exposure;
  if (hangar) { // inside the station: floodlights instead of the star; the sky is only seen through the bay door
    set4(u.sunDir, normalize(Vec3(0.25f, 0.9f, 0.4f)), s.sunSize);
    set4(u.sunColor, Vec3(1.0f, 0.97f, 0.92f), 2.0f);
    set4(u.ambient, Vec3(0.085f, 0.095f, 0.115f), 1.0f);
    set4(u.fog, Vec3(0.035f, 0.045f, 0.06f), 0.0022f);
    set4(u.nebA, lerpv(s.nebA, Vec3(0.10f, 0.22f, 0.34f), 0.75f), 0);
    set4(u.nebB, lerpv(s.nebB, Vec3(0.06f, 0.14f, 0.26f), 0.75f), 0);
    u.misc[1] = 1.0f;
  }
}

// =====================================================================================
// The station hangar. Everything is assembled from primitives each frame; the robots
// are animated from the clock alone, so there is no state to keep.
// =====================================================================================
void renderHangar(FrameData& fd, const Ship& ship, const Ship* parked, float time) {
  Rng r(77);
  const Quat I;
  const Quat up = axisAngle(Vec3(1, 0, 0), PI * 0.5f);   // turns a Z-axis cylinder upright
  const Quat side = axisAngle(Vec3(0, 1, 0), PI * 0.5f); // turns a Z-axis cylinder along X
  const Vec3 wall(0.17f, 0.18f, 0.20f), dark(0.07f, 0.075f, 0.085f), trim(0.85f, 0.55f, 0.06f), steel(0.5f, 0.52f, 0.55f);
  const Vec3 cyan(0.25f, 0.75f, 1.0f), amber(1.0f, 0.6f, 0.1f), white(1.0f, 0.96f, 0.9f);

  auto box = [&](Vec3 p, Vec3 s, Vec3 c, float metal = 0.6f, Quat q = Quat(), int mat = MAT_STRUCT, int mesh = M_BOX) {
    addInstance(fd, false, mesh, fromTRS(p, q, s), c, 0, mat, 0, r.uniform(), metal);
  };
  auto cyl = [&](Vec3 p, float radius, float len, Quat q, Vec3 c, float metal = 0.9f, int mesh = M_CYL) {
    addInstance(fd, false, mesh, fromTRS(p, q, Vec3(radius * 2, radius * 2, len)), c, 0, MAT_STRUCT, 0, r.uniform(), metal);
  };
  auto seg = [&](Vec3 a, Vec3 b, float radius, Vec3 c, float metal = 0.9f) { // cylinder between two points
    Vec3 d = b - a;
    addInstance(fd, false, M_CYL, fromTRS((a + b) * 0.5f, lookRotation(d, std::fabs(normalize(d).y) > 0.95f ? Vec3(1, 0, 0) : Vec3(0, 1, 0)), Vec3(radius * 2, radius * 2, length(d))), c, 0, MAT_STRUCT, 0, r.uniform(), metal);
  };
  auto ball = [&](Vec3 p, float radius, Vec3 c, float metal = 0.9f) {
    addInstance(fd, false, M_SPHERE, fromTRS(p, I, Vec3(radius * 2)), c, 0, MAT_STRUCT, 0, r.uniform(), metal);
  };
  auto lamp = [&](Vec3 p, Vec3 s, Vec3 c, float e, int mesh = M_BOX, Quat q = Quat()) {
    addInstance(fd, false, mesh, fromTRS(p, q, s), c, e, MAT_EMISSIVE, 0, 0, 1);
  };
  auto equipment = [&](Vec3 p, Vec3 size, Vec3 paint, Quat q = Quat()) {
    box(p, size, paint, 0.32f, q, MAT_STRUCT, M_SQPRISM);
  };
  auto vents = [&](Vec3 p, Vec3 size, Quat q, int count) {
    box(p, size, dark * 0.58f, 0.32f, q, MAT_STRUCT, M_ACCESS_PANEL);
    for (int i = 0; i < count; ++i) {
      float z = ((i + 0.5f) / count - 0.5f) * size.z * 0.77f;
      box(p + rotate(q, Vec3(0, size.y * 0.48f, z)), Vec3(size.x * 0.75f, size.y * 0.38f, size.z * 0.35f / count),
          steel * 0.48f, 0.62f, q * axisAngle(Vec3(1, 0, 0), radians(17.0f)), MAT_STRUCT, M_RBOX);
    }
  };

  // Orbital freight capsules use a faceted pressure shell inside a stackable docking frame.
  auto freightModule = [&](Vec3 p, float yaw, Vec3 paint) {
    Quat q = axisAngle(Vec3(0, 1, 0), yaw);
    auto at = [&](Vec3 local) { return p + rotate(q, local); };
    const Vec3 frame = dark * 1.06f;
    const Vec3 shell = lerpv(Vec3(0.37f, 0.39f, 0.40f), paint, 0.34f);
    box(p, Vec3(2.29f, 2.32f, 5.62f), shell, 0.43f, q, MAT_ACCESS, M_PRISM);
    for (float end : {-1.0f, 1.0f}) {
      float z = end * 2.71f;
      equipment(at(Vec3(0, 0, z)), Vec3(2.54f, 2.58f, 0.44f), frame, q);
      equipment(at(Vec3(0, 0.06f, z + end * 0.25f)), Vec3(1.98f, 1.85f, 0.29f), shell, q);
      equipment(at(Vec3(0, -0.07f, z + end * 0.41f)), Vec3(1.66f, 1.51f, 0.072f), frame, q);
      cyl(at(Vec3(0, 0.02f, z + end * 0.45f)), 0.38f, 0.16f, q, steel * 0.57f, 0.64f, M_RING);
      cyl(at(Vec3(0, 0.02f, z + end * 0.49f)), 0.24f, 0.091f, q, dark, 0.59f, M_PRISM);
      lamp(at(Vec3(0.57f, 0.47f, z + end * 0.49f)), Vec3(0.16f, 0.056f, 0.037f), cyan, 0.66f, M_RBOX, q);
      for (float sx : {-1.0f, 1.0f})
        for (float sy : {-1.0f, 1.0f})
          equipment(at(Vec3(sx * 1.04f, sy > 0 ? 1.13f : -1.225f, z)), Vec3(0.47f, 0.39f, 0.60f),
                    sy > 0 ? paint * 0.65f : frame, q);
    }
    for (float sx : {-1.0f, 1.0f}) {
      Quat outward = q * axisAngle(Vec3(0, 0, 1), -sx * PI * 0.5f);
      box(at(Vec3(sx * 1.01f, 0.0f, 0)), Vec3(1.04f, 0.21f, 3.58f), shell * 0.86f,
          0.39f, outward, MAT_ACCESS, M_ACCESS_PANEL);
      box(at(Vec3(sx * 1.12f, 0.19f, -1.07f)), Vec3(0.44f, 0.096f, 0.84f), paint,
          0.30f, outward, MAT_ACCESS, M_ACCESS_PANEL);
      for (float y : {-0.87f, 0.87f})
        equipment(at(Vec3(sx * 0.88f, y, 0)), Vec3(0.22f, 0.16f, 5.28f), frame, q);
      for (float z : {-1.81f, 1.81f})
        equipment(at(Vec3(sx * 1.12f, -0.21f, z)), Vec3(0.16f, 0.48f, 0.26f), steel * 0.48f, q);
    }
  };

  constexpr float firstColumnZ = -62.0f, columnSpacing = 14.5f;
  constexpr int sideColumnCount = 8;
  // The orbit camera can reach about 30 m above the pad at full zoom-out.
  constexpr float ceilingHeight = 38.0f;
  constexpr float roofLift = ceilingHeight - 26.0f;
  // ---------------------------------------------------------------- shell
  addInstance(fd, false, M_BOX, fromTRS(Vec3(0, -0.5f, -20), I, Vec3(100, 1, 140)), Vec3(0.16f, 0.17f, 0.185f), 0, MAT_FLOOR, 0, 0.3f, 1);
  box(Vec3(0, ceilingHeight + 0.5f, -12), Vec3(100, 1, 120), dark, 0.4f);
  for (float z = -64; z <= 40; z += 13) box(Vec3(0, 25.1f + roofLift, z), Vec3(96, 1.8f, 1.0f), wall, 0.7f);
  for (float x = -24; x <= 24; x += 24) box(Vec3(x, 24.4f + roofLift, -12), Vec3(1.2f, 0.9f, 116), wall, 0.7f);
  for (float x = -36; x <= 36; x += 18)
    for (float z = -56; z <= 32; z += 22) {
      lamp(Vec3(x, 23.9f + roofLift, z), Vec3(1.3f, 0.22f, 11), white, 3.2f);
      box(Vec3(x, 24.1f + roofLift, z), Vec3(1.9f, 0.3f, 11.6f), dark, 0.5f);
    }
  for (int sx = -1; sx <= 1; sx += 2) {
    float x = sx * 48.5f;
    box(Vec3(x, ceilingHeight * 0.5f, -12), Vec3(1, ceilingHeight, 120), wall, 0.37f, I, MAT_HANGAR_WALL);
    box(Vec3(sx * 47.8f, 1.3f, -12), Vec3(0.5f, 2.6f, 118), dark, 0.5f);
    for (int i = 0; i < sideColumnCount; ++i) {
      float z = firstColumnZ + i * columnSpacing;
      box(Vec3(sx * 47.3f, ceilingHeight * 0.5f, z), Vec3(1.8f, ceilingHeight, 2.4f), wall * 0.8f, 0.48f, I, MAT_HANGAR_WALL);
      lamp(Vec3(sx * 46.35f, 9, z), Vec3(0.12f, 12, 0.45f), cyan, 2.2f);
    }
    cyl(Vec3(sx * 47.2f, 5.6f, -12), 0.32f, 116, I, steel);
    cyl(Vec3(sx * 47.2f, 6.5f, -12), 0.2f, 116, I, trim * 0.8f, 0.3f);
    cyl(Vec3(sx * 47.0f, 20.5f, -12), 0.5f, 116, I, steel * 0.7f);
  }
  // catwalk along the starboard wall, control room on the port wall
  box(Vec3(44.6f, 11, -12), Vec3(5, 0.3f, 100), dark, 0.6f);
  box(Vec3(42.2f, 12.2f, -12), Vec3(0.1f, 0.1f, 100), trim, 0.4f);
  for (float z = -60; z <= 36; z += 6) box(Vec3(42.2f, 11.6f, z), Vec3(0.1f, 1.2f, 0.1f), trim, 0.4f);
  for (float z = -55; z <= 35; z += 30) box(Vec3(44.6f, 5.5f, z), Vec3(0.5f, 11, 0.5f), wall, 0.7f);
  box(Vec3(-46.6f, 15, -22), Vec3(3.2f, 7, 30), wall * 1.15f, 0.5f);
  lamp(Vec3(-44.95f, 15.6f, -22), Vec3(0.1f, 3.0f, 26), Vec3(1.0f, 0.8f, 0.45f), 1.4f);
  for (float z = -33; z <= -11; z += 5.5f) box(Vec3(-44.9f, 15.6f, z), Vec3(0.16f, 3.2f, 0.3f), dark, 0.5f);
  box(Vec3(-45.5f, 11.2f, -22), Vec3(5, 0.4f, 31), dark, 0.6f);

  // Ventilation banks and cable trunking alternate between the load-bearing columns.
  for (int sx : {-1, 1}) {
    Quat wallFace = axisAngle(Vec3(0, 0, 1), sx * PI * 0.5f) * side;
    for (int i = 0; i + 1 < sideColumnCount; ++i) {
      float z = firstColumnZ + (i + 0.5f) * columnSpacing;
      if (sx < 0 && z + 3.8f > -37.0f && z - 3.8f < -7.0f) continue; // control room footprint
      Vec3 p(sx * 47.45f, 17.1f, z);
      equipment(p, Vec3(0.55f, 3.8f, 7.4f), wall * 0.68f);
      vents(p + Vec3(-sx * 0.36f, 0, 0), Vec3(6.3f, 0.22f, 3.1f), wallFace, 9);
      for (float end : {-1.0f, 1.0f}) {
        cyl(Vec3(sx * 47.1f, 20.5f, z + end * 4.0f), 0.57f, 0.36f, I, steel * 0.64f);
        seg(Vec3(sx * 47.1f, 20.3f, z + end * 4.0f), Vec3(sx * 47.1f, 18.5f, z + end * 2.9f), 0.16f, steel * 0.7f);
      }
      lamp(p + Vec3(-sx * 0.48f, -1.43f, 2.85f), Vec3(0.07f, 0.14f, 0.26f), amber, 0.8f);
    }
  }

  // ---------------------------------------------------------------- bay door, open to space
  for (int sx = -1; sx <= 1; sx += 2) {
    box(Vec3(sx * 38.5f, ceilingHeight * 0.5f, -72.5f), Vec3(21, ceilingHeight, 1), wall, 0.37f, I, MAT_HANGAR_WALL);
    box(Vec3(sx * 28.7f, 9.75f, -71.5f), Vec3(1.8f, 19.5f, 2.0f), trim, 0.3f);
    lamp(Vec3(sx * 27.75f, 9.75f, -71.2f), Vec3(0.14f, 18, 0.3f), cyan, 3.0f);
    for (float y = 2.5f; y < 19; y += 4) box(Vec3(sx * 28.7f, y, -70.45f), Vec3(1.82f, 1.0f, 0.12f), dark, 0.4f);
  }
  box(Vec3(0, (19.5f + ceilingHeight) * 0.5f, -72.5f), Vec3(56, ceilingHeight - 19.5f, 1), wall, 0.37f, I, MAT_HANGAR_WALL);
  box(Vec3(0, 19.9f, -71.5f), Vec3(59.2f, 1.4f, 2.0f), trim, 0.3f);
  lamp(Vec3(0, 19.1f, -71.2f), Vec3(54, 0.14f, 0.3f), cyan, 3.0f);
  for (float x = -24; x <= 24; x += 12) {
    bool on = std::fmod(time * 1.2f + (x + 24) / 60.0f, 1.0f) < 0.5f;
    lamp(Vec3(x, 21.6f, -71.9f), Vec3(0.8f), on ? Vec3(1.0f, 0.2f, 0.1f) : Vec3(0.3f, 0.05f, 0.03f), on ? 3.0f : 0.2f, M_SPHERE);
  }
  addInstance(fd, true, M_BOX, fromTRS(Vec3(0, 9.6f, -72.0f), I, Vec3(55.6f, 19.2f, 0.05f)), Vec3(0.3f, 0.6f, 1.0f), 0, MAT_FIELD, 0, 0, 1.0f);
  // inner blast door behind the camera side
  box(Vec3(0, ceilingHeight * 0.5f, 46.5f), Vec3(98, ceilingHeight, 1), wall, 0.37f, I, MAT_HANGAR_WALL);
  for (int sx = -1; sx <= 1; sx += 2) box(Vec3(sx * 10.1f, 9, 45.7f), Vec3(20, 18, 0.7f), wall * 1.12f, 0.44f, I, MAT_HANGAR_WALL);
  box(Vec3(0, 9, 45.3f), Vec3(0.5f, 18, 0.2f), dark, 0.5f);
  box(Vec3(0, 18.5f, 45.6f), Vec3(42, 1.0f, 1.0f), trim, 0.3f);
  lamp(Vec3(0, 17.7f, 45.2f), Vec3(38, 0.2f, 0.2f), Vec3(1.0f, 0.25f, 0.1f), 2.0f);

  // Ribbed blast shutters, drive tracks and lock housings.
  for (int sx : {-1, 1}) {
    for (int rung = 0; rung < 6; ++rung) {
      float y = 1.6f + 2.85f * rung;
      box(Vec3(sx * 10.1f, y, 45.28f), Vec3(19.6f, 0.17f, 0.22f), steel * 0.42f, 0.62f);
      for (float x : {3.0f, 10.0f, 17.0f})
        equipment(Vec3(sx * x, y + 0.42f, 45.14f), Vec3(0.36f, 0.78f, 0.32f), wall * 0.76f);
    }
    equipment(Vec3(sx * 21.0f, 6.0f, 44.95f), Vec3(1.1f, 11.0f, 1.4f), dark);
    for (int i = 0; i < 4; ++i) {
      float y = 1.2f + i * 2.5f;
      equipment(Vec3(sx * 21.0f, y, 44.2f), Vec3(1.24f, 0.52f, 0.42f), trim * 0.58f);
      lamp(Vec3(sx * 21.0f, y, 43.95f), Vec3(0.27f, 0.14f, 0.08f), amber, 1.1f);
    }
  }

  // ---------------------------------------------------------------- service pad
  addInstance(fd, false, M_CYL, fromTRS(Vec3(0, 0.12f, 0), up, Vec3(28.4f, 28.4f, 0.24f)),
              Vec3(0.091f, 0.097f, 0.11f), 0, MAT_HANGAR_PAD, 0, 0, 1);
  for (int i = 0; i < 24; ++i) {
    float a = i * 2 * PI / 24;
    bool on = std::fmod(time * 0.6f - i / 24.0f + 1.0f, 1.0f) < 0.12f;
    lamp(Vec3(std::cos(a) * 14.7f, 0.1f, std::sin(a) * 14.7f), Vec3(0.5f, 0.16f, 0.5f), amber, on ? 3.5f : 0.5f);
  }
  const Vec3 shipPos(0, 2.9f, 0);
  renderShipModel(fd, ship, shipPos, I, time);

  // ---------------------------------------------------------------- cargo
  static const Vec3 paint[6] = {Vec3(0.72f, 0.22f, 0.07f), Vec3(0.08f, 0.26f, 0.55f), Vec3(0.12f, 0.42f, 0.24f),
                                Vec3(0.78f, 0.58f, 0.08f), Vec3(0.45f, 0.46f, 0.48f), Vec3(0.42f, 0.09f, 0.09f)};
  for (int i = 0; i < 7; ++i) { // rows along the port wall
    int h = r.irange(1, 3);
    for (int k = 0; k < h; ++k) freightModule(Vec3(-42.5f + r.range(-0.15f, 0.15f), 1.42f + k * 2.75f, -58 + i * 7.0f), r.range(-0.03f, 0.03f), paint[r.irange(0, 5)]);
    if (i % 2 == 0) {
      int h2 = r.irange(1, 2);
      for (int k = 0; k < h2; ++k) freightModule(Vec3(-38.6f, 1.42f + k * 2.75f, -58 + i * 7.0f + 0.4f), r.range(-0.05f, 0.05f), paint[r.irange(0, 5)]);
    }
  }
  for (int i = 0; i < 4; ++i) { // a block by the door, turned sideways
    int h = r.irange(1, 3);
    for (int k = 0; k < h; ++k) freightModule(Vec3(36.0f, 1.42f + k * 2.75f, -64 + i * 3.1f), PI * 0.5f + r.range(-0.03f, 0.03f), paint[r.irange(0, 5)]);
  }
  for (int i = 0; i < 3; ++i) freightModule(Vec3(-20.0f + i * 3.4f, 1.42f, 38.5f), r.range(-0.2f, 0.2f), paint[r.irange(0, 5)]);
  // A pair of modules waiting to be taken from the staging lane.
  freightModule(Vec3(-21.5f, 1.42f, -11.5f), radians(-14.0f), paint[4]);
  freightModule(Vec3(22.7f, 1.42f, 7.1f), radians(34.0f), paint[0]);
  // barrels and crates near the pad
  for (int i = 0; i < 7; ++i) {
    Vec3 p(-17.5f + (i % 3) * 1.1f, 0.62f, 10.0f + (i / 3) * 1.1f);
    cyl(p, 0.48f, 1.24f, up, i % 2 ? Vec3(0.1f, 0.3f, 0.6f) : Vec3(0.75f, 0.55f, 0.05f), 0.3f);
    cyl(p + Vec3(0, 0.2f, 0), 0.5f, 0.07f, up, dark, 0.6f);
  }
  for (int i = 0; i < 5; ++i) box(Vec3(15.5f + (i % 2) * 1.5f, 0.55f + (i / 4) * 1.1f, 12.5f + (i / 2 % 2) * 1.4f), Vec3(1.3f, 1.1f, 1.2f), i % 2 ? Vec3(0.5f, 0.1f, 0.08f) : Vec3(0.3f, 0.32f, 0.3f), 0.25f, axisAngle(Vec3(0, 1, 0), r.range(-0.3f, 0.3f)));
  // tool trolley
  Vec3 trolley(-10.65f, 0.24f, 7.56f);
  equipment(trolley + Vec3(0, 0.87f, 0), Vec3(1.53f, 0.99f, 0.82f), Vec3(0.43f, 0.077f, 0.062f));
  equipment(trolley + Vec3(0, 1.38f, 0), Vec3(1.66f, 0.091f, 0.98f), steel * 0.65f);
  for (int i = 0; i < 3; ++i) {
    float y = 0.58f + 0.27f * i;
    equipment(trolley + Vec3(0, y, 0.42f), Vec3(1.39f, 0.23f, 0.085f), Vec3(0.30f, 0.067f, 0.055f));
    equipment(trolley + Vec3(0, y + 0.045f, 0.492f), Vec3(0.74f, 0.041f, 0.064f), steel * 0.62f);
  }
  for (float x : {-0.58f, 0.58f})
    for (float z : {-0.30f, 0.30f})
      cyl(trolley + Vec3(x, 0.18f, z), 0.16f, 0.105f, side, dark, 0.34f);
  equipment(trolley + Vec3(-0.35f, 1.55f, 0.12f), Vec3(0.59f, 0.24f, 0.39f), dark);
  lamp(trolley + Vec3(-0.35f, 1.58f, 0.322f), Vec3(0.22f, 0.073f, 0.029f), cyan, 0.75f);

  // Near the service pad, hatch gratings and equipment banks give the crew access to power and coolant.
  Rng detailSeed(246);
  for (int sx : {-1, 1}) {
    Quat q = axisAngle(Vec3(0, 1, 0), sx > 0 ? PI * 0.5f : -PI * 0.5f);
    for (float z : {-11.8f, 10.2f}) {
      Vec3 p(sx * 17.8f, 0, z);
      equipment(p + Vec3(0, 0.12f, 0), Vec3(2.5f, 0.24f, 5.7f), dark);
      for (int i = 0; i < 3; ++i) {
        Vec3 bay = p + Vec3(0, 0, (i - 1) * 1.72f);
        equipment(bay + Vec3(0, 1.0f, 0), Vec3(1.8f, 1.82f, 1.55f), i == 1 ? trim * 0.56f : wall * 1.18f);
        vents(bay + Vec3(0, 1.93f, 0), Vec3(1.35f, 0.12f, 1.12f), I, 7);
        Vec3 face = bay + Vec3(-sx * 0.94f, 1.18f, 0);
        equipment(face, Vec3(0.15f, 0.58f, 1.04f), dark);
        lamp(face + Vec3(-sx * 0.085f, 0.14f, -0.20f), Vec3(0.035f, 0.16f, 0.34f), cyan, 1.2f);
        for (int k = 0; k < 3; ++k) {
          float strength = detailSeed.chance(0.24f) ? 1.4f : 0.38f;
          lamp(face + Vec3(-sx * 0.08f, -0.12f, 0.11f + k * 0.12f), Vec3(0.035f, 0.065f, 0.063f), amber, strength);
        }
      }
      for (float x : {-1.03f, 1.03f})
        equipment(p + rotate(q, Vec3(x, 0.29f, -1.10f)), Vec3(0.20f, 0.58f, 0.20f), trim);
    }
    for (float z : {-14.7f, 14.7f})
      vents(Vec3(sx * 13.0f, 0.05f, z), Vec3(1.6f, 0.10f, 3.1f), I, 12);
  }

  // Spare propulsion module on a slotted maintenance cradle.
  {
    Vec3 spare(-14.4f, 1.46f, -6.8f);
    Quat rack = axisAngle(Vec3(0, 1, 0), radians(18.0f));
    auto unit = [&](Vec3 p) { return spare + rotate(rack, p); };
    equipment(unit(Vec3(0, -1.27f, 0)), Vec3(2.34f, 0.37f, 4.12f), dark, rack);
    for (float z : {-1.16f, 1.16f}) {
      equipment(unit(Vec3(0, -0.93f, z)), Vec3(1.48f, 0.42f, 0.45f), trim * 0.68f, rack);
      cyl(unit(Vec3(0, 0, z)), 0.79f, 0.12f, rack, steel * 0.62f, 0.75f, M_RING);
    }
    equipment(spare, Vec3(1.53f, 1.58f, 3.47f), wall, rack);
    cyl(unit(Vec3(0, 0, 1.89f)), 0.65f, 0.72f, rack * axisAngle(Vec3(0, 1, 0), PI), dark, 0.72f, M_MUZZLE);
    vents(unit(Vec3(0, 0.805f, -0.22f)), Vec3(0.98f, 0.093f, 1.85f), rack, 9);
    for (float x : {-0.79f, 0.79f})
      seg(unit(Vec3(x, -0.19f, -1.38f)), unit(Vec3(x, -0.19f, 1.39f)), 0.043f, trim * 0.53f, 0.44f);
    lamp(unit(Vec3(0.84f, 0.33f, 0.7f)), Vec3(0.043f, 0.08f, 0.24f), amber, 0.8f, M_RBOX, rack);
  }

  // ---------------------------------------------------------------- fuel farm with a hose to the ship
  for (int i = 0; i < 3; ++i) {
    Vec3 p(40.5f, 2.6f + (i == 2 ? 3.9f : 0.0f), 8.0f + (i == 2 ? 2.4f : i * 4.8f));
    cyl(p, 2.0f, 11.0f, side, Vec3(0.78f, 0.8f, 0.82f), 0.25f);
    for (int e = -1; e <= 1; e += 2) {
      ball(p + Vec3(e * 5.5f, 0, 0), 1.98f, Vec3(0.78f, 0.8f, 0.82f), 0.25f);
      cyl(p + Vec3(e * 3.2f, 0, 0), 2.06f, 0.5f, side, trim, 0.3f);
      if (i < 2) box(p + Vec3(e * 3.2f, -1.9f, 0), Vec3(0.6f, 1.6f, 3.4f), dark, 0.6f);
    }
  }
  box(Vec3(33.5f, 1.1f, 10.4f), Vec3(1.6f, 2.2f, 2.4f), trim, 0.3f); // pump
  lamp(Vec3(32.65f, 1.7f, 10.4f), Vec3(0.06f, 0.5f, 1.2f), Vec3(0.3f, 1.0f, 0.5f), 2.0f);
  seg(Vec3(35, 1.0f, 10.4f), Vec3(38.5f, 1.6f, 10.4f), 0.22f, steel);
  Vec3 hose[6] = {Vec3(32.7f, 0.7f, 10.4f), Vec3(27, 0.16f, 9.5f), Vec3(19, 0.16f, 11.5f), Vec3(10, 0.4f, 8.5f), Vec3(4.2f, 0.4f, 7.2f), Vec3(2.1f, 2.4f, 5.6f)};
  for (int i = 0; i < 5; ++i) {
    seg(hose[i], hose[i + 1], 0.13f, Vec3(0.05f, 0.05f, 0.06f), 0.1f);
    ball(hose[i + 1], 0.15f, Vec3(0.05f, 0.05f, 0.06f), 0.1f);
  }

  // ---------------------------------------------------------------- overhead crane carrying a spare engine
  {
    const float zc = -36.0f;
    float xt = 12.0f * std::sin(time * 0.11f), hookY = 13.5f + 2.5f * std::sin(time * 0.17f);
    box(Vec3(0, 22.6f + roofLift, zc), Vec3(94, 1.5f, 1.8f), trim, 0.3f);
    for (int sx = -1; sx <= 1; sx += 2) box(Vec3(sx * 46.0f, 22.6f + roofLift, zc), Vec3(1.6f, 2.2f, 5.0f), dark, 0.6f);
    box(Vec3(xt, 21.4f + roofLift, zc), Vec3(3.4f, 1.3f, 3.0f), dark, 0.7f);
    lamp(Vec3(xt, 20.7f + roofLift, zc + 1.55f), Vec3(1.2f, 0.2f, 0.1f), amber, std::fmod(time, 1.0f) < 0.5f ? 3.0f : 0.3f);
    for (int sx = -1; sx <= 1; sx += 2) seg(Vec3(xt + sx * 1.0f, 20.8f + roofLift, zc), Vec3(xt + sx * 1.0f, hookY + 1.4f, zc), 0.05f, steel);
    box(Vec3(xt, hookY + 1.2f, zc), Vec3(2.8f, 0.35f, 0.5f), trim, 0.3f);
    cyl(Vec3(xt, hookY, zc), 0.85f, 4.4f, side, steel, 1.0f);
    cyl(Vec3(xt - 1.2f, hookY, zc), 0.92f, 0.3f, side, trim, 0.3f);
    cyl(Vec3(xt + 1.2f, hookY, zc), 0.92f, 0.3f, side, dark, 0.8f);
    cyl(Vec3(xt + 2.7f, hookY, zc), 0.95f, 1.2f, axisAngle(Vec3(0, 1, 0), -PI * 0.5f), dark, 0.9f, M_CONE);
  }

  // ---------------------------------------------------------------- a second fighter under maintenance
  if (parked) {
    Vec3 pp(29.0f, 2.66f, -40.0f);
    Quat pq = axisAngle(Vec3(0, 1, 0), radians(205.0f));
    renderShipModel(fd, *parked, pp, pq, time);
    // scaffold tower beside it
    for (int i = 0; i < 4; ++i) box(Vec3(21.0f + (i % 2) * 2.4f, 2.6f, -44.0f + (i / 2) * 2.4f), Vec3(0.12f, 5.2f, 0.12f), steel, 0.9f);
    for (float y = 1.6f; y < 5.5f; y += 1.8f) box(Vec3(22.2f, y, -42.8f), Vec3(2.7f, 0.1f, 2.7f), dark, 0.7f);
  }

  // ---------------------------------------------------------------- robots
  { // welder on tracks, working under the starboard wing
    Vec3 b(6.6f, 0.24f, 7.0f);
    equipment(b + Vec3(0, 0.62f, 0), Vec3(1.56f, 0.62f, 2.35f), trim * 0.72f);
    vents(b + Vec3(0, 0.97f, 0.78f), Vec3(1.20f, 0.11f, 0.63f), I, 7);
    for (int sx = -1; sx <= 1; sx += 2) {
      box(b + Vec3(sx * 0.95f, 0.36f, 0), Vec3(0.45f, 0.72f, 2.7f), dark, 0.4f);
      for (int i = 0; i < 12; ++i) {
        float z = -1.2f + 0.218f * i;
        box(b + Vec3(sx * 0.95f, 0.725f, z), Vec3(0.49f, 0.064f, 0.139f), steel * 0.52f, 0.65f);
      }
      for (float z : {-1.02f, -0.35f, 0.35f, 1.02f}) {
        cyl(b + Vec3(sx * 1.19f, 0.36f, z), 0.25f, 0.07f, side, steel * 0.67f, 0.9f);
        cyl(b + Vec3(sx * 1.237f, 0.36f, z), 0.115f, 0.058f, side, dark, 0.7f, M_PRISM);
      }
    }
    cyl(b + Vec3(0, 1.1f, -0.3f), 0.5f, 0.7f, up, dark, 0.8f);
    float sway = std::sin(time * 0.6f);
    Vec3 shoulder = b + Vec3(0, 1.5f, -0.3f);
    Vec3 tip(6.2f + 0.7f * sway, 2.52f, 3.9f);
    if (ship.type == ShipType::Freighter) {
      // Follow the exposed face of a cooling fin instead of the fighter's wing.
      auto fin = std::find_if(ship.parts.begin(), ship.parts.end(), [](const Part& p) {
        return p.alive && p.sys == 1 && p.name == "STBD DRIVE COOLING FIN";
      });
      if (fin != ship.parts.end())
        tip = shipPos + fin->pos + rotate(fin->rot, Vec3(fin->scale.x * 0.50f, 0.27f * sway, 0));
      else tip = shipPos + Vec3(4.45f, 0.43f, 5.18f);
    }
    Vec3 elbow = (shoulder + tip) * 0.5f + Vec3(0.5f, 1.3f + 0.15f * sway, 0.6f);
    seg(shoulder, elbow, 0.15f, trim, 0.3f);
    seg(elbow, tip + Vec3(0, -0.25f, 0.1f), 0.11f, steel, 1.0f);
    ball(shoulder, 0.26f, dark); ball(elbow, 0.22f, dark);
    for (int sx : {-1, 1}) {
      Vec3 offset(sx * 0.17f, 0.06f, -0.09f);
      Vec3 pivot = shoulder + offset, end = elbow + offset;
      seg(pivot, lerpv(pivot, end, 0.59f), 0.075f, dark);
      seg(lerpv(pivot, end, 0.52f), end, 0.037f, steel);
      cyl(end, 0.13f, 0.066f, side, trim * 0.66f, 0.38f, M_PRISM);
    }
    Vec3 wrist = tip + Vec3(0, -0.25f, 0.1f);
    seg(elbow + Vec3(0.13f, 0.12f, 0), wrist + Vec3(0.13f, 0, 0), 0.032f, dark);
    seg(wrist, tip, 0.087f, steel);
    cyl(tip + Vec3(0, -0.12f, 0.04f), 0.102f, 0.09f, up, dark, 0.78f, M_PRISM);
    cyl(b + Vec3(0, 1.22f, 0.35f), 0.16f, 0.66f, up, dark, 0.6f, M_PRISM);
    equipment(b + Vec3(0, 1.72f, 0.35f), Vec3(0.66f, 0.44f, 0.57f), steel * 0.88f);
    equipment(b + Vec3(0, 1.77f, 0.041f), Vec3(0.54f, 0.21f, 0.12f), dark);
    lamp(b + Vec3(0, 1.8f, 0.03f), Vec3(0.45f, 0.12f, 0.06f), cyan, 3.0f);
    lamp(b + Vec3(0.5f, 2.15f, 0.5f), Vec3(0.18f), amber, std::fmod(time * 1.5f, 1.0f) < 0.5f ? 3.0f : 0.2f, M_SPHERE);
    bool welding = std::sin(time * 0.8f) > -0.35f;
    if (welding) {
      uint32_t hh = (uint32_t)(time * 40.0f) * 2654435761u;
      float fl = 0.5f + 0.5f * (float)((hh >> 8) & 255) / 255.0f;
      lamp(tip, Vec3(0.14f), Vec3(0.7f, 0.85f, 1.0f), 6.0f * fl, M_SPHERE);
      addGlow(fd, tip, 1.6f * fl, Vec3(0.45f, 0.65f, 1.0f) * 1.2f);
      addGlow(fd, tip, 0.5f, Vec3(1.0f, 1.0f, 1.0f) * 2.0f * fl);
      for (int i = 0; i < 22; ++i) { // sparks fall in arcs
        float ph = std::fmod(time * (1.3f + (i % 5) * 0.17f) + i * 0.173f, 1.0f);
        uint32_t k = (uint32_t)(i * 7919 + (int)(time * (1.3f + (i % 5) * 0.17f) + i * 0.173f) * 104729) * 2654435761u;
        Vec3 dir(((k & 255) / 255.0f - 0.5f) * 2.6f, -0.4f - ((k >> 8) & 255) / 255.0f, ((k >> 16) & 255) / 255.0f * 2.2f - 0.4f);
        Vec3 v = dir * 2.2f + Vec3(0, -6.0f * ph, 0);
        Vec3 p = tip + dir * (2.2f * ph) + Vec3(0, -3.0f * ph * ph, 0);
        if (p.y > 0.05f) addGlow(fd, p, 0.035f, Vec3(1.0f, 0.65f, 0.25f) * (2.5f * (1.0f - ph)), v * 0.05f, 2);
      }
    }
  }
  for (int k = 0; k < 2; ++k) { // inspection drones circling the ship
    float a = time * 0.33f + k * PI;
    Vec3 p(std::cos(a) * 11.5f, 7.6f + 1.1f * std::sin(time * 0.9f + k * 2.0f) - k * 2.2f, std::sin(a) * 9.5f - 1.0f);
    Quat q = lookRotation(Vec3(-std::sin(a), 0, std::cos(a) * 0.83f)) * axisAngle(Vec3(0, 0, 1), 0.12f * std::sin(time * 1.3f + k));
    auto drone = [&](Vec3 offset) { return p + rotate(q, offset); };
    equipment(p, Vec3(0.97f, 0.54f, 1.30f), dark, q);
    equipment(drone(Vec3(0, 0.24f, 0.02f)), Vec3(0.81f, 0.30f, 1.11f), steel * 0.84f, q);
    equipment(drone(Vec3(0, 0.39f, 0.05f)), Vec3(0.65f, 0.055f, 0.73f), trim * 0.68f, q);
    box(p, Vec3(2.0f, 0.16f, 0.27f), dark, 0.65f, q);
    box(p, Vec3(0.27f, 0.16f, 2.0f), dark, 0.65f, q);
    for (int i = 0; i < 4; ++i) {
      Vec3 pod = drone(Vec3((i < 2 ? 0.91f : 0.0f) * (i % 2 ? 1 : -1), 0,
                            (i >= 2 ? 0.92f : 0.0f) * (i % 2 ? 1 : -1)));
      cyl(pod, 0.29f, 0.28f, q * up, trim * 0.77f, 0.45f, M_PRISM);
      cyl(pod + rotate(q, Vec3(0, -0.16f, 0)), 0.25f, 0.07f, q * up, dark, 0.69f, M_RING);
      lamp(pod + rotate(q, Vec3(0, -0.18f, 0)), Vec3(0.28f, 0.05f, 0.28f), cyan, 1.7f);
      addGlow(fd, pod + rotate(q, Vec3(0, -0.31f, 0)), 0.45f, cyan * 0.31f);
    }
    equipment(drone(Vec3(0, -0.12f, -0.63f)), Vec3(0.47f, 0.26f, 0.25f), dark, q);
    for (float x : {-0.12f, 0.12f})
      lamp(drone(Vec3(x, -0.12f, -0.765f)), Vec3(0.105f, 0.087f, 0.047f),
           x < 0 ? amber : cyan, 1.5f, M_RBOX, q);
    // scanning light sweeping over the hull
    Vec3 target(std::cos(a) * 3.0f, 3.2f, std::sin(a * 1.0f + std::sin(time * 1.7f + k)) * 6.0f);
    addGlow(fd, (p + target) * 0.5f, 0.05f, Vec3(1.0f, 0.25f, 0.12f) * 0.8f, target - p, 2);
    addGlow(fd, target, 0.45f, Vec3(1.0f, 0.3f, 0.15f) * 0.7f);
  }
  { // electric cargo loader shuttling a freight module along the port lane
    float u = std::sin(time * 0.11f);
    Vec3 b(-31.5f, 0, -10.0f + 30.0f * u);
    float lift = 0.22f + 0.18f * std::sin(time * 0.49f);
    const Vec3 paintJob = trim * 0.70f, rubber(0.034f, 0.037f, 0.041f), chassis = dark * 0.90f;
    auto at = [&](Vec3 local) { return b + local; };
    equipment(at(Vec3(0, 0.73f, 0.62f)), Vec3(2.21f, 0.62f, 3.83f), chassis);
    equipment(at(Vec3(0, 1.09f, 1.48f)), Vec3(2.23f, 1.06f, 2.16f), paintJob);
    equipment(at(Vec3(0, 0.62f, 2.56f)), Vec3(2.10f, 0.40f, 0.31f), dark);
    vents(at(Vec3(0, 1.633f, 1.91f)), Vec3(1.46f, 0.103f, 0.79f), I, 8);
    for (float x : {-0.36f, 0.36f})
      seg(at(Vec3(x, 0.7f, 1.95f)), at(Vec3(x, 0.7f, 2.84f)), 0.11f, steel * 0.54f);
    // Armoured safety cab with distinct glazing, pillars, visor, and rear guards.
    equipment(at(Vec3(0, 2.02f, 0.85f)), Vec3(1.83f, 0.32f, 1.66f), chassis);
    equipment(at(Vec3(0, 3.17f, 0.85f)), Vec3(1.98f, 0.22f, 1.88f), paintJob);
    for (float sx : {-1.0f, 1.0f}) {
      for (float z : {0.06f, 1.67f})
        seg(at(Vec3(sx * 0.88f, 2.04f, z)), at(Vec3(sx * 0.83f, 3.14f, z + 0.075f)), 0.092f, chassis);
      box(at(Vec3(sx * 0.85f, 2.61f, 0.89f)), Vec3(0.084f, 0.94f, 1.46f),
          Vec3(0.16f, 0.37f, 0.48f), 0.0f, I, MAT_GLASS, M_RBOX);
      equipment(at(Vec3(sx * 0.961f, 1.82f, 0.26f)), Vec3(0.24f, 0.15f, 0.64f), steel * 0.55f);
      lamp(at(Vec3(sx * 0.72f, 2.99f, -0.10f)), Vec3(0.24f, 0.109f, 0.10f), white, 1.65f);
      lamp(at(Vec3(sx * 0.82f, 0.64f, 2.73f)), Vec3(0.22f, 0.105f, 0.079f), Vec3(0.75f, 0.079f, 0.032f), 0.85f);
    }
    box(at(Vec3(0, 2.62f, 0.058f)), Vec3(1.55f, 0.89f, 0.068f), Vec3(0.15f, 0.33f, 0.47f), 0.0f, I, MAT_GLASS, M_RBOX);
    equipment(at(Vec3(0, 2.60f, 1.68f)), Vec3(1.53f, 0.89f, 0.10f), chassis);
    // A heavy front axle and smaller rear steer wheels. Treads move with the loader.
    for (float z : {-0.62f, 1.96f}) {
      float radius = z < 0 ? 0.66f : 0.49f, hubHeight = radius;
      seg(at(Vec3(-1.33f, hubHeight, z)), at(Vec3(1.33f, hubHeight, z)), 0.112f, steel * 0.46f);
      Quat spin = axisAngle(Vec3(1, 0, 0), 30.0f * u / radius);
      for (float sx : {-1.0f, 1.0f}) {
        Vec3 hub = at(Vec3(sx * 1.20f, hubHeight, z));
        cyl(hub, radius * 0.966f, 0.53f, side, rubber, 0.10f);
        cyl(hub + Vec3(sx * 0.282f, 0, 0), radius * 0.61f, 0.10f, side, steel * 0.65f, 0.56f, M_RING);
        cyl(hub + Vec3(sx * 0.302f, 0, 0), radius * 0.34f, 0.18f, side, paintJob, 0.38f, M_PRISM);
        for (int i = 0; i < 12; ++i) {
          Quat tread = spin * axisAngle(Vec3(1, 0, 0), 2.0f * PI * i / 12.0f);
          box(hub + rotate(tread, Vec3(0, radius * 0.98f, 0)), Vec3(0.50f, 0.034f, radius * 0.39f),
              rubber * 1.36f, 0.19f, tread, MAT_STRUCT, M_RBOX);
        }
        for (int i = 0; i < 5; ++i) {
          float theta = 2.0f * PI * i / 5.0f;
          Vec3 stud(sx * 0.361f, radius * 0.26f * std::cos(theta), radius * 0.26f * std::sin(theta));
          cyl(hub + rotate(spin, stud), 0.037f, 0.072f, side, dark, 0.69f, M_PRISM);
        }
        equipment(hub + Vec3(0, radius + 0.085f, 0), Vec3(0.69f, 0.18f, radius * 1.94f), paintJob);
      }
    }
    // Rails, hydraulic ram, carriage rollers and forks rise under the cargo together.
    for (float sx : {-1.0f, 1.0f}) {
      equipment(at(Vec3(sx * 0.80f, 2.52f, -1.22f)), Vec3(0.27f, 4.43f, 0.34f), chassis);
      equipment(at(Vec3(sx * 0.66f, 2.51f + lift, -1.39f)), Vec3(0.13f, 4.08f, 0.15f), steel * 0.58f);
      seg(at(Vec3(sx * 0.94f, 1.0f, -0.51f)), at(Vec3(sx * 0.78f, 2.77f, -1.15f)), 0.10f, dark);
      cyl(at(Vec3(sx * 0.61f, 1.34f + lift, -1.56f)), 0.18f, 0.10f, side, steel * 0.75f, 0.67f, M_RING);
      equipment(at(Vec3(sx * 0.60f, 0.59f + lift, -3.48f)), Vec3(0.26f, 0.13f, 3.85f), steel * 0.72f);
      equipment(at(Vec3(sx * 0.60f, 0.89f + lift, -1.64f)), Vec3(0.26f, 0.55f, 0.26f), dark);
    }
    equipment(at(Vec3(0, 4.71f + lift, -1.31f)), Vec3(1.73f, 0.25f, 0.40f), chassis);
    equipment(at(Vec3(0, 1.18f + lift, -1.51f)), Vec3(1.57f, 0.30f, 0.25f), dark);
    seg(at(Vec3(0, 0.49f, -1.32f)), at(Vec3(0, 2.54f, -1.32f)), 0.13f, chassis);
    seg(at(Vec3(0, 2.35f, -1.32f)), at(Vec3(0, 4.42f + lift, -1.32f)), 0.053f, steel * 0.76f);
    for (float z : {-5.24f, -3.16f}) {
      equipment(at(Vec3(0, 0.71f + lift, z)), Vec3(6.0f, 0.11f, 0.46f), dark);
      for (float sx : {-1.0f, 1.0f})
        equipment(at(Vec3(sx * 2.69f, 0.77f + lift, z)), Vec3(0.43f, 0.065f, 0.48f), paintJob);
    }
    freightModule(at(Vec3(0, 2.185f + lift, -4.2f)), PI * 0.5f, paint[3]);
    bool on = std::fmod(time * 2.0f, 1.0f) < 0.5f;
    cyl(at(Vec3(0.68f, 3.31f, 1.48f)), 0.17f, 0.11f, up, dark, 0.41f);
    lamp(at(Vec3(0.68f, 3.44f, 1.48f)), Vec3(0.21f, 0.20f, 0.21f), amber, on ? 2.7f : 0.24f, M_CYL, up);
    if (on) addGlow(fd, at(Vec3(0.68f, 3.45f, 1.48f)), 0.84f, amber * 0.38f);
  }
  { // a two-legged service unit by the tool trolley, checking its work
    Vec3 b(-8.32f, 0.24f, 6.70f);
    float look = 0.5f * std::sin(time * 0.4f), bend = 0.04f * std::sin(time * 1.1f);
    Quat q = axisAngle(Vec3(0, 1, 0), radians(133.0f));
    auto P = [&](Vec3 l) { return b + rotate(q, l); };
    for (int sx : {-1, 1}) {
      Vec3 foot(sx * 0.26f, 0.18f, -0.05f), knee(sx * 0.24f, 0.60f, -0.10f), hip(sx * 0.22f, 1.10f + bend, 0.05f);
      seg(P(foot), P(knee), 0.105f, steel * 0.66f);
      seg(P(knee), P(hip), 0.119f, steel * 0.62f);
      ball(P(knee), 0.132f, dark);
      equipment(P(Vec3(sx * 0.26f, 0.086f, -0.10f)), Vec3(0.35f, 0.17f, 0.53f), dark, q);
      equipment(P(knee + Vec3(0, -0.10f, -0.11f)), Vec3(0.23f, 0.29f, 0.14f), trim * 0.73f, q);
      Vec3 shoulder(sx * 0.43f, 1.60f + bend, 0), elbow(sx * 0.55f, 1.24f + bend, -0.13f);
      Vec3 wrist(sx * 0.46f, 1.02f + bend, -0.34f + 0.06f * std::sin(time * 1.4f + sx));
      seg(P(shoulder), P(elbow), 0.086f, steel);
      seg(P(elbow), P(wrist), 0.071f, steel * 0.77f);
      ball(P(shoulder), 0.13f, dark); ball(P(elbow), 0.102f, dark);
      for (float finger : {-0.055f, 0.055f})
        seg(P(wrist + Vec3(finger, 0, 0)), P(wrist + Vec3(finger * 1.14f, -0.105f, -0.037f)), 0.025f, dark);
    }
    equipment(P(Vec3(0, 1.34f + bend, 0)), Vec3(0.64f, 0.59f, 0.44f), trim * 0.68f, q);
    equipment(P(Vec3(0, 1.40f + bend, 0.23f)), Vec3(0.44f, 0.47f, 0.23f), dark, q);
    for (float x : {-0.12f, 0.12f})
      seg(P(Vec3(x, 1.62f + bend, 0.21f)), P(Vec3(x, 1.13f + bend, 0.31f)), 0.023f, steel);
    equipment(P(Vec3(0, 1.11f + bend, 0.05f)), Vec3(0.54f, 0.18f, 0.31f), dark, q);
    cyl(P(Vec3(0, 1.72f + bend, 0)), 0.12f, 0.26f, up, dark, 0.76f, M_PRISM);
    Quat head = q * axisAngle(Vec3(0, 1, 0), look);
    Vec3 eye = P(Vec3(0, 1.97f + bend, 0));
    equipment(eye, Vec3(0.41f, 0.28f, 0.38f), steel * 0.83f, head);
    equipment(eye + rotate(head, Vec3(0, 0.012f, -0.185f)), Vec3(0.34f, 0.14f, 0.11f), dark, head);
    lamp(eye + rotate(head, Vec3(0, 0.012f, -0.247f)), Vec3(0.23f, 0.040f, 0.026f), cyan, 1.65f, M_RBOX, head);
    seg(eye + rotate(head, Vec3(0.125f, 0.1f, 0.1f)), eye + rotate(head, Vec3(0.17f, 0.34f, 0.14f)), 0.016f, dark);
  }
}
void renderShipModel(FrameData& fd, const Ship& ship, const Vec3& pos, const Quat& rot, float time, const float* engineOut) {
  for (const Part& p : ship.parts) {
    if (!p.alive || p.internal) continue;
    Mat4 m = fromTRS(pos + rotate(rot, p.pos), rot * p.rot, p.scale);
    Vec3 col = p.color;
    float em = p.emissive, intensity = 1.0f;
    if (p.role == Role::Light) em *= std::fmod(time * 0.8f + p.seed, 1.0f) < 0.75f ? 1.0f : 0.05f;
    float burn = engineOut && p.sys >= 0 ? clampf(engineOut[p.sys], 0.0f, 1.5f) : 0.0f;
    if (p.material == MAT_DUCT) { // nozzles glow inside with the throttle; intakes stay cold
      intensity = p.role == Role::EngineNozzle || p.role == Role::RCS ? 1.0f : 0.0f;
      em = p.role == Role::EngineNozzle ? burn : 0.0f;
    } else if (p.role == Role::EngineAux && p.material == MAT_EMISSIVE) {
      em = 1.0f + 5.0f * burn; // injector plate at the back of the combustion chamber: dark metal until the engine lights
      col = lerpv(Vec3(0.03f, 0.027f, 0.025f), lerpv(Vec3(1.0f, 0.5f, 0.2f), lerpv(col, Vec3(1, 1, 1), 0.5f), clampf(burn * 1.5f, 0.0f, 1.0f)), clampf(burn * 6.0f, 0.0f, 1.0f));
    }
    if (p.flash > 0) { col = lerpv(col, Vec3(1.0f, 0.9f, 0.7f), 0.7f); em += 1.5f; }
    bool aligned = std::fabs(p.rot.w) > 0.9999f; // unrotated parts share one texture space, so plating runs unbroken across them
    float surfaceFlags = (aligned ? 1.0f : 0.0f) + (ship.type == ShipType::Kestrel ? 2.0f : 0.0f);
    addInstance(fd, false, p.mesh, m, col, em, p.material, 1.0f - p.hp / p.maxHp, p.seed, intensity, p.pos, surfaceFlags);
  }
}

void renderWorld(FrameData& fd, const World& w, const Camera& cam) {
  auto visible = [&](const Vec3& p, float r) {
    Vec3 d = p - cam.pos;
    float z = dot(d, cam.fwd);
    if (z < -r) return false;
    float lim = (z + r) * 1.6f + r; // generous cone test
    return std::fabs(dot(d, cam.right)) < lim * cam.aspect && std::fabs(dot(d, cam.up)) < lim;
  };

  // ---- ships
  for (const ShipEntity& s : w.ships) {
    if (!s.alive) continue;
    if (!visible(s.pos, 14)) continue;
    renderShipModel(fd, s.ship, s.pos, s.rot, w.time, s.engineOut);
    // exhaust plumes: additive cones, tip trailing aft
    for (int e = 0; e < 2; ++e) {
      float out = s.engineOut[e];
      if (out < 0.03f) continue;
      float health = s.ship.stats.engine[e];
      float flick = health < 0.6f ? (0.55f + 0.45f * std::sin(w.time * 47.0f + e * 2.0f + s.id) * std::sin(w.time * 13.0f + e)) : 1.0f;
      float power = clampf(out, 0.0f, 1.5f);
      // The exhaust is ray-marched inside this bounding cylinder, which starts at the nozzle's exit plane.
      const float bound = 2.6f, exitRadius = 0.585f;
      float len = 5.0f + 14.0f * power;
      Vec3 exitPos = s.ship.stats.enginePos[e] + Vec3(0, 0, 0.74f);
      addInstance(fd, true, M_CYL, fromTRS(s.pos + rotate(s.rot, exitPos + Vec3(0, 0, len * 0.5f)), s.rot, Vec3(bound * 2, bound * 2, len)), s.ship.glow, 0,
                  MAT_FLAME, exitRadius / bound, (float)(s.id * 2 + e) * 0.37f, (0.35f + 0.75f * power) * flick);
      addGlow(fd, s.pos + rotate(s.rot, exitPos + Vec3(0, 0, 0.2f)), 1.6f + 1.6f * power, lerpv(s.ship.glow, Vec3(1, 1, 1), 0.3f) * (0.22f * power * flick));
    }
    if (s.shieldFlash > 0.01f) {
      Mat4 m = fromTRS(s.pos + rotate(s.rot, Vec3(0, 0, -0.8f)), s.rot, Vec3(20.0f, 8.5f, 23.0f));
      addInstance(fd, true, M_SPHERE, m, Vec3(0.25f, 0.55f, 1.0f), 0, MAT_SHIELD, 0, 0, s.shieldFlash);
    }
  }

  // ---- asteroids and wreckage
  for (const Asteroid& a : w.asteroids) {
    const bool wreck = a.material == MAT_HULL;
    float bound = !a.derelict.empty() ? a.radius / 0.84f :
                  (wreck ? length(a.scale) * 0.68f : std::max({a.scale.x, a.scale.y, a.scale.z}) * 0.6f);
    if (!visible(a.pos, bound)) continue;
    float dist = length(a.pos - cam.pos);
    if (w.sector.fogDensity * dist > 6.0f) continue;
    if (!a.derelict.empty()) {
      for (const DebrisPiece& p : a.derelict) {
        Mat4 m = fromTRS(a.pos + rotate(a.rot, p.pos), a.rot * p.rot, p.scale);
        float aligned = std::fabs(p.rot.w) > 0.9999f ? 1.0f : 0.0f;
        float intensity = p.mesh == M_S_INTAKE ? 0.0f : 1.0f;
        addInstance(fd, false, p.mesh, m, p.color, 0, p.material, p.damage, p.seed, intensity, p.pos, aligned);
      }
      continue;
    }
    int mesh = (bound / std::max(dist, 1.0f) < 0.05f) ? a.meshLo : a.mesh;
    addInstance(fd, false, mesh, fromTRS(a.pos, a.rot, a.scale), a.color, 0, a.material, a.damage, a.seed, 1.0f);
    if (!wreck) continue;

    const Vec3 steel(0.11f, 0.13f, 0.14f), paint(0.42f, 0.23f, 0.075f);
    auto fitting = [&](int id, Vec3 offset, Vec3 size, Vec3 color, int material = MAT_HULL) {
      Mat4 transform = fromTRS(a.pos + rotate(a.rot, mulv(offset, a.scale)), a.rot, mulv(size, a.scale));
      addInstance(fd, false, id, transform, color, 0, material, a.damage, a.seed, 1.0f);
    };
    if (mesh == M_S_FREIGHTER_BRIDGE) {
      fitting(M_RBOX, Vec3(0, 0.28f, -0.24f), Vec3(0.76f, 0.31f, 0.16f), steel, MAT_GLASS);
      for (float side : {-1.0f, 1.0f}) {
        fitting(M_RBOX, Vec3(side * 0.31f, 0.05f, 0.34f), Vec3(0.22f, 0.37f, 0.53f), steel);
        fitting(M_ACCESS_PANEL, Vec3(side * 0.32f, 0.45f, 0.16f), Vec3(0.24f, 0.13f, 0.35f), paint, MAT_ACCESS);
      }
      fitting(M_TUBE, Vec3(-0.32f, 0.04f, 0.57f), Vec3(0.20f, 0.22f, 0.30f), steel, MAT_ALLOY);
      fitting(M_RBOX, Vec3(0.35f, -0.30f, 0.03f), Vec3(0.37f, 0.33f, 0.68f), paint);
    } else if (mesh == M_S_ENGINE_JACKET) {
      fitting(M_S_NOZZLE, Vec3(0, 0, 0.49f), Vec3(0.85f, 0.85f, 0.52f), steel, MAT_DUCT);
      fitting(M_TUBE, Vec3(0, 0, -0.49f), Vec3(0.68f, 0.68f, 0.42f), steel, MAT_ALLOY);
      for (float side : {-1.0f, 1.0f})
        fitting(M_CYL, Vec3(side * 0.42f, 0.11f, 0.04f), Vec3(0.18f, 0.18f, 0.94f), paint);
    } else {
      fitting(M_SQPRISM, Vec3(-0.16f, -0.18f, 0.13f), Vec3(0.73f, 0.18f, 0.18f), steel);
      fitting(M_ACCESS_PANEL, Vec3(-0.23f, 0.29f, 0.08f), Vec3(0.34f, 0.13f, 0.37f), paint, MAT_ACCESS);
      for (float x : {-0.46f, -0.27f})
        fitting(M_RBOX, Vec3(x, -0.08f, 0.33f), Vec3(0.09f, 0.22f, 0.51f), steel, MAT_ALLOY);
    }
  }

  // ---- debris
  for (const Debris& d : w.debris) {
    if (!visible(d.pos, 12)) continue;
    float fade = clampf(d.life / 3.0f, 0.0f, 1.0f);
    for (const DebrisPiece& p : d.pieces) {
      Mat4 m = fromTRS(d.pos + rotate(d.rot, p.pos), d.rot * p.rot, p.scale * fade);
      addInstance(fd, false, p.mesh, m, p.color, p.emissive, p.material, p.damage, p.seed, 1.0f, Vec3(), d.kestrelFinish ? 2.0f : 0.0f);
    }
  }

  // ---- projectiles
  for (const Projectile& p : w.projectiles) {
    const WeaponDef& wd = WEAPONS[p.weapon];
    Vec3 rel = p.vel;
    if (p.owner >= 0 && p.owner < (int)w.ships.size()) rel = p.vel - w.ships[p.owner].vel * 0.0f;
    Vec3 dir = normalize(rel);
    switch (p.weapon) {
      case W_PULSE: addGlow(fd, p.pos, 0.28f, wd.color * 3.0f, dir * 9.0f, 2); break;
      case W_GATLING: addGlow(fd, p.pos, 0.16f, wd.color * 2.5f, dir * 5.0f, 2); break;
      case W_ION: addGlow(fd, p.pos, 0.4f, wd.color * 3.0f, dir * 4.0f, 2); addGlow(fd, p.pos, 1.0f, wd.color * 0.8f); break;
      case W_RAIL: addGlow(fd, p.pos - dir * 30.0f, 0.3f, wd.color * 3.5f, dir * 70.0f, 2); break;
      case W_PLASMA: addGlow(fd, p.pos, 1.5f, wd.color * 2.5f); addGlow(fd, p.pos, 3.2f, wd.color * 0.6f); break;
      default: {
        Mat4 m = fromTRS(p.pos, lookRotation(dir), Vec3(0.3f, 0.3f, 1.6f));
        addInstance(fd, false, M_CONE, m, Vec3(0.7f, 0.7f, 0.7f), 0, MAT_HULL, 0, 0.3f, 1.0f);
        addGlow(fd, p.pos - dir * 1.0f, 1.3f, wd.color * 2.5f);
      } break;
    }
  }

  // ---- particles
  for (const Particle& p : w.particles) {
    float t = 1.0f - p.life / p.maxLife;
    float size = lerpf(p.size0, p.size1, t);
    if (!visible(p.pos, size + 2)) continue;
    float c[4];
    for (int i = 0; i < 4; ++i) c[i] = lerpf(p.c0[i], p.c1[i], t);
    Vec3 axis = p.kind == 2 ? p.vel * p.stretch : Vec3(0, 0, 0);
    addParticle(fd, p.pos, size, c, axis, p.kind);
  }

  // ---- drifting dust: static motes that give a sense of speed and scale
  const ShipEntity& pl = w.player();
  Vec3 v = pl.alive ? pl.vel : Vec3(0, 0, 0);
  float speed = length(v);
  const float L = 70.0f;
  for (int i = 0; i < 260; ++i) {
    uint32_t h = (uint32_t)i * 2654435761u;
    Vec3 base((float)(h & 1023) / 1023.0f, (float)((h >> 10) & 1023) / 1023.0f, (float)((h >> 20) & 1023) / 1023.0f);
    base = base * (2 * L);
    Vec3 rel(std::fmod(base.x - cam.pos.x, 2 * L), std::fmod(base.y - cam.pos.y, 2 * L), std::fmod(base.z - cam.pos.z, 2 * L));
    for (int a = 0; a < 3; ++a) { if (rel[a] < 0) rel[a] += 2 * L; rel[a] -= L; }
    float d = length(rel);
    if (d > L || d < 3 || dot(rel, cam.fwd) < 0) continue;
    float fade = (1.0f - d / L) * 0.5f;
    Vec3 col = (Vec3(0.55f, 0.65f, 0.8f) + w.sector.fogColor * 4.0f) * fade;
    if (speed > 12) addGlow(fd, cam.pos + rel, 0.035f, col, v * 0.022f, 2);
    else addGlow(fd, cam.pos + rel, 0.07f, col);
  }
}
