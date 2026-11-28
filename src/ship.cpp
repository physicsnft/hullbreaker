#include "ship.h"
#include "weapons.h"
#include <string>

const Palette PAL_PLAYER = {Vec3(0.088f, 0.124f, 0.147f), Vec3(0.071f, 0.094f, 0.114f), Vec3(0.63f, 0.23f, 0.045f),
                            Vec3(0.07f, 0.075f, 0.085f), Vec3(0.10f, 0.35f, 0.55f), Vec3(0.25f, 0.6f, 1.0f)};
// Sable liveries share dark gunmetal. The painted plates distinguish raider groups.
const Palette PAL_ENEMY[3] = {
    {Vec3(0.075f, 0.078f, 0.084f), Vec3(0.047f, 0.049f, 0.055f), Vec3(0.32f, 0.074f, 0.052f),
     Vec3(0.031f, 0.032f, 0.036f), Vec3(0.24f, 0.13f, 0.105f), Vec3(1.0f, 0.35f, 0.12f)},
    {Vec3(0.086f, 0.081f, 0.072f), Vec3(0.055f, 0.050f, 0.045f), Vec3(0.32f, 0.21f, 0.075f),
     Vec3(0.035f, 0.032f, 0.030f), Vec3(0.22f, 0.17f, 0.083f), Vec3(1.0f, 0.5f, 0.1f)},
    {Vec3(0.069f, 0.079f, 0.079f), Vec3(0.043f, 0.050f, 0.052f), Vec3(0.20f, 0.12f, 0.19f),
     Vec3(0.029f, 0.034f, 0.035f), Vec3(0.15f, 0.113f, 0.166f), Vec3(0.9f, 0.3f, 1.0f)},
};

const ShipDesign& shipDesign(ShipType type) {
  static constexpr ShipDesign kestrel{"VX-9 KESTREL STRIKE FIGHTER", "KESTREL", 1.0f, 1.0f, 1.0f};
  static constexpr ShipDesign freighter{"CF-12 MULE ARMORED FREIGHTER", "MULE", 0.64f, 0.56f, 0.80f};
  static constexpr ShipDesign raider{"R-7 SABLE RAIDER", "SABLE", 1.0f, 1.0f, 1.0f};
  if (type == ShipType::Raider) return raider;
  return type == ShipType::Freighter ? freighter : kestrel;
}

const char* sideName(int sys) { return sys == 0 ? "PORT" : "STBD"; }

namespace {

float meshFill(int mesh) {
  if (mesh >= M_S_WING0 && mesh <= M_S_WING_LAST) {
    // The wide fairings enclose increasingly sparse ribs and longerons toward the tips.
    constexpr float wingFill[] = {0.20f, 0.115f, 0.075f};
    return wingFill[(mesh - M_S_WING0) / 2];
  }
  if (mesh >= M_S_WING_PLATE0 && mesh <= M_S_WING_PLATE_LAST) return 0.24f;
  switch (mesh) {
    case M_CYL: return 0.78f;
    case M_CONE: return 0.26f;
    case M_SPHERE: return 0.52f;
    case M_WEDGE: return 0.5f;
    case M_TAPER: return 0.5f;
    case M_PRISM: return 0.65f;
    case M_WING_R: case M_WING_L: case M_FIN: return 0.45f;
    case M_RBOX: return 0.97f;
    case M_ACCESS_PANEL: return 0.8f;
    case M_SERVICE_FRAME: return 0.36f;
    case M_SQPRISM: return 0.9f;
    case M_NOSE: return 0.4f;
    case M_NACELLE: return 0.75f;
    case M_NOZZLE: return 0.45f;
    case M_TUBE: case M_MUZZLE: return 0.4f;
    case M_RING: return 0.2f;
    case M_POD: return 0.55f;
    case M_S_NOSE: return 0.23f;
    case M_S_RAIDER_HULL: return 0.66f;
    case M_S_RAIDER_SPAR: return 0.42f;
    case M_S_FREIGHTER_BRIDGE: return 0.68f;
    case M_S_FWD: return 0.47f;
    case M_S_MID: case M_S_AFT: case M_S_TAIL: return 0.62f;
    case M_S_CANOPY: case M_S_SILL: case M_S_SPINE: return 0.5f;
    case M_S_NACELLE: return 0.7f;
    case M_S_ENGINE_SHOULDER: return 0.10f;
    case M_S_ENGINE_JACKET: return 0.065f;
    case M_S_INTAKE: case M_S_NOZZLE: return 0.25f;
    default: return mesh >= M_S_ARMOR0 && mesh <= M_S_ARMOR_LAST ? 0.07f : 1.0f; // armour plates are thin shells in a big box
  }
}
float density(Role r) {
  switch (r) {
    case Role::Hull: return 240;
    case Role::Armor: return 1100;
    case Role::Cockpit: return 300;
    case Role::Glass: return 120;
    case Role::Reactor: return 1800;
    case Role::ShieldGen: return 900;
    case Role::Wing: case Role::Control: case Role::Fin: return 210;
    case Role::RCS: return 500;
    case Role::EnginePylon: return 450;
    case Role::EngineCore: return 360;
    case Role::EngineNozzle: return 500;
    case Role::EngineAux: return 400;
    case Role::CannonMount: case Role::CannonBody: return 650;
    case Role::CannonBarrel: case Role::CannonAux: return 900;
    default: return 300;
  }
}

struct Builder {
  Ship& s;
  Rng rng;
  LandingGear landingGear;
  Builder(Ship& ship, uint32_t seed, LandingGear gear = LandingGear::Stowed) : s(ship), rng(seed), landingGear(gear) {}

  int add(const std::string& name, Role role, int mesh, Vec3 pos, Vec3 scale, Vec3 eulerDeg, Vec3 color, float hp,
          int parent, int sys = -1, int material = MAT_HULL, float emissive = 0) {
    Part p;
    p.name = name; p.role = role; p.mesh = mesh; p.pos = pos; p.scale = scale;
    p.rot = fromEuler(radians(eulerDeg.x), radians(eulerDeg.y), radians(eulerDeg.z));
    p.invRot = conj(p.rot);
    p.color = color; p.maxHp = p.hp = hp; p.parent = parent; p.sys = sys;
    p.material = material; p.emissive = emissive;
    p.mass = std::max(2.0f, scale.x * scale.y * scale.z * meshFill(mesh) * density(role));
    p.seed = rng.uniform();
    s.parts.push_back(p);
    return (int)s.parts.size() - 1;
  }
  // mirrored pair; `pos`/`euler` describe the starboard (+X) part. Returns the port index; starboard is +1.
  int pair(const std::string& name, Role role, int mesh, Vec3 pos, Vec3 scale, Vec3 e, Vec3 color, float hp,
           int parentPort, int parentStbd, int material = MAT_HULL, float emissive = 0) {
    int meshPort = mesh == M_WING_R ? M_WING_L : mesh;
    int i = add("PORT " + name, role, meshPort, Vec3(-pos.x, pos.y, pos.z), scale, Vec3(e.x, -e.y, -e.z), color, hp, parentPort, 0, material, emissive);
    add("STBD " + name, role, mesh, pos, scale, e, color, hp, parentStbd, 1, material, emissive);
    return i;
  }
  void orient(int i, Quat q) { s.parts[i].rot = q; s.parts[i].invRot = conj(q); }
  void w(int i, float pitch, float yaw, float roll) { s.parts[i].wPitch = pitch; s.parts[i].wYaw = yaw; s.parts[i].wRoll = roll; }
  void w2(int i, float pitch, float yaw, float roll) { w(i, pitch, yaw, roll); w(i + 1, pitch, yaw, roll); }
};

// Build the hardware in the mounting plane. A destroyed frame takes its fittings with it.
void addServiceBay(Builder& b, int parent, const std::string& name, Vec3 center,
                   Vec3 size, Vec3 finish, Vec3 lamp, float roll = 0.0f) {
  using R = Role;
  const Vec3 steel(0.18f, 0.189f, 0.20f), dark(0.018f, 0.021f, 0.025f);
  const Quat mount = axisAngle(Vec3(0, 0, 1), radians(roll));
  const int sys = b.s.parts[parent].sys;
  auto piece = [&](const std::string& label, int mesh, Vec3 offset, Vec3 scale,
                   Vec3 color, float hp, int root, int mat, Vec3 euler = Vec3(), float light = 0.0f) {
    int index = b.add(label, R::Detail, mesh,
                      center + rotate(mount, mulv(offset, size)), mulv(scale, size),
                      euler, color, hp, root, sys, mat, light);
    b.orient(index, mount * b.s.parts[index].rot);
    return index;
  };
  int frame = piece(name, M_SERVICE_FRAME, Vec3(), Vec3(1), finish, 22, parent, MAT_ALLOY);
  piece("SERVICE POCKET", M_ACCESS_PANEL, Vec3(0, -0.10f, 0), Vec3(0.64f, 0.28f, 0.67f),
        dark, 10, frame, MAT_STRUCT);
  for (int i = 0; i < 6; ++i)
    piece("LOUVRE", M_RBOX, Vec3(0, 0.40f, -0.21f + 0.084f * i), Vec3(0.54f, 0.31f, 0.043f),
          steel, 4, frame, MAT_ALLOY, Vec3(16, 0, 0));
  for (int sx : {-1, 1})
    for (int sz : {-1, 1})
      piece("CAPTIVE FASTENER", M_PRISM, Vec3(sx * 0.345f, 0.49f, sz * 0.321f),
            Vec3(0.058f, 0.038f * size.x / size.y, 0.07f * size.x / size.z),
            dark, 3, frame, MAT_ALLOY, Vec3(-90, 0, 0));
  piece("SERVICE LIGHT", M_RBOX, Vec3(0, 0.51f, 0.356f), Vec3(0.24f, 0.18f, 0.031f),
        lamp, 4, frame, MAT_EMISSIVE, Vec3(), 1.15f);
}

void addAccessHatch(Builder& b, int parent, Vec3 center, Vec3 size, Vec3 finish, Vec3 lamp, Vec3 euler) {
  using R = Role;
  const Vec3 gasket(0.028f, 0.030f, 0.033f), steel(0.16f, 0.18f, 0.19f);
  const int sys = b.s.parts[parent].sys;
  int base = b.add("HATCH SEAL", R::Detail, M_ACCESS_PANEL, center, size, euler, gasket, 14, parent, sys, MAT_HULL);
  Quat attitude = b.s.parts[base].rot;
  auto local = [&](Vec3 offset) { return center + rotate(attitude, offset); };
  int lid = b.add("ACCESS HATCH", R::Skin, M_ACCESS_PANEL, local(Vec3(0, size.y * 0.47f, 0)),
                  mulv(size, Vec3(0.91f, 0.83f, 0.91f)), euler, finish, 22, base, sys, MAT_ACCESS);
  for (int end : {-1, 1}) {
    float z = end * size.z * 0.24f;
    b.add("HATCH LATCH", R::Detail, M_RBOX, local(Vec3(size.x * 0.29f, size.y * 0.91f, z)),
                      Vec3(size.x * 0.12f, 0.035f, size.z * 0.095f), euler, steel, 6, lid, sys, MAT_ALLOY);
  }
  b.add("INSPECTION LIGHT", R::Detail, M_RBOX, local(Vec3(-size.x * 0.22f, size.y * 0.91f, 0)),
        Vec3(0.049f, 0.022f, size.z * 0.29f), euler, lamp, 5, lid, sys, MAT_EMISSIVE, 0.64f);
}

// The gear folds aft into its bay. Its parts retain their mass and attachment
// tree in both configurations.
void addLandingGear(Builder& b, const Palette& pal, int parent, const std::string& name,
                    Vec3 pivot, Vec3 foot, float width, float depth, float bayRoll = 0.0f) {
  using R = Role;
  const Vec3 Z, steel(0.18f, 0.20f, 0.22f), darkSteel(0.055f, 0.061f, 0.069f);
  auto add = [&](const char* label, int mesh, Vec3 at, Vec3 size, Vec3 color, float hp,
                 int root, int material = MAT_ALLOY) {
    return b.add(name + " " + label, R::Detail, mesh, at, size, Z, color, hp, root, -1, material);
  };
  auto strut = [&](const char* label, int mesh, Vec3 a, Vec3 end, float diameter, Vec3 color, float hp, int root) {
    Vec3 direction = end - a;
    int part = add(label, mesh, (a + end) * 0.5f, Vec3(diameter, diameter, length(direction)),
                   color, hp, root);
    b.orient(part, lookRotation(direction, Vec3(0, 0, 1)));
    return part;
  };
  int mount = add("TRUNNION", M_ACCESS_PANEL, pivot + Vec3(0, 0.05f, 0), Vec3(width * 0.78f, 0.27f, 0.66f),
                  darkSteel, 30, parent, MAT_ACCESS);
  Vec3 axle = foot + Vec3(0, 0.22f, 0);
  Vec3 sleeveEnd = lerpv(pivot, axle, 0.62f);
  int sleeve = strut("OLEO CYLINDER", M_PRISM, pivot, sleeveEnd, width * 0.37f, darkSteel, 26, mount);
  int piston = strut("SHOCK PISTON", M_CYL, lerpv(pivot, axle, 0.48f), axle,
                     width * 0.23f, steel, 18, sleeve);
  Vec3 axis = normalize(axle - pivot);
  strut("WIPER COLLAR", M_RING, sleeveEnd - axis * 0.10f, sleeveEnd + axis * 0.03f,
        width * 0.44f, steel * 0.72f, 12, sleeve);
  Vec3 braceStart = pivot + Vec3(0, 0.06f, 0.63f);
  add("BRACE FITTING", M_RBOX, braceStart, Vec3(width * 0.44f, 0.21f, 0.34f), pal.dark, 15, mount, MAT_HULL);
  strut("DRAG BRACE", M_PRISM, braceStart, lerpv(pivot, axle, 0.78f), width * 0.175f, darkSteel, 16, sleeve);
  Vec3 offset(width * 0.27f, 0, 0);
  strut("TORQUE LINK", M_PRISM, sleeveEnd + offset, axle + offset * 0.65f,
        width * 0.12f, steel * 0.64f, 11, piston);
  int shoe = add("CONTACT SHOE", M_ACCESS_PANEL, foot, Vec3(width, 0.22f, depth),
                 pal.dark, 24, piston, MAT_ACCESS);
  add("SHOE YOKE", M_SQPRISM, foot + Vec3(0, 0.17f, 0), Vec3(width * 0.55f, 0.26f, depth * 0.70f),
      darkSteel, 14, shoe);
  for (float side : {-1.0f, 1.0f})
    add("LOAD STRIP", M_RBOX, foot + Vec3(side * width * 0.30f, 0.125f, 0),
        Vec3(width * 0.10f, 0.045f, depth * 0.72f), pal.accent, 7, shoe, MAT_HULL);
  Vec3 pin(width * 0.33f, 0, 0);
  strut("ANKLE PIN", M_PRISM, axle - pin, axle + pin, width * 0.16f, steel, 8, shoe);
  bool deployed = b.landingGear == LandingGear::Deployed;
  if (!deployed) {
    const Quat fold = axisAngle(Vec3(1, 0, 0), -PI * 0.5f);
    for (int i = mount; i < (int)b.s.parts.size(); ++i) {
      Part& part = b.s.parts[i];
      Vec3 travel = part.pos - pivot;
      part.pos = pivot + Vec3(travel.x * 0.22f, 0.24f - travel.z * 0.14f, -travel.y * 0.68f);
      b.orient(i, fold * part.rot);
      part.internal = true;
    }
  }

  Vec3 bay = pivot + Vec3(0, -0.079f, 0.47f);
  Quat face = axisAngle(Vec3(0, 0, 1), radians(bayRoll));
  for (float side : {-1.0f, 1.0f}) {
    float hingeX = side * width * 0.49f;
    Quat doorAngle = axisAngle(Vec3(0, 0, 1), deployed ? radians(side * 75.0f) : 0.0f);
    Vec3 doorCenter = Vec3(hingeX, 0, 0) + rotate(doorAngle, Vec3(-side * width * 0.23f, 0, 0));
    int door = add("BAY DOOR", M_ACCESS_PANEL, bay + rotate(face, doorCenter),
                   Vec3(width * 0.46f, 0.092f, std::max(1.42f, depth * 1.06f)), pal.hull2, 14, parent, MAT_ACCESS);
    b.orient(door, face * doorAngle);
  }

}

// One weapon assembly hanging under a wing pylon. Every piece is its own part: barrels,
// cooling rings, coils, capacitors, feeds and brackets can each be shot off, and the damage
// model reads the survivors to decide how well (or whether) the weapon still works.
void buildCannon(Builder& b, const Palette& pal, int sys, int weapon, int pylon, Vec3 c) {
  if (sys == 0) c.x = -c.x;
  const Vec3 Z(0, 0, 0);
  const Vec3 wc = WEAPONS[weapon].color, steel(0.30f, 0.31f, 0.33f), copper(0.55f, 0.32f, 0.14f);
  std::string n = WEAPONS[weapon].name;
  auto P = [&](const char* name, Role role, int mesh, Vec3 at, Vec3 size, Vec3 color, float hp, int parent, Vec3 euler = Vec3(), int mat = MAT_HULL, float em = 0) {
    if (mat == MAT_HULL) mat = MAT_WEAPON;
    else if (mat == MAT_ALLOY) mat = MAT_WEAPON_ALLOY;
    else if (mat == MAT_ACCESS) mat = MAT_WEAPON_ACCESS;
    return b.add(n + " " + name, role, mesh, c + at, size, euler, color, hp, parent, sys, mat, em);
  };
  const Vec3 gunmetal(0.071f, 0.077f, 0.086f), alloy(0.18f, 0.19f, 0.20f), ceramic(0.32f, 0.32f, 0.28f);
  auto detail = [&](const char* name, int mesh, Vec3 at, Vec3 size, Vec3 color, int parent,
                    Vec3 rotation = Vec3(), int material = MAT_ALLOY, float glow = 0.0f) {
    return P(name, Role::Detail, mesh, at, size, color, 5, parent, rotation, material, glow);
  };
  auto around = [](float radius, float deg) { return Vec3(std::cos(radians(deg)) * radius, std::sin(radians(deg)) * radius, 0); };
  float muzzleZ = -3.0f;
  int body = -1;
  float receiverHalfWidth = 0.26f;
  switch (weapon) {
    case W_PULSE: {
      body = P("HOUSING", Role::CannonBody, M_POD, Vec3(0, 0, 0.1f), Vec3(0.5f, 0.5f, 2.4f), pal.hull2, 60, pylon);
      int bar = P("BARREL", Role::CannonBarrel, M_TUBE, Vec3(0, 0, -2.25f), Vec3(0.15f, 0.15f, 2.7f), pal.dark, 36, body);
      P("MUZZLE", Role::CannonAux, M_MUZZLE, Vec3(0, 0, -3.7f), Vec3(0.25f, 0.25f, 0.34f), pal.dark, 12, bar);
      P("LENS", Role::CannonAux, M_SPHERE, Vec3(0, 0, -3.56f), Vec3(0.11f), wc, 8, bar, Z, MAT_EMISSIVE, 2.5f);
      for (int i = 0; i < 7; ++i) P("COOLING RING", Role::CannonAux, M_RING, Vec3(0, 0, -1.25f - 0.31f * i), Vec3(0.3f, 0.3f, 0.07f), steel, 6, bar);
      P("FOCUS COLLAR", Role::CannonAux, M_RING, Vec3(0, 0, -1.02f), Vec3(0.4f, 0.4f, 0.16f), pal.hull, 12, body);
      for (int s = -1; s <= 1; s += 2) {
        int cap = P("CAPACITOR", Role::CannonAux, M_POD, Vec3(s * 0.31f, 0.02f, 0.3f), Vec3(0.2f, 0.2f, 1.4f), steel, 18, body);
        for (int k = 0; k < 2; ++k) P("CAPACITOR BAND", Role::Detail, M_RING, Vec3(s * 0.31f, 0.02f, 0.0f + 0.6f * k), Vec3(0.24f, 0.24f, 0.05f), wc, 4, cap, Z, MAT_EMISSIVE, 1.0f);
      }
      int opt = P("SIGHT", Role::Detail, M_RBOX, Vec3(0, -0.3f, -0.85f), Vec3(0.12f, 0.1f, 0.32f), pal.dark, 8, body);
      P("SIGHT LENS", Role::Detail, M_SPHERE, Vec3(0, -0.3f, -1.02f), Vec3(0.07f), Vec3(0.2f, 0.5f, 0.9f), 3, opt, Z, MAT_GLASS);
      P("POWER CONDUIT", Role::Detail, M_CYL, Vec3(0.13f, 0.27f, 0.0f), Vec3(0.05f, 0.05f, 1.3f), pal.dark, 5, body);
      receiverHalfWidth = 0.397f;
      // The optical path is visible between the two split heat shields.
      for (float side : {-1.0f, 1.0f}) {
        int shield = detail("OPTIC SHIELD", M_ACCESS_PANEL, Vec3(side * 0.154f, 0, -2.51f),
                            Vec3(0.22f, 0.094f, 1.52f), gunmetal, bar, Vec3(0, 0, -side * 90), MAT_ACCESS);
        for (int i = 0; i < 5; ++i)
          detail("HEAT SINK VANE", M_RBOX, Vec3(side * 0.202f, 0, -2.99f + i * 0.24f),
                 Vec3(0.066f, 0.27f, 0.057f), alloy, shield);
        detail("OPTICAL COLLIMATOR", M_ACCESS_PANEL, Vec3(side * 0.165f, 0, -3.62f),
               Vec3(0.18f, 0.11f, 0.37f), ceramic, bar, Vec3(0, 0, -side * 90), MAT_ACCESS);
      }
      muzzleZ = -3.9f;
    } break;
    case W_GATLING: {
      body = P("HOUSING", Role::CannonBody, M_POD, Vec3(0, 0, 0.2f), Vec3(0.58f, 0.58f, 2.0f), pal.hull2, 70, pylon);
      for (int i = 0; i < 6; ++i) P("BARREL", Role::CannonBarrel, M_TUBE, around(0.125f, 60.0f * i) + Vec3(0, 0, -2.15f), Vec3(0.075f, 0.075f, 2.8f), pal.dark, 15, body);
      for (int i = 0; i < 3; ++i) P("BARREL CLAMP", Role::CannonAux, M_RING, Vec3(0, 0, -1.15f - 0.95f * i), Vec3(0.4f, 0.4f, 0.08f), steel, 10, body);
      P("FLASH HIDER", Role::CannonAux, M_MUZZLE, Vec3(0, 0, -3.62f), Vec3(0.46f, 0.46f, 0.3f), pal.dark, 14, body);
      receiverHalfWidth = 0.29f;
      int drum = P("AMMO DRUM", Role::CannonAux, M_CYL, Vec3(0, -0.36f, 0.55f), Vec3(0.56f, 0.56f, 0.6f), pal.hull, 26, body, Vec3(0, 90, 0));
      for (int s = -1; s <= 1; s += 2) P("DRUM CAP", Role::Detail, M_RING, Vec3(s * 0.31f, -0.36f, 0.55f), Vec3(0.6f, 0.6f, 0.05f), steel, 5, drum, Vec3(0, 90, 0));
      P("FEED CHUTE", Role::CannonAux, M_RBOX, Vec3(0, -0.2f, 0.05f), Vec3(0.14f, 0.3f, 0.26f), pal.dark, 10, body, Vec3(-25, 0, 0));
      P("DRIVE MOTOR", Role::CannonAux, M_CYL, Vec3(0, 0, 1.28f), Vec3(0.3f, 0.3f, 0.36f), pal.dark, 14, body);
      P("EJECTION PORT", Role::Detail, M_RBOX, Vec3(0.27f, 0.0f, -0.2f), Vec3(0.06f, 0.14f, 0.3f), pal.dark, 5, body);
      for (float side : {-1.0f, 1.0f}) {
        int hub = detail("DRUM AXLE HUB", M_PRISM, Vec3(side * 0.321f, -0.36f, 0.55f),
                         Vec3(0.21f, 0.21f, 0.095f), gunmetal, drum, Vec3(0, 90, 0));
        for (int i = 0; i < 6; ++i) {
          float a = radians(i * 60.0f);
          detail("DRUM CAP BOLT", M_PRISM,
                 Vec3(side * 0.313f, -0.36f + 0.209f * std::cos(a), 0.55f + 0.209f * std::sin(a)),
                 Vec3(0.065f, 0.065f, 0.039f), alloy, drum, Vec3(0, 90, 0));
        }
        detail("DRUM INDEX MARK", M_RBOX, Vec3(side * 0.371f, -0.36f, 0.55f),
               Vec3(0.022f, 0.043f, 0.078f), pal.accent, hub, Z, MAT_HULL);
      }
      for (int i = 0; i < 8; ++i) {
        float a = i * 45.0f;
        detail("DRUM REINFORCEMENT", M_RBOX, Vec3(0, -0.36f, 0.55f) +
               Vec3(0, 0.275f * std::cos(radians(a)), 0.275f * std::sin(radians(a))),
               Vec3(0.61f, 0.053f, 0.060f), alloy, drum, Vec3(a, 0, 0));
      }
      for (int i = 0; i < 3; ++i) {
        float z = -1.15f - 0.95f * i;
        for (float side : {-1.0f, 1.0f})
          detail("ROTOR BEARING BLOCK", M_ACCESS_PANEL, Vec3(side * 0.174f, 0, z),
                 Vec3(0.18f, 0.083f, 0.16f), gunmetal, body, Vec3(0, 0, -side * 90), MAT_ACCESS);
      }
      muzzleZ = -3.8f;
    } break;
    case W_ION: {
      body = P("HOUSING", Role::CannonBody, M_POD, Vec3(0, 0, 0.15f), Vec3(0.54f, 0.54f, 2.1f), pal.hull2, 60, pylon);
      int bar = P("EMITTER", Role::CannonBarrel, M_PRISM, Vec3(0, 0, -2.0f), Vec3(0.24f, 0.24f, 2.4f), pal.dark, 40, body);
      for (int i = 0; i < 5; ++i) P("FOCUS RING", Role::CannonAux, M_RING, Vec3(0, 0, -1.2f - 0.44f * i), Vec3(0.46f, 0.46f, 0.07f), wc * 0.62f, 7, bar, Z, MAT_EMISSIVE, 1.0f);
      for (int i = 0; i < 4; ++i) P("ELECTRODE", Role::CannonAux, M_RBOX, around(0.27f, 45.0f + 90.0f * i) + Vec3(0, 0, -2.05f), Vec3(0.04f, 0.04f, 2.1f), steel, 8, body, Vec3(0, 0, 45.0f + 90.0f * i));
      P("EMITTER TIP", Role::CannonAux, M_SPHERE, Vec3(0, 0, -3.22f), Vec3(0.16f), wc, 6, bar, Z, MAT_EMISSIVE, 3.0f);
      int cell = P("POWER CELL", Role::CannonAux, M_POD, Vec3(0, -0.36f, 0.35f), Vec3(0.3f, 0.3f, 1.2f), steel, 20, body);
      for (int k = 0; k < 2; ++k) P("CELL BAND", Role::Detail, M_RING, Vec3(0, -0.36f, 0.1f + 0.5f * k), Vec3(0.34f, 0.34f, 0.05f), wc, 4, cell, Z, MAT_EMISSIVE, 1.0f);
      for (int s = -1; s <= 1; s += 2) P("COOLANT LINE", Role::Detail, M_CYL, Vec3(s * 0.2f, -0.24f, -0.5f), Vec3(0.045f, 0.045f, 1.5f), copper, 4, body);
      receiverHalfWidth = 0.275f;
      for (float side : {-1.0f, 1.0f}) {
        int jacket = detail("INSULATOR RAIL", M_ACCESS_PANEL, Vec3(side * 0.267f, 0, -2.08f),
                            Vec3(0.24f, 0.086f, 2.02f), gunmetal, bar, Vec3(0, 0, -side * 90), MAT_ACCESS);
        for (int i = 0; i < 4; ++i)
          detail("DIELECTRIC BLOCK", M_RBOX, Vec3(side * 0.314f, 0, -2.82f + i * 0.47f),
                 Vec3(0.062f, 0.176f, 0.14f), ceramic, jacket, Z, MAT_ACCESS);
        detail("CHARGE STRIP", M_RBOX, Vec3(side * 0.31f, -0.085f, -2.08f),
               Vec3(0.020f, 0.023f, 1.65f), wc * 0.75f, jacket, Z, MAT_EMISSIVE, 0.64f);
      }
      muzzleZ = -3.35f;
    } break;
    case W_RAIL: {
      body = P("BREECH", Role::CannonBody, M_SQPRISM, Vec3(0, 0, 0.25f), Vec3(0.46f, 0.6f, 2.6f), pal.hull2, 80, pylon);
      int upper = P("UPPER RAIL", Role::CannonBarrel, M_RBOX, Vec3(0, 0.19f, -3.3f), Vec3(0.1f, 0.1f, 4.5f), pal.dark, 40, body);
      int lower = P("LOWER RAIL", Role::CannonBarrel, M_RBOX, Vec3(0, -0.19f, -3.3f), Vec3(0.1f, 0.1f, 4.5f), pal.dark, 40, body);
      for (int i = 0; i < 9; ++i) P("RAIL BRACE", Role::CannonAux, M_RBOX, Vec3(0, 0, -1.35f - 0.47f * i), Vec3(0.2f, 0.56f, 0.06f), steel, 6, body);
      for (int s = -1; s <= 1; s += 2)
        for (int k = 0; k < 3; ++k) {
          int cap = P("CAPACITOR", Role::CannonAux, M_CYL, Vec3(s * 0.33f, 0.0f, -0.45f + 0.72f * k), Vec3(0.22f, 0.22f, 0.6f), steel, 12, body);
          P("CHARGE BAND", Role::Detail, M_RING, Vec3(s * 0.33f, 0.0f, -0.45f + 0.72f * k), Vec3(0.26f, 0.26f, 0.05f), wc, 3, cap, Z, MAT_EMISSIVE, 1.4f);
        }
      P("MUZZLE SHROUD", Role::CannonAux, M_RBOX, Vec3(0, 0, -5.5f), Vec3(0.22f, 0.62f, 0.22f), pal.dark, 14, body);
      P("RECOIL DAMPER", Role::Detail, M_CYL, Vec3(0, -0.38f, 0.2f), Vec3(0.12f, 0.12f, 1.4f), steel, 8, body);
      receiverHalfWidth = 0.43f;
      for (int rail : {upper, lower}) {
        float y = rail == upper ? 0.248f : -0.248f;
        for (int i = 0; i < 5; ++i) {
          float z = -1.64f - i * 0.855f;
          detail("RAIL HEAT SHOE", M_ACCESS_PANEL, Vec3(0, y, z), Vec3(0.25f, 0.076f, 0.75f),
                 i == 4 ? alloy : gunmetal, rail, Vec3(0, 0, y > 0 ? 0 : 180), MAT_ACCESS);
          for (float side : {-1.0f, 1.0f})
            detail("RAIL RETAINER", M_PRISM, Vec3(side * 0.12f, y, z + 0.21f),
                   Vec3(0.10f, 0.10f, 0.048f), alloy, rail, Vec3(0, 90, 0));
        }
      }
      muzzleZ = -5.75f;
    } break;
    case W_PLASMA: {
      body = P("HOUSING", Role::CannonBody, M_POD, Vec3(0, 0, 0.3f), Vec3(0.8f, 0.8f, 2.2f), pal.hull2, 85, pylon);
      int chamber = P("CHAMBER", Role::CannonAux, M_SPHERE, Vec3(0, -0.3f, 0.3f), Vec3(0.56f),
                      wc * 0.55f, 26, body, Z, MAT_EMISSIVE, 0.8f);
      for (float z : {0.16f, 0.44f})
        detail("CHAMBER COLLAR", M_RING, Vec3(0, -0.30f, z), Vec3(0.54f, 0.54f, 0.089f),
               gunmetal, chamber);
      for (float a : {-155.0f, -90.0f, -25.0f})
        detail("CHAMBER GUARD", M_RBOX, around(0.271f, a) + Vec3(0, -0.30f, 0.30f),
               Vec3(0.060f, 0.058f, 0.38f), alloy, chamber, Vec3(0, 0, a));
      int bar = P("BARREL", Role::CannonBarrel, M_TUBE, Vec3(0, 0, -1.7f), Vec3(0.46f, 0.46f, 1.8f), pal.dark, 50, body);
      P("MUZZLE", Role::CannonAux, M_MUZZLE, Vec3(0, 0, -2.72f), Vec3(0.62f, 0.62f, 0.4f), pal.dark, 14, bar);
      for (int i = 0; i < 5; ++i) P("COIL", Role::CannonAux, M_RING, Vec3(0, 0, -1.05f - 0.33f * i), Vec3(0.66f, 0.66f, 0.13f), copper, 9, bar);
      for (int i = 0; i < 3; ++i) P("INJECTOR", Role::Detail, M_CYL, around(0.36f, 90.0f + 120.0f * i) + Vec3(0, 0, -0.55f), Vec3(0.07f, 0.07f, 1.1f), steel, 5, body);
      for (int i = 0; i < 6; ++i) P("RADIATOR FIN", Role::CannonAux, M_RBOX, around(0.47f, 30.0f + 60.0f * i) + Vec3(0, 0, 0.75f), Vec3(0.26f, 0.03f, 0.9f), pal.dark, 5, body, Vec3(0, 0, 30.0f + 60.0f * i));
      receiverHalfWidth = 0.39f;
      for (int i = 0; i < 4; ++i) {
        float a = 45.0f + i * 90.0f;
        Vec3 roll(0, 0, a - 90.0f);
        int casing = detail("COIL GUARD", M_ACCESS_PANEL, around(0.339f, a) + Vec3(0, 0, -1.73f),
                            Vec3(0.19f, 0.10f, 1.66f), gunmetal, bar, roll, MAT_ACCESS);
        for (float z : {-2.25f, -1.72f, -1.18f})
          detail("COIL CLIP", M_RBOX, around(0.394f, a) + Vec3(0, 0, z),
                 Vec3(0.20f, 0.049f, 0.087f), alloy, casing, roll);
      }
      muzzleZ = -2.98f;
    } break;
    default: { // missile pod
      body = P("POD", Role::CannonBody, M_SQPRISM, Vec3(0, 0, 0), Vec3(0.95f, 0.72f, 2.6f), pal.hull2, 90, pylon);
      for (int i = 0; i < 6; ++i) {
        Vec3 o((i % 3 - 1) * 0.29f, i < 3 ? 0.165f : -0.165f, 0);
        int tube = P("TUBE", Role::CannonBarrel, M_TUBE, o + Vec3(0, 0, -1.32f), Vec3(0.25f, 0.25f, 0.5f), pal.dark, 15, body);
        detail("LAUNCH CELL COLLAR", M_RING, o + Vec3(0, 0, -1.56f),
               Vec3(0.258f, 0.258f, 0.093f), alloy, tube);
        P("WARHEAD", Role::CannonAux, M_NOSE, o + Vec3(0, 0, -1.33f), Vec3(0.16f, 0.16f, 0.36f), pal.accent, 5, tube);
      }
      for (int s = -1; s <= 1; s += 2) {
        P("TUBE FRAME", Role::Detail, M_RBOX, Vec3(0, s * 0.36f, -1.5f), Vec3(0.98f, 0.05f, 0.12f), steel, 6, body);
        P("EXHAUST VENT", Role::CannonAux, M_RBOX, Vec3(s * 0.23f, 0, 1.32f), Vec3(0.36f, 0.5f, 0.08f), pal.dark, 9, body);
      }
      P("SEEKER DOME", Role::Detail, M_SPHERE, Vec3(0, -0.4f, -0.9f), Vec3(0.22f), Vec3(0.3f, 0.2f, 0.1f), 4, body, Z, MAT_GLASS);
      receiverHalfWidth = 0.489f;
      for (float side : {-1.0f, 1.0f}) {
        int hatch = detail("CELL ACCESS DOOR", M_ACCESS_PANEL, Vec3(side * 0.49f, 0, -0.53f),
                           Vec3(0.55f, 0.094f, 1.18f), gunmetal, body, Vec3(0, 0, -side * 90), MAT_ACCESS);
        for (int i = 0; i < 3; ++i)
          detail("CELL LATCH", M_RBOX, Vec3(side * 0.548f, -0.15f, -0.9f + 0.36f * i),
                 Vec3(0.049f, 0.083f, 0.12f), alloy, hatch);
      }
      muzzleZ = -1.78f;
    } break;
  }
  // Small receiver covers and captive screws are common to the two mounting standards.
  for (float side : {-1.0f, 1.0f}) {
    Vec3 roll(0, 0, -side * 90);
    float z = weapon == W_MISSILE ? 0.65f : 0.54f;
    int cover = detail("SERVICE COVER", M_ACCESS_PANEL, Vec3(side * receiverHalfWidth, 0.05f, z),
                       Vec3(0.24f, 0.085f, 0.69f), gunmetal, body, roll, MAT_ACCESS);
    for (float end : {-1.0f, 1.0f})
      detail("CAPTIVE SCREW", M_PRISM, Vec3(side * (receiverHalfWidth + 0.049f), 0.05f, z + 0.244f * end),
             Vec3(0.051f, 0.051f, 0.023f), alloy, cover, Vec3(0, 90, 0));
    detail("STATUS WINDOW", M_RBOX, Vec3(side * (receiverHalfWidth + 0.048f), 0.05f, z),
           Vec3(0.017f, 0.027f, 0.181f), wc, cover, Z, MAT_EMISSIVE, 0.54f);
  }
  // how it hangs from the pylon
  for (int k = 0; k < 2; ++k) P("MOUNT LUG", Role::Detail, M_RBOX, Vec3(0, 0.27f, -0.35f + 0.8f * k), Vec3(0.1f, 0.14f, 0.18f), pal.dark, 8, body);
  P("DATA CABLE", Role::Detail, M_CYL, Vec3(-0.09f, 0.3f, 0.75f), Vec3(0.035f, 0.035f, 0.6f), pal.dark, 3, body, Vec3(35, 0, 0));
  b.s.muzzle[sys] = c + Vec3(0, 0, muzzleZ);
}

void buildFreighter(Builder& b, Palette pal, int w0, int w1) {
  const Vec3 centerPodPaint = pal.hull2;
  pal.hull = Vec3(0.027f, 0.028f, 0.030f);
  pal.hull2 = Vec3(0.017f, 0.018f, 0.020f);
  pal.dark = Vec3(0.012f, 0.013f, 0.015f);
  using R = Role;
  const Vec3 Z, steel(0.19f, 0.22f, 0.23f), cargoPaint(0.37f, 0.18f, 0.075f);
  const Vec3 amber(1.0f, 0.52f, 0.12f);
  int keel = b.add("KEEL", R::Hull, M_SQPRISM, Vec3(0, -0.70f, 0.1f), Vec3(5.65f, 1.45f, 18.7f),
                   Z, pal.dark, 460, -1, -1, MAT_STRUCT);
  b.s.parts[keel].critical = true;
  const ShipMeshInfo& bridgeMesh = shipMeshInfo(M_S_FREIGHTER_BRIDGE);
  int bridge = b.add("COCKPIT", R::Cockpit, M_S_FREIGHTER_BRIDGE, bridgeMesh.center, bridgeMesh.size,
                     Z, pal.hull, 340, keel);
  b.s.parts[bridge].critical = true;
  b.add("WINDOW FRAME", R::Detail, M_RBOX, Vec3(0, 0.67f, -9.61f),
        Vec3(4.42f, 0.56f, 0.28f), Z, pal.dark, 34, bridge);
  b.add("BRIDGE WINDOWS", R::Glass, M_RBOX, Vec3(0, 0.68f, -9.73f),
        Vec3(4.17f, 0.38f, 0.16f), Z, pal.glass, 95, bridge, -1, MAT_GLASS);
  for (int i = -2; i <= 2; ++i)
    b.add("WINDOW MULLION", R::Detail, M_RBOX, Vec3(i * 0.69f, 0.68f, -9.81f),
          Vec3(0.058f, 0.43f, 0.09f), Z, pal.dark, 7, bridge);
  int bumper = b.add("DOCKING BUMPER", R::Skin, M_SQPRISM, Vec3(0, -0.43f, -9.47f),
                     Vec3(4.87f, 0.48f, 0.55f), Z, pal.hull2, 68, bridge);
  b.pair("BOW RANGE LIGHT", R::Light, M_RBOX, Vec3(1.86f, -0.38f, -9.75f), Vec3(0.43f, 0.13f, 0.10f),
         Z, amber, 8, bumper, bumper, MAT_EMISSIVE, 2.4f);
  b.pair("DOCKING SHOE", R::Detail, M_SQPRISM, Vec3(2.50f, -0.42f, -9.06f),
         Vec3(0.74f, 0.48f, 1.48f), Vec3(0, -22.0f, 0), pal.accent, 39, bumper, bumper);
  int reactor = b.add("REACTOR CORE", R::Reactor, M_PRISM, Vec3(0, -0.56f, 3.6f),
                      Vec3(1.35f, 1.23f, 1.65f), Z, pal.glow, 210, keel);
  b.s.parts[reactor].internal = b.s.parts[reactor].critical = true;
  int shield = b.add("SHIELD GENERATOR", R::ShieldGen, M_PRISM, Vec3(0, -0.57f, -2.5f),
                     Vec3(1.05f), Z, pal.glow, 115, keel);
  b.s.parts[shield].internal = true;
  b.add("DOCKING RADAR", R::Sensor, M_RBOX, Vec3(0, 1.71f, -6.75f),
        Vec3(1.42f, 0.38f, 0.87f), Z, steel, 28, bridge);
  for (int sign : {-1, 1})
    addAccessHatch(b, bridge, Vec3(sign * 1.63f, 1.65f, -7.36f), Vec3(1.31f, 0.14f, 1.66f),
                   pal.hull2, amber, Vec3(0, sign * -9.0f, sign * -8.0f));

  int deck = b.add("CARGO DECK", R::Hull, M_SQPRISM, Vec3(0, -0.13f, 0.1f), Vec3(6.7f, 0.73f, 11.1f),
                   Z, pal.hull2, 260, keel);
  for (int bay = 0; bay < 3; ++bay) {
    float z = -3.28f + bay * 3.42f;
    int pod = b.add("CARGO POD " + std::to_string(bay + 1), R::Hull, M_SQPRISM, Vec3(0, 1.30f, z),
                    Vec3(5.42f, 2.28f, 3.26f), Z, bay == 1 ? centerPodPaint : cargoPaint, 125, deck, -1, MAT_CONTAINER);
    for (int end : {-1, 1}) {
      float rimZ = z + 1.34f * end;
      b.add("POD CROSSMEMBER", R::Detail, M_RBOX, Vec3(0, 2.43f, rimZ),
            Vec3(5.63f, 0.22f, 0.23f), Z, steel, 21, pod, -1, MAT_ALLOY);
      b.pair("POD CORNER POST", R::Detail, M_RBOX, Vec3(2.66f, 1.28f, rimZ),
             Vec3(0.24f, 2.28f, 0.24f), Z, steel, 17, pod, pod, MAT_ALLOY);
    }
    b.pair("CARGO LOCK", R::Detail, M_RBOX, Vec3(2.85f, 0.55f, z),
           Vec3(0.38f, 0.55f, 0.87f), Z, pal.accent, 19, pod, pod);
    b.add("POD ACCESS HATCH", R::Skin, M_ACCESS_PANEL, Vec3(-0.8f, 2.46f, z),
          Vec3(1.52f, 0.17f, 1.26f), Z, pal.hull, 30, pod, -1, MAT_STENCIL);
    addServiceBay(b, pod, "CARGO CONDITIONING GRILLE", Vec3(0.96f, 2.48f, z),
                  Vec3(1.49f, 0.26f, 1.82f), steel * 0.55f, amber);
  }

  int rail = b.pair("CARGO SIDE RAIL", R::Hull, M_SQPRISM, Vec3(3.35f, 0.05f, 0.2f), Vec3(1.24f, 0.94f, 12.1f),
                    Z, pal.hull2, 160, deck, deck);
  for (int i = 0; i < 8; ++i) {
    float z = -4.95f + i * 1.43f;
    b.pair("RAIL ARMOR PANEL", R::Skin, M_ACCESS_PANEL, Vec3(3.95f, 0.10f, z), Vec3(0.70f, 0.16f, 1.29f),
           Vec3(0, 0, -90), i % 3 == 0 ? pal.accent : pal.hull, 31, rail, rail + 1, MAT_ACCESS);
    b.pair("RAIL BRACE", R::Detail, M_SQPRISM, Vec3(3.06f, -0.58f, z), Vec3(1.54f, 0.39f, 0.4f),
           Z, steel, 24, rail, rail + 1, MAT_ALLOY);
  }
  int retro = b.pair("DOCKING THRUSTER", R::RCS, M_MUZZLE, Vec3(3.51f, 0.26f, -5.82f),
                     Vec3(0.85f, 0.85f, 1.1f), Z, pal.dark, 38, rail, rail + 1);
  b.w2(retro, 1.1f, 1.4f, 1.5f);
  int pylon = b.pair("WEAPON PYLON", R::CannonMount, M_SQPRISM, Vec3(4.12f, -0.42f, -1.1f),
                     Vec3(0.67f, 0.86f, 2.5f), Z, pal.hull2, 90, rail, rail + 1);
  buildCannon(b, pal, 0, w0, pylon, Vec3(4.15f, -0.90f, -0.6f));
  buildCannon(b, pal, 1, w1, pylon + 1, Vec3(4.15f, -0.90f, -0.6f));

  int engineMount = b.pair("ENGINE PYLON", R::EnginePylon, M_SQPRISM, Vec3(2.45f, 0.02f, 6.28f),
                          Vec3(2.6f, 1.84f, 4.44f), Z, pal.hull2, 150, keel, keel);
  int core = b.pair("ENGINE NACELLE", R::EngineCore, M_SQPRISM, Vec3(3.26f, 0.46f, 6.58f),
                    Vec3(2.42f, 2.4f, 3.65f), Z, pal.hull, 205, engineMount, engineMount + 1);
  const ShipMeshInfo& nozzle = shipMeshInfo(M_S_NOZZLE);
  int exhaust = b.pair("ENGINE NOZZLE", R::EngineNozzle, M_S_NOZZLE, Vec3(3.26f, 0.46f, 8.72f), nozzle.size,
                       Z, steel, 95, core, core + 1, MAT_DUCT);
  b.pair("INJECTOR PLATE", R::EngineAux, M_CYL, Vec3(3.26f, 0.46f, 8.08f), Vec3(1.18f, 1.18f, 0.06f),
         Z, pal.glow, 33, exhaust, exhaust + 1, MAT_EMISSIVE, 0.3f);
  int jets = b.pair("AFT MANEUVERING JET", R::RCS, M_MUZZLE, Vec3(4.48f, 0.42f, 6.5f),
                    Vec3(0.4f, 0.4f, 0.59f), Vec3(0, 90, 0), pal.dark, 42, core, core + 1);
  b.w2(jets, 1.3f, 1.8f, 2.1f);
  for (int i = 0; i < 9; ++i)
    b.pair("DRIVE COOLING FIN", R::EngineAux, M_RBOX, Vec3(4.44f, 0.52f, 5.18f + 0.35f * i),
           Vec3(0.24f, 1.37f, 0.095f), Vec3(0, 0, -8), steel, 8, core, core + 1, MAT_ALLOY);
  for (int side = 0; side < 2; ++side) {
    float sign = side == 0 ? -1.0f : 1.0f;
    addServiceBay(b, core + side, "DRIVE COOLING GRILLE", Vec3(sign * 3.26f, 1.69f, 6.54f),
                  Vec3(1.50f, 0.33f, 2.77f), steel * 0.49f, amber);
  }
  b.pair("CLEARANCE LIGHT", R::Light, M_RBOX, Vec3(3.97f, 0.60f, -4.9f), Vec3(0.085f, 0.11f, 0.61f),
         Z, amber, 7, rail, rail + 1, MAT_EMISSIVE, 2.6f);
  for (int side = 0; side < 2; ++side) {
    float sign = side == 0 ? -1.0f : 1.0f;
    for (float z : {-3.45f, 3.38f})
      addLandingGear(b, pal, keel, std::string(sideName(side)) + (z < 0 ? " FORWARD GEAR" : " REAR GEAR"),
                     Vec3(sign * 1.91f, -1.35f, z), Vec3(sign * 2.37f, -2.55f, z + 0.27f), 0.94f, 1.62f);
  }
}

void buildRaider(Builder& b, const Palette& pal, int w0, int w1) {
  using R = Role;
  const Vec3 Z, steel(0.22f, 0.20f, 0.18f), armor = pal.hull * 0.78f;
  const ShipMeshInfo& hull = shipMeshInfo(M_S_RAIDER_HULL);
  int keel = b.add("KEEL", R::Hull, M_S_RAIDER_HULL, hull.center, hull.size, Z, armor, 320, -1);
  b.s.parts[keel].critical = true;
  int cockpit = b.add("COCKPIT", R::Cockpit, M_SQPRISM, Vec3(0, 0.81f, -3.16f),
                      Vec3(1.69f, 0.95f, 2.93f), Vec3(-6, 0, 0), pal.dark, 300, keel);
  b.s.parts[cockpit].critical = true;
  b.add("CANOPY", R::Glass, M_RBOX, Vec3(0, 1.20f, -3.77f), Vec3(1.38f, 0.40f, 1.62f),
        Vec3(-9, 0, 0), pal.glass, 63, cockpit, -1, MAT_GLASS);
  b.add("CANOPY GUARD", R::Detail, M_RBOX, Vec3(0, 1.44f, -3.72f), Vec3(0.088f, 0.10f, 1.44f),
        Vec3(-9, 0, 0), steel, 16, cockpit, -1, MAT_ALLOY);
  int reactor = b.add("REACTOR CORE", R::Reactor, M_PRISM, Vec3(0, -0.04f, 0.84f), Vec3(1.37f, 1.36f, 1.54f),
                      Z, pal.glow, 155, keel);
  b.s.parts[reactor].internal = b.s.parts[reactor].critical = true;
  int shield = b.add("SHIELD GENERATOR", R::ShieldGen, M_PRISM, Vec3(0, 0.08f, 4.24f), Vec3(1.0f, 0.8f, 1.1f),
                     Z, pal.glow, 91, keel);
  b.s.parts[shield].internal = true;
  int array = b.add("TARGETING ARRAY", R::Sensor, M_RBOX, Vec3(0, 0.19f, -5.63f), Vec3(1.16f, 0.34f, 0.51f),
        Z, pal.dark, 42, cockpit);
  for (int i = 0; i < 3; ++i)
    b.add("TARGETING APERTURE", R::Detail, M_SPHERE, Vec3((i - 1) * 0.30f, 0.20f, -5.89f), Vec3(0.14f),
          Z, pal.glow, 6, array, -1, MAT_EMISSIVE, 0.8f);

  const ShipMeshInfo& spar = shipMeshInfo(M_S_RAIDER_SPAR);
  int root = b.pair("OUTRIGGER ROOT", R::Wing, M_SQPRISM, Vec3(2.28f, -0.16f, 0.16f),
                    Vec3(2.2f, 0.88f, 4.54f), Z, pal.hull2, 150, keel, keel);
  b.w2(root, 0.4f, 0.3f, 1.15f);
  int fork = b.pair("FORWARD SPAR", R::Wing, M_S_RAIDER_SPAR, spar.center + Vec3(2.83f, 0, 0),
                    spar.size, Z, armor, 106, root, root + 1);
  b.w2(fork, 0.65f, 0.5f, 1.2f);
  for (int i = 0; i < 5; ++i) {
    float z = -6.8f + 1.74f * i;
    // Keep the cap embedded in the spar while its exposed face sits outside the spar hitbox.
    float bottom = 0.265f + 0.034f * i, top = 0.51f + 0.014f * i;
    b.pair("SPAR CAP", R::Skin, M_ACCESS_PANEL, Vec3(2.83f, (bottom + top) * 0.5f, z),
           Vec3(1.04f, top - bottom, 1.44f), Z, i <= 1 ? pal.accent * 0.68f : pal.hull2,
           34, fork, fork + 1, i == 2 ? MAT_STENCIL : MAT_ACCESS);
    b.pair("OUTRIGGER ACCESS PANEL", R::Skin, M_RBOX, Vec3(3.47f, -0.19f, z),
           Vec3(0.18f, 0.66f, 1.42f), Z, pal.hull, 29, fork, fork + 1);
  }
  int retro = b.pair("TIP MANEUVERING JET", R::RCS, M_MUZZLE, Vec3(2.83f, -0.19f, -8.32f),
                     Vec3(0.61f, 0.57f, 1.32f), Z, steel, 32, fork, fork + 1, MAT_ALLOY);
  b.w2(retro, 1.1f, 1.35f, 1.1f);
  int mount = b.pair("WEAPON PYLON", R::CannonMount, M_SQPRISM, Vec3(3.63f, -0.57f, -0.64f),
                     Vec3(0.66f, 0.83f, 1.84f), Z, pal.dark, 70, root, root + 1);
  buildCannon(b, pal, 0, w0, mount, Vec3(3.66f, -1.07f, -0.92f));
  buildCannon(b, pal, 1, w1, mount + 1, Vec3(3.66f, -1.07f, -0.92f));

  int pylon = b.pair("ENGINE PYLON", R::EnginePylon, M_SQPRISM, Vec3(2.48f, 0.04f, 4.51f),
                     Vec3(2.14f, 0.85f, 3.7f), Z, pal.hull2, 91, keel, keel);
  int core = b.pair("ENGINE NACELLE", R::EngineCore, M_SQPRISM, Vec3(3.47f, 0.14f, 4.67f),
                    Vec3(2.02f, 2.11f, 4.54f), Z, armor, 165, pylon, pylon + 1);
  const ShipMeshInfo& nozzle = shipMeshInfo(M_S_NOZZLE);
  int exhaust = b.pair("ENGINE NOZZLE", R::EngineNozzle, M_S_NOZZLE, Vec3(3.47f, 0.14f, 7.34f), nozzle.size,
                       Z, steel, 77, core, core + 1, MAT_DUCT);
  b.pair("INJECTOR PLATE", R::EngineAux, M_CYL, Vec3(3.47f, 0.14f, 6.70f), Vec3(1.18f, 1.18f, 0.06f),
         Z, pal.glow, 25, exhaust, exhaust + 1, MAT_EMISSIVE, 0.3f);
  int jets = b.pair("DRIVE MANEUVERING JET", R::RCS, M_MUZZLE, Vec3(4.48f, 0.19f, 5.43f),
                    Vec3(0.46f, 0.46f, 0.52f), Vec3(0, -90, 0), steel, 34, core, core + 1, MAT_ALLOY);
  b.w2(jets, 1.4f, 1.65f, 1.9f);
  for (int i = 0; i < 7; ++i)
    b.pair("DRIVE RADIATOR VANE", R::EngineAux, M_RBOX, Vec3(3.45f, 1.22f, 3.32f + i * 0.39f),
           Vec3(1.42f, 0.16f, 0.125f), Vec3(14, 0, 0), steel, 8, core, core + 1, MAT_ALLOY);
  for (int i = 0; i < 4; ++i) {
    float z = -0.78f + i * 1.37f;
    b.pair("DORSAL ARMOR", R::Skin, M_RBOX, Vec3(0.81f, 1.0f - 0.026f * i, z),
           Vec3(1.18f, 0.14f, 1.28f), Z, i == 1 ? pal.accent * 0.68f : pal.hull2, 43, keel, keel);
  }
  for (int sign : {-1, 1})
    addAccessHatch(b, cockpit, Vec3(sign * 1.16f, 0.90f, -3.82f), Vec3(0.76f, 0.14f, 1.73f),
                   pal.hull2, pal.glow, Vec3(-7, sign * 5.0f, sign * -10.0f));
  addServiceBay(b, keel, "REACTOR ACCESS GRILLE", Vec3(0, 1.06f, 1.50f),
                Vec3(0.98f, 0.26f, 2.31f), steel * 0.65f, pal.glow);
  for (int side = 0; side < 2; ++side) {
    float sign = side == 0 ? -1.0f : 1.0f;
    addServiceBay(b, core + side, "DRIVE INTAKE GRILLE", Vec3(sign * 4.51f, 0.12f, 3.96f),
                  Vec3(1.30f, 0.24f, 1.65f), steel * 0.58f, pal.glow, -sign * 90.0f);
  }
  b.pair("RUNNING LIGHT", R::Light, M_RBOX, Vec3(3.02f, 0.16f, -7.87f), Vec3(0.14f, 0.08f, 0.35f),
         Z, pal.glow, 6, fork, fork + 1, MAT_EMISSIVE, 1.8f);
}

} // namespace

void Ship::buildKestrel(const Palette& pal, int w0, int w1, uint32_t seed, LandingGear gear) {
  Builder b(*this, seed, gear);
  const Vec3 Z(0, 0, 0);
  using R = Role;
  // a part whose mesh was modelled in ship space: it goes where its mesh says it belongs
  auto S = [&](const std::string& name, Role role, int mesh, Vec3 color, float hp, int parent, int sys = -1, int material = MAT_HULL, Vec3 offset = Vec3()) {
    const ShipMeshInfo& mi = shipMeshInfo(mesh);
    return b.add(name, role, mesh, mi.center + offset, mi.size, Z, color, hp, parent, sys, material);
  };

  // ---------------------------------------------------------------- fuselage: one continuous body in five sections.
  // These are the structural frame; the painted skin is the layer of plates added further down.
  const Vec3 frame(0.13f, 0.135f, 0.15f);
  int keel = S("KEEL", R::Hull, M_S_MID, frame, 320, -1, -1, MAT_STRUCT);
  parts[keel].critical = true;
  int fwd = S("FORWARD FUSELAGE", R::Hull, M_S_FWD, frame, 200, keel, -1, MAT_STRUCT);
  int nose = S("NOSE CONE", R::Hull, M_S_NOSE, pal.hull2, 90, fwd);
  b.add("SENSOR PROBE", R::Sensor, M_CYL, Vec3(0, -0.08f, -9.62f), Vec3(0.20f, 0.14f, 0.14f), Z, pal.dark, 14, nose);
  int aft = S("AFT FUSELAGE", R::Hull, M_S_AFT, frame, 240, keel, -1, MAT_STRUCT);
  int tail = S("TAIL BOOM", R::Hull, M_S_TAIL, frame, 90, aft, -1, MAT_STRUCT);
  int reactor = b.add("REACTOR CORE", R::Reactor, M_SPHERE, Vec3(0, 0, 0.6f), Vec3(1.2f), Z, pal.glow, 170, keel, -1, MAT_EMISSIVE, 2.0f);
  parts[reactor].internal = true; parts[reactor].critical = true;
  int shgen = b.add("SHIELD GENERATOR", R::ShieldGen, M_PRISM, Vec3(0, 0, 4.2f), Vec3(0.9f, 0.9f, 1.2f), Z, pal.glow, 90, aft);
  parts[shgen].internal = true;

  // ---------------------------------------------------------------- cockpit
  int tub = S("COCKPIT", R::Cockpit, M_S_SILL, pal.dark, 400, fwd);
  parts[tub].critical = true;
  int glass = S("CANOPY", R::Glass, M_S_CANOPY, pal.glass, 60, tub, -1, MAT_GLASS);
  b.add("CANOPY BOW", R::Detail, M_RBOX, Vec3(0, 0.97f, -4.75f), Vec3(1.02f, 0.23f, 0.05f), Vec3(-12, 0, 0), pal.dark, 20, glass);
  b.add("CANOPY BOW", R::Detail, M_RBOX, Vec3(0, 0.98f, -3.3f), Vec3(0.94f, 0.18f, 0.05f), Vec3(8, 0, 0), pal.dark, 20, glass);

  // ---------------------------------------------------------------- dorsal
  int spine = S("DORSAL SPINE", R::Hull, M_S_SPINE, pal.hull, 110, keel);
  auto mountDorsalFin = [&](const char* name, float z, Vec3 size, float hp) {
    // Seat the entire root below the crown, including its lowest end on the taper.
    float root = std::min(shipSpineTop(z - size.z * 0.5f), shipSpineTop(z + size.z * 0.5f));
    b.add(name, R::Sensor, M_FIN, Vec3(0, root + size.y * 0.5f - 0.035f, z), size, Z, pal.dark, hp, spine);
  };
  mountDorsalFin("COMM MAST", 2.4f, Vec3(0.05f, 0.75f, 0.5f), 10);
  b.add("SENSOR DISH", R::Sensor, M_SPHERE, Vec3(0, shipSpineTop(0.6f) + 0.07f, 0.6f),
        Vec3(0.5f, 0.22f, 0.9f), Z, pal.dark, 14, spine);
  float stripePitch = std::atan2(shipSpineTop(2.8f) - shipSpineTop(4.0f), 1.2f) * 180.0f / PI;
  b.add("SPINE STRIPE", R::Detail, M_RBOX, Vec3(0, shipSpineTop(3.4f) + 0.006f, 3.4f),
        Vec3(0.15f, 0.045f, 1.2f), Vec3(stripePitch, 0, 0), pal.accent, 10, spine);

  // ---------------------------------------------------------------- fittings

  b.add("VENTRAL SENSOR POD", R::Sensor, M_SPHERE, Vec3(0, -0.72f, -3.6f), Vec3(0.55f, 0.36f, 1.1f), Z, pal.dark, 25, fwd);
  b.pair("PITOT TUBE", R::Detail, M_CYL, Vec3(0.91f, 0.06f, -9.13f), Vec3(0.055f, 0.055f, 0.36f), Z, pal.dark, 6, nose, nose);
  b.pair("FORMATION LIGHT", R::Light, M_RBOX, Vec3(1.25f, 0.42f, -1.2f), Vec3(0.03f, 0.05f, 0.9f), Z, pal.glow, 6, keel, keel, MAT_EMISSIVE, 1.5f);
  int canard = b.pair("CANARD", R::Control, M_WING_R, Vec3(1.22f, -0.22f, -5.08f), Vec3(0.62f, 0.15f, 1.35f), Z, pal.hull2, 30, fwd, fwd);
  b.w2(canard, 1.2f, 0.2f, 0.3f);
  int noseRcs = b.pair("NOSE RCS", R::RCS, M_CYL, Vec3(0.62f, 0.05f, -7.0f), Vec3(0.2f, 0.2f, 0.1f), Vec3(0, 78, 0), pal.dark, 30, fwd, fwd);
  b.w2(noseRcs, 1.5f, 1.5f, 0);
  int aftRcs = b.pair("AFT MANEUVERING JET", R::RCS, M_CYL, Vec3(1.2f, -0.52f, 5.6f), Vec3(0.24f, 0.24f, 0.12f), Vec3(40, 90, 0), pal.dark, 28, aft, aft);
  b.w2(aftRcs, 0.8f, 1.0f, 0.3f);

  // ---------------------------------------------------------------- wings
  auto wingPair = [&](const char* name, int section, Vec3 color, float hp, int pp, int ps) {
    int port = S(std::string("PORT ") + name, R::Wing, M_S_WING0 + 2 * section, color, hp, pp, 0);
    S(std::string("STBD ") + name, R::Wing, M_S_WING0 + 2 * section + 1, color, hp, ps, 1);
    return port;
  };
  int wroot = wingPair("WING ROOT", 0, pal.hull2, 150, keel, keel);
  b.w2(wroot, 0.3f, 0.3f, 1.0f);
  int wmid = wingPair("WING MID", 1, pal.hull2, 105, wroot, wroot + 1);
  b.w2(wmid, 0.3f, 0.3f, 1.5f);
  int wtip = wingPair("WING TIP", 2, pal.hull2, 70, wmid, wmid + 1);
  b.w2(wtip, 0.3f, 0.3f, 2.0f);
  int winglet = b.pair("WINGLET", R::Fin, M_FIN, Vec3(8.18f, -0.01f, 2.55f), Vec3(0.10f, 0.44f, 1.08f), Vec3(0, 0, -22), pal.hull2, 35, wtip, wtip + 1);
  b.w2(winglet, 0, 0.6f, 0.3f);
  int aileron = b.pair("AILERON", R::Control, M_RBOX, Vec3(5.05f, -0.25f, 3.2f), Vec3(2.3f, 0.05f, 0.42f), Vec3(0, 5, 0), pal.hull2, 30, wmid, wmid + 1);
  b.w2(aileron, 0, 0, 1.5f);
  int flap = b.pair("FLAP", R::Control, M_RBOX, Vec3(2.5f, -0.25f, 3.56f), Vec3(2.2f, 0.06f, 0.5f), Vec3(0, 10.5f, 0), pal.hull2, 35, wroot, wroot + 1);
  b.w2(flap, 0.6f, 0, 0.3f);
  int pod = b.pair("WINGTIP RCS POD", R::RCS, M_NACELLE, Vec3(8.33f, -0.25f, 2.1f), Vec3(0.34f, 0.34f, 1.5f), Z, pal.dark, 45, wtip, wtip + 1);
  b.w2(pod, 0, 1.0f, 2.0f);
  int strake = b.pair("WING STRAKE", R::Wing, M_WING_R, Vec3(1.50f, -0.25f, -4.68f), Vec3(1.02f, 0.29f, 1.9f), Z, pal.hull, 50, keel, keel);
  b.w2(strake, 0.3f, 0, 0.2f);
  int rail = b.pair("STORES RAIL", R::Detail, M_SQPRISM, Vec3(5.4f, -0.46f, 2.1f), Vec3(0.1f, 0.2f, 1.3f), Z, pal.dark, 16, wmid, wmid + 1);
  b.pair("ECM POD", R::Sensor, M_NACELLE, Vec3(5.4f, -0.7f, 2.0f), Vec3(0.3f, 0.3f, 1.9f), Z, pal.hull2, 22, rail, rail + 1);
  int nav = b.pair("NAV LIGHT", R::Light, M_SPHERE, Vec3(8.26f, 0.18f, 2.84f), Vec3(0.14f), Z, Vec3(0.1f, 1.0f, 0.2f), 5, winglet, winglet + 1, MAT_EMISSIVE, 4.0f);
  parts[nav].color = Vec3(1.0f, 0.08f, 0.05f); // port is red, starboard green
  int pylonW = b.pair("WEAPON PYLON", R::CannonMount, M_SQPRISM, Vec3(3.0f, -0.7f, -0.1f), Vec3(0.22f, 0.55f, 1.7f), Z, pal.dark, 70, wroot, wroot + 1);

  // ---------------------------------------------------------------- engines: pods above the wing roots
  const float ex = 2.45f, ey = 0.62f;
  auto E = [&](const std::string& name, Role role, int mesh, Vec3 color, float hp, int pp, int ps, int material = MAT_HULL) {
    const ShipMeshInfo& mi = shipMeshInfo(mesh);
    int i = b.add("PORT " + name, role, mesh, Vec3(-ex, ey, mi.center.z), mi.size, Z, color, hp, pp, 0, material);
    b.add("STBD " + name, role, mesh, Vec3(ex, ey, mi.center.z), mi.size, Z, color, hp, ps, 1, material);
    return i;
  };
  int epyl = b.pair("ENGINE PYLON", R::EnginePylon, M_SQPRISM, Vec3(1.55f, 0.55f, 4.7f), Vec3(1.2f, 0.6f, 3.2f), Z, pal.hull, 90, aft, aft);
  int nac = E("ENGINE NACELLE", R::EngineCore, M_S_NACELLE, pal.hull, 160, epyl, epyl + 1);
  const ShipMeshInfo& shoulderMesh = shipMeshInfo(M_S_ENGINE_SHOULDER);
  int shoulder = b.pair("PROPULSION SHOULDER", R::Skin, M_S_ENGINE_SHOULDER,
                        shoulderMesh.center + Vec3(1.40f, 0, 0), shoulderMesh.size,
                        Z, pal.hull2, 52, epyl, epyl + 1);
  int jacket = E("ENGINE ARMOR JACKET", R::Skin, M_S_ENGINE_JACKET, pal.hull, 48, nac, nac + 1);
  int intake = E("ENGINE INTAKE", R::EngineAux, M_S_INTAKE, pal.hull2, 50, nac, nac + 1, MAT_DUCT);
  b.pair("INTAKE SPIKE", R::EngineAux, M_CONE, Vec3(ex, ey, 2.72f), Vec3(0.62f, 0.62f, 1.0f), Z, pal.dark, 30, intake, intake + 1);
  int noz = E("ENGINE NOZZLE", R::EngineNozzle, M_S_NOZZLE, Vec3(0.21f, 0.20f, 0.19f), 75, nac, nac + 1, MAT_DUCT);
  b.pair("INJECTOR PLATE", R::EngineAux, M_CYL, Vec3(ex, ey, 6.76f), Vec3(1.18f, 1.18f, 0.06f), Z, pal.glow, 25, noz, noz + 1, MAT_EMISSIVE, 0.3f);
  b.pair("NACELLE STRAKE", R::EngineAux, M_FIN, Vec3(ex + 0.62f, ey + 0.72f, 5.3f), Vec3(0.05f, 0.34f, 2.2f), Vec3(0, 0, -40), pal.hull2, 20, nac, nac + 1);
  b.pair("NACELLE STRAKE", R::EngineAux, M_FIN, Vec3(ex + 0.62f, ey - 0.72f, 5.3f), Vec3(0.05f, 0.34f, 2.2f), Vec3(0, 0, -140), pal.hull2, 20, nac, nac + 1);

  // ---------------------------------------------------------------- tail
  int stab = b.pair("TAIL FIN", R::Fin, M_FIN, Vec3(1.05f, 0.91f, 5.55f), Vec3(0.18f, 0.66f, 2.65f), Vec3(0, 0, -32), pal.hull, 65, aft, aft);
  b.w2(stab, 1.0f, 1.5f, 0);
  b.pair("FIN STRIPE", R::Detail, M_RBOX, Vec3(1.19f, 1.13f, 6.26f), Vec3(0.15f, 0.10f, 0.48f), Vec3(0, 0, -32), pal.accent, 8, stab, stab + 1);
  int vfin = b.add("VENTRAL FIN", R::Fin, M_FIN, Vec3(0, -0.82f, 5.4f), Vec3(0.14f, 0.42f, 1.9f), Vec3(0, 0, 180), pal.hull2, 45, aft);
  b.w(vfin, 0, 1.0f, 0);
  int tailRcs = b.add("TAIL RCS CLUSTER", R::RCS, M_S_NOZZLE, Vec3(0, 0.16f, 7.72f), Vec3(0.42f, 0.42f, 0.4f), Z, Vec3(0.21f, 0.20f, 0.19f), 45, tail, -1, MAT_DUCT);
  b.w(tailRcs, 2.0f, 2.0f, 0);
  b.add("TAIL BEACON", R::Light, M_SPHERE, Vec3(0, 0.55f, 7.3f), Vec3(0.12f), Z, Vec3(1, 1, 1), 5, tail, -1, MAT_EMISSIVE, 4.0f);

  // ================================================================ detail: several hundred small parts, each with its own hit box
  // ---- skin: the fuselage is covered in separate plates; shoot one off and the frame beneath shows
  static const char* sectorName[SKIN_SECTORS] = {"STBD", "STBD UPPER", "DORSAL", "PORT UPPER", "PORT", "PORT LOWER", "VENTRAL", "STBD LOWER"};
  for (int band = 0; band < SKIN_BANDS; ++band)
    for (int sec = 0; sec < SKIN_SECTORS; ++sec) {
      if (!skinPlateExists(band, sec)) continue;
      int mesh = M_S_ARMOR0 + band * SKIN_SECTORS + sec;
      float zc = shipMeshInfo(mesh).center.z;
      int parent = zc < -7.4f ? nose : (zc < -2.4f ? fwd : (zc < 3.0f ? keel : (zc < 6.0f ? aft : tail)));
      Vec3 col = b.rng.chance(0.22f) ? pal.hull2 : pal.hull;
      S(std::string("SKIN PLATE ") + sectorName[sec] + " " + std::to_string(band + 1), R::Skin, mesh, col, 40, parent);
    }
  // ---- wings: skin panels above and below each section
  const int wingParts[] = {wroot, wmid, wtip};
  for (int side = 0; side < 2; ++side) {
    int plate = M_S_WING_PLATE0 + side * WING_PLATES_PER_SIDE;
    for (int section = 0; section < 3; ++section) {
      int count = section == 2 ? 4 : 12;
      for (int i = 0; i < count; ++i) {
        Vec3 color = b.rng.chance(0.25f) ? pal.hull2 : pal.hull;
        int number = plate - M_S_WING_PLATE0 - side * WING_PLATES_PER_SIDE + 1;
        bool stencil = section == 1 && i == 11;
        if (section == 2 && i == 1) color = pal.accent;
        S(std::string(sideName(side)) + " WING SKIN " + std::to_string(number),
          R::Skin, plate, stencil ? pal.hull2 : color, 20, wingParts[section] + side, side,
          stencil ? MAT_STENCIL : MAT_HULL);
        ++plate;
      }
    }
  }
  for (int side = 0; side < 2; ++side) {
    float sx = side == 0 ? -1.0f : 1.0f;
    const char* sn = sideName(side);
    for (int i = 0; i < 4; ++i) // static dischargers along the trailing edge
      b.add(std::string(sn) + " STATIC WICK", R::Detail, M_CYL, Vec3(sx * (4.3f + 0.75f * i), -0.25f, 3.22f - 0.05f * i), Vec3(0.02f, 0.02f, 0.4f), Z, pal.dark, 2, wmid + side, side);
    for (int i = 0; i < 3; ++i) // flap-track fairings under the wing
      b.add(std::string(sn) + " FLAP TRACK FAIRING", R::Detail, M_POD, Vec3(sx * (1.9f + 1.25f * i), -0.46f + 0.03f * i, 2.95f - 0.08f * i), Vec3(0.13f, 0.16f, 1.0f), Z, pal.hull2, 8, (i < 2 ? wroot : wmid) + side, side);
    b.add(std::string(sn) + " WING FENCE", R::Detail, M_FIN, Vec3(sx * 3.72f, -0.02f, 1.6f), Vec3(0.05f, 0.12f, 1.5f), Z, pal.hull2, 6, wroot + side, side);
    // manoeuvring jets on the wingtip pod and around the nose
    static const float jet[3][3] = {{0, 90, 0}, {0, -90, 0}, {0, 0, 1}};
    for (int j = 0; j < 3; ++j) {
      Vec3 dir = j == 2 ? Vec3(sx, 0, 0) : Vec3(0, j == 0 ? 1.0f : -1.0f, 0);
      int q = b.add(std::string(sn) + " WINGTIP JET", R::Detail, M_S_NOZZLE, Vec3(sx * 8.33f, -0.25f, 1.75f + 0.3f * j) + dir * 0.19f, Vec3(0.13f, 0.13f, 0.14f), Z, Vec3(0.21f, 0.20f, 0.19f), 4, pod + side, side, MAT_DUCT);
      b.orient(q, lookRotation(-dir, Vec3(0, 0, 1)));
      (void)jet;
    }
    // engine: nozzle petals and their actuators, intake guide vanes, frame rings, plumbing
    Vec3 axis(sx * ex, ey, 0);
    for (int i = 0; i < 12; ++i) {
      float a = 2 * PI * (i + 0.5f) / 12;
      Vec3 rad(std::cos(a), std::sin(a), 0);
      int petal = b.add(std::string(sn) + " NOZZLE PETAL", R::EngineAux, M_RBOX, axis + rad * 0.735f + Vec3(0, 0, 7.42f), Vec3(0.34f, 0.022f, 1.16f), Z, Vec3(0.11f, 0.11f, 0.115f), 5, noz + side, side);
      b.orient(petal, axisAngle(Vec3(0, 0, 1), a - PI * 0.5f) * axisAngle(Vec3(1, 0, 0), radians(9.5f)));
      float a2 = 2 * PI * i / 12;
      b.add(std::string(sn) + " PETAL ACTUATOR", R::Detail, M_CYL, axis + Vec3(std::cos(a2), std::sin(a2), 0) * 0.85f + Vec3(0, 0, 6.95f), Vec3(0.045f, 0.045f, 0.62f), Z, Vec3(0.3f, 0.31f, 0.33f), 3, noz + side, side);
    }
    for (int i = 0; i < 6; ++i) {
      float a = 2 * PI * i / 6;
      int vane = b.add(std::string(sn) + " INTAKE VANE", R::EngineAux, M_RBOX, axis + Vec3(std::cos(a), std::sin(a), 0) * 0.34f + Vec3(0, 0, 2.95f), Vec3(0.03f, 0.44f, 0.4f), Z, pal.dark, 5, intake + side, side);
      b.orient(vane, axisAngle(Vec3(0, 0, 1), a - PI * 0.5f));
    }
    for (int i = 0; i < 2; ++i)
      b.add(std::string(sn) + " NACELLE FRAME RING", R::EngineAux, M_RING, axis + Vec3(0, 0, 3.55f + 2.8f * i), Vec3(1.79f - 0.1f * i, 1.79f - 0.1f * i, 0.07f), Z, pal.hull2, 14, nac + side, side);
    for (int i = 0; i < 3; ++i) {
      float a = radians(230.0f + 25.0f * i);
      b.add(std::string(sn) + " COOLANT PIPE", R::Detail, M_CYL, axis + Vec3(std::cos(a) * sx, std::sin(a), 0) * 0.905f + Vec3(0, 0, 4.9f), Vec3(0.06f, 0.06f, 2.5f), Z, Vec3(0.3f, 0.31f, 0.33f), 4, nac + side, side);
    }
    // tail fin: rudder, tip pod, leading-edge strip
    const Part fin = parts[stab + side];
    int rud = b.add(std::string(sn) + " RUDDER", R::Control, M_RBOX, fin.pos + rotate(fin.rot, Vec3(0, -0.13f, 1.08f)), Vec3(0.12f, 0.34f, 0.42f), Z, pal.hull2, 22, stab + side, side);
    b.orient(rud, fin.rot);
    b.w(rud, 0, 0.8f, 0);
    int tp = b.add(std::string(sn) + " FIN TIP POD", R::Sensor, M_POD, fin.pos + rotate(fin.rot, Vec3(0, 0.32f, 0.85f)), Vec3(0.13f, 0.13f, 0.9f), Z, pal.dark, 8, stab + side, side);
    b.orient(tp, fin.rot);
    // fuselage sides
    for (int i = 0; i < 3; ++i) {
      static const float bz[3] = {-8.3f, -6.3f, 2.3f};
      b.add(std::string(sn) + " SENSOR BLISTER", R::Sensor, M_SPHERE, Vec3(sx * (i == 0 ? 1.05f : (i == 1 ? 1.16f : 1.42f)), 0.12f, bz[i]), Vec3(0.12f, 0.3f, 0.5f), Z, pal.dark, 6, i < 2 ? fwd : keel, side);
    }
    for (int i = 0; i < 4; ++i)
      b.add(std::string(sn) + " HEAT LOUVRE", R::Detail, M_RBOX, Vec3(sx * 1.44f, 0.3f, 3.5f + 0.34f * i), Vec3(0.05f, 0.34f, 0.2f), Vec3(0, sx * 25.0f, 0), pal.dark, 4, aft, side);
    for (int i = 0; i < 2; ++i)
      b.add(std::string(sn) + " COUNTERMEASURE DISPENSER", R::Detail, M_RBOX, Vec3(sx * 0.55f, -0.8f, 4.3f + 0.7f * i), Vec3(0.34f, 0.08f, 0.44f), Z, pal.dark, 8, aft, side);
    b.add(std::string(sn) + " CANOPY RAIL", R::Detail, M_CYL, Vec3(sx * 0.62f, 0.86f, -3.9f), Vec3(0.045f, 0.045f, 3.0f), Vec3(2.5f, 0, 0), pal.dark, 6, tub, side);
    b.add(std::string(sn) + " STRAKE VORTEX TAB", R::Detail, M_FIN, Vec3(sx * 1.18f, 0.48f, -4.9f), Vec3(0.03f, 0.2f, 0.5f), Vec3(0, 0, sx * -55.0f), pal.hull2, 4, fwd, side);
  }
  // ---- centreline fittings
  {
    static const float dz[3] = {-1.4f, 4.3f, 5.5f}, vz[3] = {-5.6f, -0.8f, 3.2f};
    for (float z : dz) mountDorsalFin("DORSAL ANTENNA", z, Vec3(0.035f, 0.42f, 0.4f), 5);
    for (int i = 0; i < 3; ++i) b.add("VENTRAL ANTENNA", R::Sensor, M_FIN, Vec3(0, i == 0 ? -0.8f : -1.08f, vz[i]), Vec3(0.035f, 0.38f, 0.4f), Vec3(0, 0, 180), pal.dark, 5, i == 0 ? fwd : keel);
    for (int i = 0; i < 2; ++i) {
      int j = b.add(i ? "NOSE JET VENTRAL" : "NOSE JET DORSAL", R::RCS, M_S_NOZZLE, Vec3(0, i ? -0.42f : 0.3f, -8.7f), Vec3(0.14f, 0.14f, 0.14f), Z, Vec3(0.21f, 0.20f, 0.19f), 12, nose, -1, MAT_DUCT);
      b.orient(j, lookRotation(Vec3(0, i ? 1.0f : -1.0f, 0), Vec3(0, 0, 1)));
      b.w(j, 1.0f, 0, 0);
    }
    b.add("TARGETING TURRET", R::Sensor, M_SPHERE, Vec3(0, 0.6f, -6.35f), Vec3(0.26f), Z, Vec3(0.25f, 0.18f, 0.1f), 10, fwd, -1, MAT_GLASS);
    b.add("REFUELLING PROBE", R::Detail, M_CYL, Vec3(0.52f, 0.5f, -6.9f), Vec3(0.045f, 0.045f, 1.3f), Vec3(-3, -4, 0), pal.dark, 5, fwd);
    b.add("PROBE TIP", R::Detail, M_MUZZLE, Vec3(0.565f, 0.535f, -7.58f), Vec3(0.09f, 0.09f, 0.12f), Vec3(-3, -4, 0), Vec3(0.3f, 0.31f, 0.33f), 3, fwd);
    b.add("CANOPY BOW", R::Detail, M_RBOX, Vec3(0, 1.03f, -4.0f), Vec3(1.1f, 0.22f, 0.04f), Z, pal.dark, 20, glass);
    b.add("EJECTION SEAT RAIL", R::Detail, M_RBOX, Vec3(0, 1.0f, -2.75f), Vec3(0.3f, 0.5f, 0.12f), Vec3(14, 0, 0), pal.dark, 12, tub);
    b.add("TAIL HOOK", R::Detail, M_CYL, Vec3(0, -0.5f, 6.5f), Vec3(0.05f, 0.05f, 1.3f), Vec3(-8, 0, 0), Vec3(0.3f, 0.31f, 0.33f), 6, tail);
    b.add("LANDING LIGHT", R::Light, M_SPHERE, Vec3(0, -0.62f, -6.1f), Vec3(0.12f), Z, Vec3(1.0f, 0.95f, 0.8f), 4, fwd, -1, MAT_EMISSIVE, 2.5f);
    b.add("BELLY BEACON", R::Light, M_SPHERE, Vec3(0, -0.9f, 1.8f), Vec3(0.11f), Z, Vec3(1.0f, 0.15f, 0.1f), 4, keel, -1, MAT_EMISSIVE, 4.0f);
    for (int i = 0; i < 2; ++i) b.add("FUEL DUMP PIPE", R::Detail, M_TUBE, Vec3(i ? 0.25f : -0.25f, -0.2f, 7.55f), Vec3(0.07f, 0.07f, 0.5f), Vec3(0, 180, 0), Vec3(0.3f, 0.31f, 0.33f), 4, tail);

  }

  // Exposed service modules are separate parts so hoses, clamps and the
  // radiator slats can be shot away without taking the whole engine offline.
  const Vec3 titanium(0.29f, 0.28f, 0.26f), oxidizedCopper(0.26f, 0.12f, 0.063f);
  int exchanger = b.pair("HEAT EXCHANGER", R::Detail, M_SQPRISM, Vec3(3.32f, 0.21f, 4.75f),
                         Vec3(0.40f, 0.74f, 2.46f), Z, pal.dark, 22, jacket, jacket + 1);
  int manifold = b.pair("SERVICE MANIFOLD", R::Detail, M_SQPRISM, Vec3(1.52f, 0.82f, 0.08f),
                        Vec3(0.55f, 0.21f, 1.50f), Z, pal.dark, 16, shoulder, shoulder + 1);
  for (int i = 0; i < 9; ++i)
    b.pair("RADIATOR SLAT " + std::to_string(i + 1), R::Detail, M_RBOX,
           Vec3(3.52f, 0.23f, 3.76f + 0.24f * i), Vec3(0.17f, 0.61f, 0.075f),
           Vec3(17, 0, 0), titanium, 4, exchanger, exchanger + 1, MAT_ALLOY);
  for (int i = 0; i < 3; ++i) {
    float x = 1.34f + 0.18f * i;
    int line = b.pair("MANIFOLD LINE " + std::to_string(i + 1), R::Detail, M_CYL,
                      Vec3(x, 0.97f, 0.16f), Vec3(0.065f, 0.065f, 1.23f), Z,
                      i == 1 ? oxidizedCopper : titanium, 6, manifold, manifold + 1, MAT_ALLOY);
    for (int end = -1; end <= 1; end += 2)
      b.pair("LINE COUPLING", R::Detail, M_PRISM, Vec3(x, 0.97f, 0.16f + 0.54f * end),
             Vec3(0.11f, 0.11f, 0.16f), Z, titanium * 0.62f, 5, line, line + 1, MAT_ALLOY);
  }
  int bus = b.pair("WING POWER BUS", R::Detail, M_SQPRISM, Vec3(4.63f, -0.035f, 2.62f),
                   Vec3(1.69f, 0.15f, 0.22f), Vec3(0, 3, 0), pal.dark, 15, wmid, wmid + 1);
  for (int i = 0; i < 5; ++i)
    b.pair("BUS CONNECTOR " + std::to_string(i + 1), R::Detail, M_RBOX,
           Vec3(4.02f + 0.30f * i, 0.047f, 2.62f - 0.016f * i), Vec3(0.14f, 0.09f, 0.25f),
           Vec3(0, 3, 0), i == 1 ? pal.accent : titanium, 5, bus, bus + 1,
           i == 1 ? MAT_HULL : MAT_ALLOY);
  for (int side = 0; side < 2; ++side) {
    float sign = side == 0 ? -1.0f : 1.0f;
    addServiceBay(b, jacket + side, "DRIVE ACCESS GRILLE", Vec3(sign * 2.45f, 1.63f, 4.84f),
                  Vec3(1.34f, 0.29f, 2.18f), titanium * 0.7f, pal.glow);
    addServiceBay(b, wmid + side, "WING SERVICE GRILLE", Vec3(sign * 4.69f, -0.071f, 0.37f),
                  Vec3(0.88f, 0.19f, 1.61f), titanium * 0.57f, pal.glow);
  }

  for (int sign : {-1, 1}) {
    addAccessHatch(b, nose, Vec3(sign * 0.52f, 0.36f, -8.14f), Vec3(0.64f, 0.12f, 1.44f),
                   pal.hull2, pal.glow, Vec3(-6, sign * 6.0f, sign * -11.0f));
    addAccessHatch(b, fwd, Vec3(sign * 0.91f, 0.595f, -5.65f), Vec3(0.47f, 0.12f, 1.05f),
                   pal.hull2, pal.glow, Vec3(-9, sign * 4.0f, sign * -21.0f));
  }

  for (int side = 0; side < 2; ++side) {
    float sign = side == 0 ? -1.0f : 1.0f;
    addLandingGear(b, pal, keel, std::string(sideName(side)) + " MAIN GEAR",
                   Vec3(sign * 0.96f, -0.73f, 1.62f), Vec3(sign * 1.77f, -2.55f, 2.14f), 0.77f, 1.16f, sign * 18.0f);
  }
  addLandingGear(b, pal, fwd, "NOSE GEAR", Vec3(0, -0.57f, -5.10f), Vec3(0, -2.55f, -5.58f), 0.57f, 0.93f);

  // ---------------------------------------------------------------- weapons
  buildCannon(b, pal, 0, w0, pylonW, Vec3(3.0f, -1.2f, -0.6f));
  buildCannon(b, pal, 1, w1, pylonW + 1, Vec3(3.0f, -1.2f, -0.6f));
}

void Ship::build(const Palette& pal, int w0, int w1, uint32_t seed, ShipType hull, LandingGear gear) {
  type = hull;
  parts.clear();
  weapon[0] = w0; weapon[1] = w1;
  glow = pal.glow;
  if (type == ShipType::Freighter) {
    Builder b(*this, seed, gear);
    buildFreighter(b, pal, w0, w1);
  } else if (type == ShipType::Raider) {
    Builder b(*this, seed);
    buildRaider(b, pal, w0, w1);
  } else buildKestrel(pal, w0, w1, seed, gear);

  recompute();
  baseMass = stats.mass;
  baseInertia = stats.inertia;
  baseCom = stats.com;
}

void Ship::recompute() {
  ShipStats& S = stats;
  // ---- mass properties from whatever is still bolted on
  float mass = 0;
  Vec3 com;
  for (auto& p : parts)
    if (p.alive) { mass += p.mass; com += p.pos * p.mass; }
  mass = std::max(mass, 100.0f);
  com = com / mass;
  Vec3 I(0, 0, 0);
  for (auto& p : parts) {
    if (!p.alive) continue;
    Vec3 d = p.pos - com;
    Vec3 s2 = mulv(p.scale, p.scale) * (1.0f / 12.0f);
    I.x += p.mass * (d.y * d.y + d.z * d.z + s2.y + s2.z);
    I.y += p.mass * (d.x * d.x + d.z * d.z + s2.x + s2.z);
    I.z += p.mass * (d.x * d.x + d.y * d.y + s2.x + s2.y);
  }
  S.mass = mass;
  S.com = com;
  S.inertia = Vec3(std::max(I.x, 500.0f), std::max(I.y, 500.0f), std::max(I.z, 500.0f));

  // ---- engines
  for (int e = 0; e < 2; ++e) {
    float pyl = 0, core = 0, noz = 0, auxHp = 0, auxMax = 0;
    for (auto& p : parts) {
      if (p.sys != e) continue;
      if (p.role == Role::EnginePylon) pyl = p.frac();
      else if (p.role == Role::EngineCore) core = p.frac();
      else if (p.role == Role::EngineNozzle) { noz = p.frac(); S.enginePos[e] = p.pos; }
      else if (p.role == Role::EngineAux) { auxMax += p.maxHp; if (p.alive) auxHp += p.hp; }
    }
    float aux = auxMax > 0 ? auxHp / auxMax : 1;
    S.engine[e] = (pyl > 0 && core > 0 && noz > 0) ? (0.25f + 0.75f * core) * (0.25f + 0.75f * noz) * (0.6f + 0.4f * aux) * (0.5f + 0.5f * pyl) : 0.0f;
  }

  // ---- steering authority, RCS, sensors
  float sum[3] = {0, 0, 0}, tot[3] = {0, 0, 0}, rollL = 0, rollR = 0, rollTot = 0;
  float rcsHp = 0, rcsMax = 0, senHp = 0, senMax = 0, hp = 0, hpMax = 0;
  S.reactor = S.shieldGen = 0;
  S.canopy = false;
  bool critLost = false;
  for (auto& p : parts) {
    float f = p.frac();
    tot[0] += p.wPitch; tot[1] += p.wYaw; tot[2] += p.wRoll;
    sum[0] += p.wPitch * f; sum[1] += p.wYaw * f; sum[2] += p.wRoll * f;
    if (p.sys == 0) rollL += p.wRoll * f;
    if (p.sys == 1) rollR += p.wRoll * f;
    if (p.sys >= 0) rollTot += p.wRoll;
    if (p.role == Role::RCS) { rcsMax += p.maxHp; rcsHp += p.alive ? p.hp : 0; }
    if (p.role == Role::Sensor) { senMax += p.maxHp; senHp += p.alive ? p.hp : 0; }
    if (p.role == Role::Reactor) S.reactor = f;
    if (p.role == Role::ShieldGen) S.shieldGen = f;
    if (p.role == Role::Glass) S.canopy = p.alive;
    if (p.role != Role::Light && p.role != Role::Detail && p.role != Role::Skin) { hpMax += p.maxHp; hp += p.alive ? p.hp : 0; }
    if (p.critical && !p.alive) critLost = true;
  }
  for (int a = 0; a < 3; ++a) S.authority[a] = std::max(0.08f, tot[a] > 0 ? sum[a] / tot[a] : 1.0f);
  S.asym = rollTot > 0 ? (rollR - rollL) / (rollTot * 0.5f) : 0;
  S.rcs = std::max(0.15f, rcsMax > 0 ? rcsHp / rcsMax : 1.0f);
  S.sensors = senMax > 0 ? senHp / senMax : 1.0f;
  S.hullIntegrity = hpMax > 0 ? hp / hpMax : 0;

  // ---- weapons
  for (int k = 0; k < 2; ++k) {
    float mount = 0, body = 0, barHp = 0, barMax = 0, auxHp = 0, auxMax = 0;
    for (auto& p : parts) {
      if (p.sys != k) continue;
      if (p.role == Role::CannonMount) mount = p.frac();
      else if (p.role == Role::CannonBody) body = p.frac();
      else if (p.role == Role::CannonBarrel) { barMax += p.maxHp; if (p.alive) barHp += p.hp; }
      else if (p.role == Role::CannonAux) { auxMax += p.maxHp; if (p.alive) auxHp += p.hp; }
    }
    float bar = barMax > 0 ? barHp / barMax : 0, aux = auxMax > 0 ? auxHp / auxMax : 1;
    S.weapon[k] = (mount > 0 && body > 0 && bar > 0) ? (0.1f + 0.25f * body + 0.5f * bar + 0.15f * aux) * (0.6f + 0.4f * mount) : 0.0f;
  }

  S.dead = critLost || S.hullIntegrity < kDeathIntegrity;
}

int Ship::raycast(const Vec3& o, const Vec3& d, float tMax, float& tHit, const int* ignore, int nIgnore) const {
  int best = -1;
  float bestT = tMax;
  for (int i = 0; i < (int)parts.size(); ++i) {
    const Part& p = parts[i];
    if (!p.alive || p.internal) continue;
    bool skip = false;
    for (int k = 0; k < nIgnore; ++k) skip |= ignore[k] == i;
    if (skip) continue;
    Vec3 lo = rotate(p.invRot, o - p.pos), ld = rotate(p.invRot, d);
    Vec3 h = p.scale * 0.5f;
    float t0 = 0, t1 = bestT;
    bool hit = true;
    for (int a = 0; a < 3 && hit; ++a) {
      if (std::fabs(ld[a]) < 1e-9f) {
        if (std::fabs(lo[a]) > h[a]) hit = false;
      } else {
        float inv = 1.0f / ld[a];
        float ta = (-h[a] - lo[a]) * inv, tb = (h[a] - lo[a]) * inv;
        if (ta > tb) std::swap(ta, tb);
        t0 = std::max(t0, ta);
        t1 = std::min(t1, tb);
        if (t0 > t1) hit = false;
      }
    }
    if (hit && t0 <= bestT) { bestT = t0; best = i; }
  }
  tHit = bestT;
  return best;
}

int Ship::nearestPart(const Vec3& pt) const {
  int best = -1;
  float bd = 1e30f;
  for (int i = 0; i < (int)parts.size(); ++i) {
    const Part& p = parts[i];
    if (!p.alive || p.internal) continue;
    Vec3 l = rotate(p.invRot, pt - p.pos), h = p.scale * 0.5f;
    Vec3 q(std::max(std::fabs(l.x) - h.x, 0.0f), std::max(std::fabs(l.y) - h.y, 0.0f), std::max(std::fabs(l.z) - h.z, 0.0f));
    float d = length2(q);
    if (d < bd) { bd = d; best = i; }
  }
  return best;
}

void Ship::subtree(int idx, std::vector<int>& out) const {
  out.clear();
  out.push_back(idx);
  for (size_t k = 0; k < out.size(); ++k)
    for (int i = 0; i < (int)parts.size(); ++i)
      if (parts[i].parent == out[k] && parts[i].alive) out.push_back(i);
}

int Ship::aliveCount() const {
  int n = 0;
  for (auto& p : parts) n += p.alive ? 1 : 0;
  return n;
}
