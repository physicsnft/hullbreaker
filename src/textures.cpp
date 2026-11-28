#include "textures.h"
#include "math.h"
#include <functional>
#include <thread>

namespace {

// ---- tileable noise: lattice coordinates wrap at `per`, so the result repeats exactly
inline uint32_t hsh(int x, int y, uint32_t s) {
  uint32_t h = (uint32_t)x * 0x8da6b343u ^ (uint32_t)y * 0xd8163841u ^ s * 0xcb1ab31fu;
  h ^= h >> 15; h *= 0x2c1b3c6du; h ^= h >> 12; h *= 0x297a2d39u; h ^= h >> 15;
  return h;
}
inline float h01(int x, int y, uint32_t s) { return (float)(hsh(x, y, s) & 0xFFFFFF) / 16777215.0f; }
inline int wrapi(int a, int per) { a %= per; return a < 0 ? a + per : a; }

float vnP(float x, float y, int perX, int perY, uint32_t seed) {
  int xi = (int)std::floor(x), yi = (int)std::floor(y);
  float fx = x - xi, fy = y - yi;
  fx = fx * fx * (3 - 2 * fx); fy = fy * fy * (3 - 2 * fy);
  int x0 = wrapi(xi, perX), x1 = wrapi(xi + 1, perX), y0 = wrapi(yi, perY), y1 = wrapi(yi + 1, perY);
  return lerpf(lerpf(h01(x0, y0, seed), h01(x1, y0, seed), fx), lerpf(h01(x0, y1, seed), h01(x1, y1, seed), fx), fy);
}
float fbmP(float u, float v, int per, int oct, uint32_t seed) {
  float a = 0.5f, s = 0, n = 0;
  for (int o = 0; o < oct; ++o) {
    int p = per << o;
    s += a * vnP(u * p, v * p, p, p, seed + o * 31);
    n += a;
    a *= 0.5f;
  }
  return s / n;
}
float ridgedP(float u, float v, int per, int oct, uint32_t seed) {
  float a = 0.5f, s = 0, n = 0;
  for (int o = 0; o < oct; ++o) {
    int p = per << o;
    float r = 1.0f - std::fabs(2.0f * vnP(u * p, v * p, p, p, seed + o * 17) - 1.0f);
    s += a * r * r;
    n += a;
    a *= 0.5f;
  }
  return s / n;
}
// tileable cellular noise: distances to the nearest and second-nearest feature point
void worleyP(float u, float v, int per, uint32_t seed, float& f1, float& f2, uint32_t& id) {
  float x = u * per, y = v * per;
  int xi = (int)std::floor(x), yi = (int)std::floor(y);
  f1 = f2 = 9.0f;
  id = 0;
  for (int dy = -1; dy <= 1; ++dy)
    for (int dx = -1; dx <= 1; ++dx) {
      int cx = xi + dx, cy = yi + dy, wx = wrapi(cx, per), wy = wrapi(cy, per);
      float px = cx + h01(wx, wy, seed), py = cy + h01(wx, wy, seed + 7);
      float d = std::sqrt(sqr(px - x) + sqr(py - y));
      if (d < f1) { f2 = f1; f1 = d; id = hsh(wx, wy, seed + 13); }
      else if (d < f2) f2 = d;
    }
}

struct Texel { float h = 0, r = 1, g = 1, b = 1, rough = 0.5f, wear = 0, ao = 1; };
typedef std::vector<Texel> Layer;

void parallelRows(int size, const std::function<void(int)>& row) {
  unsigned n = std::max(1u, std::min(16u, std::thread::hardware_concurrency()));
  std::vector<std::thread> pool;
  for (unsigned t = 0; t < n; ++t)
    pool.emplace_back([=, &row] { for (int y = (int)t; y < size; y += (int)n) row(y); });
  for (auto& t : pool) t.join();
}

// Thin lines scored into the surface: bright bare metal, slightly sunk, smoother.
void scratches(Layer& L, int S, int count, uint32_t seed, float tileMetres, float maxLenM) {
  Rng r(seed);
  for (int k = 0; k < count; ++k) {
    float x = r.range(0, (float)S), y = r.range(0, (float)S), a = r.chance(0.6f) ? r.range(-0.25f, 0.25f) + (r.chance(0.5f) ? 0.0f : PI * 0.5f) : r.range(0, PI);
    float len = r.range(0.04f, maxLenM) / tileMetres * S, curve = r.range(-0.0015f, 0.0015f);
    float strength = r.range(0.2f, 1.0f) * r.range(0.3f, 1.0f);
    bool wide = r.chance(0.18f);
    for (float t = 0; t < len; t += 0.5f) {
      a += curve;
      x += std::cos(a) * 0.5f; y += std::sin(a) * 0.5f;
      float fade = std::min(1.0f, std::min(t, len - t) / 6.0f) * strength;
      for (int w = 0; w < (wide ? 2 : 1); ++w) {
        Texel& p = L[(size_t)wrapi((int)y + w, S) * S + wrapi((int)x, S)];
        p.h -= 0.0005f * fade;
        p.rough = lerpf(p.rough, 0.2f, 0.6f * fade);
        float lift = 1.0f + 0.12f * fade;
        p.r *= lift; p.g *= lift; p.b *= lift;
        p.wear = std::max(p.wear, 0.85f * fade);
      }
    }
  }
}

// ---------------------------------------------------------------- hull plating (6 m tile)
struct Hatch { float cx, cy, hw, hh, rr; int kind; };
struct Stencil { float x, y; int lines; float len[3]; bool red; };
struct Panel { int x0, y0, x1, y1; float tint, rough; bool fasten; std::vector<Hatch> hatches; std::vector<Stencil> stencils; };

// Aircraft-style skin: large painted panels divided by hairline seams, flush fasteners,
// inspection hatches, stencilled markings, faint streaking and small chips in the paint.
void genHull(Layer& L, int S) {
  const int G = 48; // layout grid: one cell = 12.5 cm
  const float M = 6.0f;
  Rng r(4242);
  std::vector<Panel> panels;
  std::function<void(int, int, int, int, int)> split = [&](int x0, int y0, int x1, int y1, int depth) {
    int w = x1 - x0, h = y1 - y0;
    if (depth < 2 && (w >= 14 || h >= 14) && r.chance(depth == 0 ? 0.9f : 0.5f)) {
      if ((w > h && w >= 14) || h < 14) { int c = x0 + r.irange(6, w - 6); split(x0, y0, c, y1, depth + 1); split(c, y0, x1, y1, depth + 1); }
      else { int c = y0 + r.irange(6, h - 6); split(x0, y0, x1, c, depth + 1); split(x0, c, x1, y1, depth + 1); }
      return;
    }
    Panel p{x0, y0, x1, y1, r.range(0.975f, 1.02f), r.range(-0.04f, 0.04f), r.chance(0.7f), {}, {}};
    float px0 = x0 * M / G, py0 = y0 * M / G, pw = w * M / G, ph = h * M / G;
    int nh = r.irange(0, 1 + (int)(pw * ph / 1.2f));
    for (int i = 0; i < nh && i < 4; ++i) {
      Hatch hh{0, 0, r.range(0.07f, 0.26f), r.range(0.06f, 0.2f), r.range(0.012f, 0.04f), r.chance(0.2f) ? 1 : (r.chance(0.2f) ? 2 : 0)};
      if (hh.kind == 2) hh.hh = hh.hw = r.range(0.05f, 0.11f);
      if (pw < hh.hw * 2 + 0.24f || ph < hh.hh * 2 + 0.24f) continue;
      hh.cx = px0 + r.range(hh.hw + 0.1f, pw - hh.hw - 0.1f);
      hh.cy = py0 + r.range(hh.hh + 0.1f, ph - hh.hh - 0.1f);
      bool clash = false;
      for (auto& o : p.hatches) clash |= std::fabs(o.cx - hh.cx) < o.hw + hh.hw + 0.06f && std::fabs(o.cy - hh.cy) < o.hh + hh.hh + 0.06f;
      if (!clash) p.hatches.push_back(hh);
    }
    if (r.chance(0.6f) && pw > 0.6f && ph > 0.3f) {
      Stencil st{px0 + r.range(0.08f, pw - 0.45f), py0 + r.range(0.08f, ph - 0.16f), r.irange(1, 3), {r.range(0.1f, 0.34f), r.range(0.08f, 0.3f), r.range(0.06f, 0.2f)}, r.chance(0.3f)};
      p.stencils.push_back(st);
    }
    panels.push_back(p);
  };
  for (int by = 0; by < 2; ++by)
    for (int bx = 0; bx < 2; ++bx) split(bx * 24, by * 24, bx * 24 + 24, by * 24 + 24, 0);
  std::vector<int> cell((size_t)G * G, 0);
  for (size_t i = 0; i < panels.size(); ++i)
    for (int y = panels[i].y0; y < panels[i].y1; ++y)
      for (int x = panels[i].x0; x < panels[i].x1; ++x) cell[(size_t)y * G + x] = (int)i;

  parallelRows(S, [&](int py) {
    for (int px = 0; px < S; ++px) {
      float u = (px + 0.5f) / S, v = (py + 0.5f) / S;
      const Panel& p = panels[(size_t)cell[(size_t)std::min(G - 1, (int)(v * G)) * G + std::min(G - 1, (int)(u * G))]];
      float x0 = p.x0 * M / G, x1 = p.x1 * M / G, y0 = p.y0 * M / G, y1 = p.y1 * M / G, xm = u * M, ym = v * M;
      float dx = std::min(xm - x0, x1 - xm), dy = std::min(ym - y0, y1 - ym), d = std::min(dx, dy);
      float groove = 1.0f - smoothstepf(0.0018f, 0.0045f, d);
      Texel t;
      t.h = -groove * 0.0026f;
      float alb = p.tint * (1.0f - 0.7f * groove), rough = 0.40f + p.rough + 0.3f * groove, ao = 1.0f - 0.65f * groove;
      float red = 0, nearDetail = 1.0f - smoothstepf(0.004f, 0.03f, d);
      if (p.fasten) { // flush fasteners along the seams
        const float inset = 0.022f, pitch = 0.045f, rad = 0.0038f;
        float best = 9.0f;
        if (dy > inset * 0.6f) best = std::min(best, std::hypot(dx - inset, (ym / pitch - std::floor(ym / pitch) - 0.5f) * pitch));
        if (dx > inset * 0.6f) best = std::min(best, std::hypot(dy - inset, (xm / pitch - std::floor(xm / pitch) - 0.5f) * pitch));
        if (best < rad) { t.h -= 0.00035f; alb *= 0.84f; rough += 0.12f; ao -= 0.15f; }
        else if (best < rad * 1.7f) alb *= 1.035f;
      }
      for (const Hatch& hh : p.hatches) {
        float ax = xm - hh.cx, ay = ym - hh.cy, sd;
        if (hh.kind == 2) sd = std::hypot(ax, ay) - hh.hw;
        else {
          float qx = std::fabs(ax) - (hh.hw - hh.rr), qy = std::fabs(ay) - (hh.hh - hh.rr);
          sd = std::hypot(std::max(qx, 0.0f), std::max(qy, 0.0f)) + std::min(std::max(qx, qy), 0.0f) - hh.rr;
        }
        if (sd > 0.03f) continue;
        float line = 1.0f - smoothstepf(0.0012f, 0.003f, std::fabs(sd));
        t.h -= line * 0.0018f; alb *= 1.0f - 0.58f * line; ao -= 0.5f * line; rough += 0.2f * line;
        nearDetail = std::max(nearDetail, 1.0f - smoothstepf(0.0f, 0.02f, std::fabs(sd)));
        if (sd < 0) {
          alb *= 0.992f;
          float along = hh.kind == 2 ? std::atan2(ay, ax) * hh.hw : (std::fabs(ax) / hh.hw > std::fabs(ay) / hh.hh ? ay : ax);
          float fd = std::hypot(sd + 0.011f, (along / 0.036f - std::floor(along / 0.036f) - 0.5f) * 0.036f);
          if (fd < 0.0034f) { t.h -= 0.0003f; alb *= 0.84f; rough += 0.1f; }
          if (hh.kind == 1 && std::fabs(ax) < hh.hw * 0.62f && std::fabs(ay) < hh.hh * 0.6f) { // louvres
            float sy = ay / 0.016f, fr = sy - std::floor(sy);
            float slot = smoothstepf(0.5f, 0.6f, fr) * (1 - smoothstepf(0.9f, 1.0f, fr)) * smoothstepf(0.0f, 0.008f, hh.hw * 0.62f - std::fabs(ax));
            t.h -= slot * 0.003f - (1 - slot) * fr * 0.0008f; alb *= 1.0f - 0.72f * slot; ao -= 0.6f * slot;
          }
        }
      }
      for (const Stencil& st : p.stencils) { // rows of small lettering
        float lx = xm - st.x, ly = ym - st.y;
        if (lx < -0.02f || ly < -0.02f || ly > 0.14f || lx > 0.4f) continue;
        int row = (int)std::floor(ly / 0.032f);
        if (st.red && lx > -0.012f && lx < 0.36f && ly > -0.012f && ly < st.lines * 0.032f + 0.004f) {
          float bx = std::min(lx + 0.012f, 0.36f - lx), bw = std::min(ly + 0.012f, st.lines * 0.032f + 0.004f - ly);
          if (std::min(bx, bw) < 0.004f) red = 1; // warning box outline
        }
        if (row < 0 || row >= st.lines || lx < 0 || lx > st.len[row]) continue;
        float cy = ly - row * 0.032f;
        if (cy > 0.017f) continue;
        float cxp = lx / 0.0115f, cf = cxp - std::floor(cxp);
        uint32_t ch = hsh((int)std::floor(cxp), row, (uint32_t)(st.x * 977.0f));
        if ((ch & 7) == 0 || cf > 0.72f) continue;
        // each "letter" is a tiny random glyph on a 3x5 grid
        int gx = std::min(2, (int)(cf / 0.72f * 3)), gy = std::min(4, (int)(cy / 0.017f * 5));
        if ((ch >> (8 + gx + gy * 3)) & 1) { if (st.red) red = 1; else alb *= 0.38f; }
      }
      // paint: faint mottling and gloss variation, never a flat fill
      float mott = fbmP(u, v, 8, 5, 21), gloss = fbmP(u, v, 14, 4, 22);
      alb *= 0.965f + 0.07f * mott;
      rough += (gloss - 0.5f) * 0.12f;
      // grime: soft patches, a little along seams, and faint streaks carried along the hull
      float gr = fbmP(u, v, 5, 6, 33), streak = vnP(u * 160, v * 3, 160, 3, 44);
      float grime = clampf(smoothstepf(0.55f, 0.85f, gr) * 0.5f + nearDetail * 0.3f * gr + smoothstepf(0.72f, 0.97f, streak) * 0.25f * gr, 0.0f, 1.0f);
      // Matte dust, greasy streaks and a few darker drips from panel joints.
      float dust = smoothstepf(0.38f, 0.74f, 0.74f * gr + 0.26f * gloss);
      float grease = smoothstepf(0.52f, 0.83f, streak) * smoothstepf(0.36f, 0.64f, gr);
      float drainage = vnP(u * 83.0f, v * 11.0f, 83, 11, 176);
      float oil = smoothstepf(0.58f, 0.85f, drainage + 0.17f * nearDetail)
                * smoothstepf(0.40f, 0.68f, mott);
      alb = (alb * (1.0f - 0.34f * grime) + 0.10f * dust)
            * (1.0f - 0.27f * grease) * (1.0f - 0.43f * oil);
      rough += 0.21f * dust + 0.13f * grime - 0.22f * grease - 0.31f * oil;
      // chips: specks where the paint has gone, mostly around seams, hatches and fasteners
      float chipN = vnP(u * 620, v * 620, 620, 620, 55) * 0.55f + vnP(u * 210, v * 210, 210, 210, 56) * 0.45f;
      float zone = smoothstepf(0.40f, 0.67f, fbmP(u, v, 9, 4, 57));
      float th = 0.80f - 0.22f * nearDetail - 0.12f * zone;
      float chip = smoothstepf(th, th + 0.07f, chipN) * (0.25f + 0.75f * zone);
      float corrosion = fbmP(u, v, 13, 5, 178);
      float rust = smoothstepf(0.73f, 0.88f, corrosion + 0.20f * nearDetail);
      rust *= smoothstepf(0.65f, 0.81f, corrosion + 0.18f * zone);
      t.h += rust * (chipN - 0.64f) * 0.003f - chip * 0.00045f;
      rough = lerpf(rough, 0.89f, rust);
      if (S >= 1024) {
        float brush = vnP(u * 910.0f, v * 52.0f, 910, 52, 61) - 0.5f;
        alb *= 1.0f + brush * 0.10f;
        rough += brush * 0.11f;
        t.h += brush * 0.00031f;
      }
      t.h += (vnP(u * 1500, v * 1500, 1500, 1500, 58) - 0.5f) * 0.00005f + (fbmP(u, v, 3, 4, 59) - 0.5f) * 0.003f; // orange peel, sheet waviness
      t.r = alb * (1.0f + 0.08f * dust) * lerpf(1.0f, 1.25f, red);
      t.g = alb * (1.0f - 0.09f * oil) * lerpf(1.0f, 0.22f, red);
      t.b = alb * (1.0f - 0.12f * dust - 0.18f * oil) * lerpf(1.0f, 0.14f, red);
      t.r = lerpf(t.r, 0.71f, rust);
      t.g = lerpf(t.g, 0.42f, rust);
      t.b = lerpf(t.b, 0.29f, rust);
      t.rough = clampf(rough, 0.08f, 1.0f);
      t.wear = clampf(std::max(chip, rust * 0.75f), 0.0f, 1.0f);
      t.ao = clampf(ao, 0.0f, 1.0f);
      L[(size_t)py * S + px] = t;
    }
  });
  scratches(L, S, 235, 99, M, 0.79f);
}

// ---------------------------------------------------------------- rock
void genRock(Layer& L, int S) {
  parallelRows(S, [&](int py) {
    for (int px = 0; px < S; ++px) {
      float u = (px + 0.5f) / S, v = (py + 0.5f) / S;
      float n1 = fbmP(u, v, 4, 8, 101), n2 = fbmP(u, v, 3, 5, 202), ridge = ridgedP(u + 0.05f * n2, v + 0.05f * n1, 3, 7, 303);
      Texel t;
      t.h = 0.07f * ridge + 0.05f * n1;
      float lum = 0.62f + 0.55f * (n1 - 0.5f) + 0.25f * (ridge - 0.45f), ao = 0.75f + 0.9f * (ridge - 0.5f);
      // impact pits at two sizes, each with a raised rim
      for (int s = 0; s < 2; ++s) {
        float f1, f2; uint32_t id;
        worleyP(u, v, s ? 13 : 5, 400 + s, f1, f2, id);
        if ((id & 7) > (s ? 3u : 2u)) continue; // most cells stay unscarred
        float rad = 0.12f + 0.33f * sqr((float)((id >> 8) & 255) / 255.0f), k = f1 / rad, depth = (s ? 0.012f : 0.03f);
        if (k < 1) { float bowl = 1 - k * k; t.h -= depth * bowl; lum -= 0.16f * bowl; ao -= 0.3f * bowl; }
        else if (k < 1.3f) t.h += depth * 0.3f * (1 - (k - 1) / 0.3f);
      }
      // layered strata and mineral veins
      float strata = vnP(u * 3 + n1 * 2.0f, v * 40 + n2 * 6.0f, 3, 40, 505);
      lum += 0.10f * (strata - 0.5f);
      float vein = 1.0f - smoothstepf(0.0f, 0.035f, std::fabs(fbmP(u, v, 6, 4, 606) - 0.5f));
      lum += 0.16f * vein * smoothstepf(0.5f, 0.7f, n2);
      float grain = vnP(u * 512, v * 512, 512, 512, 707), grain2 = vnP(u * 160, v * 160, 160, 160, 808);
      t.h += 0.0035f * (grain - 0.5f) + 0.006f * (grain2 - 0.5f);
      lum += 0.10f * (grain - 0.5f) + 0.08f * (grain2 - 0.5f);
      lum = clampf(lum, 0.12f, 1.25f);
      float warm = n2 - 0.5f;
      t.r = lum * (1.02f + 0.16f * warm); t.g = lum; t.b = lum * (0.97f - 0.18f * warm);
      t.rough = clampf(0.86f + 0.12f * (grain - 0.5f) - 0.2f * vein, 0.3f, 1.0f);
      t.ao = clampf(ao, 0.15f, 1.0f);
      L[(size_t)py * S + px] = t;
    }
  });
}

// ---------------------------------------------------------------- ice
void genIce(Layer& L, int S) {
  parallelRows(S, [&](int py) {
    for (int px = 0; px < S; ++px) {
      float u = (px + 0.5f) / S, v = (py + 0.5f) / S;
      float wob = fbmP(u, v, 6, 4, 11) - 0.5f;
      float f1, f2, g1, g2; uint32_t id, id2;
      worleyP(u + wob * 0.03f, v - wob * 0.03f, 5, 21, f1, f2, id);
      worleyP(u - wob * 0.02f, v + wob * 0.02f, 17, 22, g1, g2, id2);
      float crack = 1.0f - smoothstepf(0.0f, 0.03f, f2 - f1), fine = (1.0f - smoothstepf(0.0f, 0.05f, g2 - g1)) * 0.5f;
      float frost = smoothstepf(0.42f, 0.7f, fbmP(u, v, 4, 7, 31));
      float facet = (float)(id & 255) / 255.0f, sparkle = vnP(u * 700, v * 700, 700, 700, 41);
      Texel t;
      t.h = 0.03f * fbmP(u, v, 3, 5, 51) + 0.012f * facet - 0.02f * crack - 0.006f * fine + 0.002f * frost * (sparkle - 0.5f);
      float lum = 0.78f + 0.12f * facet + 0.22f * frost - 0.35f * crack - 0.15f * fine + 0.06f * frost * (sparkle - 0.5f);
      t.r = lum * 0.96f; t.g = lum; t.b = lum * 1.04f;
      t.rough = clampf(0.10f + 0.55f * frost + 0.3f * crack + 0.15f * fine, 0.05f, 1.0f);
      t.wear = frost;
      t.ao = clampf(1.0f - 0.6f * crack - 0.25f * fine, 0.0f, 1.0f);
      L[(size_t)py * S + px] = t;
    }
  });
}

// Machined weapon parts. The smaller tile keeps tool marks, pits and heat tint
// at the scale of fasteners and barrels under close inspection.
void genWeapon(Layer& L, int S) {
  constexpr float tileMetres = 1.5f;
  parallelRows(S, [&](int py) {
    for (int px = 0; px < S; ++px) {
      float u = (px + 0.5f) / S, v = (py + 0.5f) / S;
      float coarse = fbmP(u, v, 8, 4, 209);
      float tool = vnP(u * 15.0f, v * 438.0f, 15, 438, 211);
      float grain = vnP(u * 38.0f, v * 1120.0f, 38, 1120, 213);
      float lap = vnP(u * 730.0f, v * 42.0f, 730, 42, 215);
      float score = smoothstepf(0.67f, 0.90f, tool) * smoothstepf(0.32f, 0.69f, coarse);
      float heat = smoothstepf(0.57f, 0.83f, vnP(u * 12.0f, v * 6.0f, 12, 6, 217));
      float soot = smoothstepf(0.63f, 0.82f, coarse);
      float grit = vnP(u * 690.0f, v * 690.0f, 690, 690, 221);
      float pit = smoothstepf(0.78f, 0.96f, grit) * smoothstepf(0.46f, 0.68f, coarse);

      Texel t;
      t.h = 0.000042f * (grain - 0.5f) + 0.00012f * (lap - 0.5f) - 0.00025f * score - 0.00030f * pit;
      float shade = (0.87f + 0.21f * coarse + 0.075f * (tool - 0.5f)) * (1.0f - 0.33f * soot);
      t.r = shade * (1.0f + 0.09f * heat);
      t.g = shade * (1.0f - 0.08f * heat);
      t.b = shade * (1.0f - 0.24f * heat);
      t.rough = clampf(0.33f + 0.18f * coarse - 0.18f * score + 0.29f * soot + 0.13f * pit, 0.12f, 0.95f);
      t.wear = std::max(score * 0.77f, pit * 0.71f);
      t.ao = 1.0f - 0.20f * pit - 0.15f * soot;
      L[(size_t)py * S + px] = t;
    }
  });
  scratches(L, S, 210, 223, tileMetres, 0.21f);
}

// ---------------------------------------------------------------- station plating (4 m tile)
void genIndustrial(Layer& L, int S) {
  const float M = 4.0f;
  parallelRows(S, [&](int py) {
    for (int px = 0; px < S; ++px) {
      float u = (px + 0.5f) / S, v = (py + 0.5f) / S, xm = u * M, ym = v * M;
      // 2 m plates, the second row offset by half a plate
      float row = std::floor(ym / 2.0f), xo = xm + (((int)row & 1) ? 1.0f : 0.0f);
      float lx = xo - std::floor(xo / 2.0f) * 2.0f, ly = ym - row * 2.0f;
      float dx = std::min(lx, 2.0f - lx), dy = std::min(ly, 2.0f - ly), d = std::min(dx, dy);
      float groove = 1.0f - smoothstepf(0.003f, 0.010f, d), bevel = 1.0f - smoothstepf(0.010f, 0.05f, d);
      uint32_t pid = hsh((int)std::floor(xo / 2.0f) & 1, (int)row & 1, 5);
      Texel t;
      float alb = 0.92f + 0.12f * (float)(pid & 255) / 255.0f, rough = 0.52f, ao = 1.0f - 0.8f * groove - 0.12f * bevel;
      t.h = -0.006f * groove - 0.001f * bevel + (fbmP(u, v, 2, 4, 9) - 0.5f) * 0.004f;
      // bolts in the plate corners and midway along the long edges
      float bx = std::fabs(dx - 0.09f), by = std::fabs(dy - 0.09f), bm = std::fabs(ly - 1.0f), bolt = std::min(std::hypot(bx, by), std::hypot(bx, bm));
      if (bolt < 0.022f) { t.h += 0.004f * (bolt < 0.014f ? 1.0f : (0.022f - bolt) / 0.008f); alb *= 1.08f; rough -= 0.12f; }
      else if (bolt < 0.034f) { ao -= 0.35f; alb *= 0.85f; }
      // scuffs, tyre and boot marks, stains
      float n = fbmP(u, v, 5, 7, 19), scuff = smoothstepf(0.55f, 0.75f, fbmP(u, v, 9, 5, 29));
      float drag = smoothstepf(0.72f, 0.95f, vnP(u * 5, v * 160, 5, 160, 39)) * smoothstepf(0.4f, 0.6f, n);
      float stain = smoothstepf(0.6f, 0.85f, fbmP(u, v, 3, 5, 49));
      alb *= (0.92f + 0.14f * n) * (1.0f - 0.14f * scuff) * (1.0f - 0.16f * drag) * (1.0f - 0.18f * stain) * (1.0f - 0.75f * groove) * (1.0f - 0.2f * bevel * n);
      rough += 0.25f * scuff - 0.2f * stain + 0.3f * groove + 0.1f * (n - 0.5f);
      float pit = vnP(u * 800, v * 800, 800, 800, 59);
      t.h += (pit - 0.5f) * 0.0008f;
      t.r = alb; t.g = alb; t.b = alb * (1.0f + 0.03f * stain);
      t.rough = clampf(rough, 0.1f, 1.0f);
      t.wear = scuff;
      t.ao = clampf(ao, 0.0f, 1.0f);
      L[(size_t)py * S + px] = t;
    }
  });
  scratches(L, S, 160, 69, M, 0.9f);
}

// One map for the entire 100 by 140 metre deck. Each strip has its own sequence
// of slab joints, so door tracks and local traffic weathering never repeat.
void genHangarDeck(Layer& L, int S) {
  constexpr float stripEdges[] = {-50, -39, -27, -17, -7, 6, 17, 29, 40, 50};
  constexpr int stripCount = sizeof(stripEdges) / sizeof(stripEdges[0]) - 1;
  std::vector<float> joints[stripCount];
  struct Spill { float x, z, radiusX, radiusZ, strength; };
  constexpr Spill spills[] = {
      {3.5f, 6.0f, 4.1f, 2.8f, 0.88f}, {7.2f, 8.1f, 2.3f, 3.5f, 0.82f},
      {-9.45f, 7.0f, 2.15f, 2.8f, 0.60f}, {-14.8f, -5.9f, 4.3f, 2.7f, 0.81f},
      {31.7f, 10.6f, 5.4f, 3.2f, 0.91f}, {-29.4f, -19.5f, 3.4f, 6.8f, 0.63f},
      {-9.0f, -17.3f, 6.2f, 5.2f, 0.50f}, {18.0f, -11.0f, 5.7f, 5.1f, 0.69f}};
  Rng layout(471);
  for (auto& strip : joints) {
    strip.push_back(-90.0f);
    while (strip.back() < 50.0f)
      strip.push_back(std::min(50.0f, strip.back() + layout.range(6.6f, 15.3f)));
  }

  parallelRows(S, [&](int py) {
    float v = (py + 0.5f) / S, z = -90.0f + v * 140.0f;
    int slab[stripCount];
    for (int i = 0; i < stripCount; ++i)
      slab[i] = int(std::upper_bound(joints[i].begin(), joints[i].end(), z) - joints[i].begin()) - 1;
    int strip = 0;
    for (int px = 0; px < S; ++px) {
      float u = (px + 0.5f) / S, x = -50.0f + u * 100.0f;
      while (x >= stripEdges[strip + 1]) ++strip;
      int panel = slab[strip];
      float dx = std::min(x - stripEdges[strip], stripEdges[strip + 1] - x);
      float dz = std::min(z - joints[strip][panel], joints[strip][panel + 1] - z);
      float radius = std::hypot(x, z);
      float pad = 1.0f - smoothstepf(13.95f, 14.27f, radius);
      float deckJoint = std::min(dx, dz);
      float padJoint = std::min(std::fabs(radius - 12.95f),
                                std::min(std::fabs(std::fabs(x) - 4.85f), std::fabs(z + 3.8f)));
      float distanceToJoint = lerpf(deckJoint, padJoint, pad);
      float seam = 1.0f - smoothstepf(0.019f, 0.068f, distanceToJoint);
      float bevel = 1.0f - smoothstepf(0.052f, 0.19f, distanceToJoint);
      float grit = vnP(u * 1400.0f, v * 1850.0f, 1400, 1850, 485);
      float patches = fbmP(u, v, 13, 5, 487);
      float abrasion = smoothstepf(0.40f, 0.71f, vnP(u * 79.0f, v * 24.0f, 79, 24, 483))
                       * smoothstepf(0.33f, 0.64f, patches);
      float stains = smoothstepf(0.56f, 0.82f, fbmP(u, v, 22, 4, 489));
      float trace = std::min(std::fabs(x - 27.7f - 1.3f * std::sin(z * 0.044f)), std::fabs(x + 29.5f + z * 0.024f));
      float rubber = (1.0f - smoothstepf(0.58f, 1.19f, trace)) * smoothstepf(0.29f, 0.64f, patches);
      float workingArea = 1.0f - smoothstepf(11.0f, 23.0f, std::hypot(x, z * 0.85f));
      float ink = 0, tide = 0;
      float edgeGrain = vnP(u * 337.0f, v * 299.0f, 337, 299, 497);
      for (const Spill& spill : spills) {
        float distance = sqr((x - spill.x) / spill.radiusX) + sqr((z - spill.z) / spill.radiusZ);
        if (distance > 1.45f) continue;
        distance += 0.84f * (patches - 0.5f) + 0.24f * (edgeGrain - 0.5f);
        ink = std::max(ink, spill.strength * (1.0f - smoothstepf(0.42f, 1.05f, distance)));
        tide = std::max(tide, spill.strength * (1.0f - smoothstepf(0.055f, 0.18f, std::fabs(distance - 0.91f))));
      }
      float traffic = vnP(u * 31.0f, v * 72.0f, 31, 72, 495);
      float dirtyPatch = smoothstepf(0.44f, 0.73f, 0.63f * patches + 0.37f * traffic);
      float intensity = (0.68f + 0.36f * h01(strip, panel, 491) + 0.25f * patches + 0.13f * (grit - 0.5f) + 0.17f * abrasion)
                        * (1.0f - 0.58f * seam - 0.095f * bevel)
                        * (1.0f - 0.30f * rubber - 0.27f * stains - 0.22f * dirtyPatch)
                        * (1.0f - 0.70f * ink - 0.19f * tide);
      Texel t;
      t.r = intensity * (0.95f + 0.16f * dirtyPatch + 0.16f * tide);
      t.g = intensity * (0.99f - 0.09f * ink);
      t.b = intensity * (1.065f - 0.25f * dirtyPatch - 0.26f * tide);
      t.h = -0.028f * seam - 0.005f * bevel + 0.014f * (patches - 0.5f) + 0.006f * (grit - 0.5f) - 0.003f * abrasion;
      t.rough = clampf(0.82f + 0.14f * (patches - 0.5f) + 0.10f * seam - 0.14f * rubber
                       - 0.07f * stains - 0.32f * ink + 0.09f * tide, 0.47f, 0.97f);
      t.wear = clampf(0.52f * patches + 0.26f * workingArea + 0.24f * grit - 0.35f * ink, 0.0f, 1.0f);
      t.ao = 1.0f - 0.48f * seam - 0.12f * bevel - 0.07f * dirtyPatch;
      L[(size_t)py * S + px] = t;
    }
  });
}

// Four individually weathered wall faces share an atlas. Per-level sections use
// differently spaced seams, vertical runoff and localized refinishing patches.
void genHangarWalls(Layer& L, int S) {
  parallelRows(S, [&](int py) {
    float v = (py + 0.5f) / S, y = (v * 2.0f - std::floor(v * 2.0f)) * 38.0f;
    for (int px = 0; px < S; ++px) {
      float u = (px + 0.5f) / S;
      int face = (px >= S / 2 ? 1 : 0) + (py >= S / 2 ? 2 : 0);
      float span = face < 2 ? 120.0f : 98.0f;
      float x = (u * 2.0f - std::floor(u * 2.0f)) * span;
      int course = y < 3.9f ? 0 : y < 10.2f ? 1 : y < 20.2f ? 2 : y < 29.0f ? 3 : 4;
      float pitch = 8.6f + 1.48f * course + 0.64f * face;
      float offset = (course * 1.78f + face * 3.25f);
      int section = (int)std::floor((x + offset) / pitch);
      float local = x + offset - section * pitch;
      float horizontal = std::min(std::fabs(y - 3.9f), std::min(std::fabs(y - 10.2f), std::min(std::fabs(y - 20.2f), std::fabs(y - 29.0f))));
      float joint = std::min(horizontal, std::min(local, pitch - local));
      float seam = 1.0f - smoothstepf(0.025f, 0.105f, joint);
      float flange = 1.0f - smoothstepf(0.13f, 0.29f, joint);
      float field = fbmP(u, v, 11, 5, 508);
      float run = vnP(u * 177.0f, v * 7.0f, 177, 7, 510);
      float leak = vnP(u * 24.0f, v * 5.0f, 24, 5, 517);
      float runStart = 7.9f + 12.4f * h01(section, face, 522);
      float drip = smoothstepf(0.48f, 0.84f, 0.66f * leak + 0.34f * run)
                 * (1.0f - smoothstepf(runStart - 0.34f, runStart, y))
                 * smoothstepf(runStart - 8.3f, runStart - 1.1f, y);
      float dust = smoothstepf(0.41f, 0.74f, fbmP(u, v, 21, 4, 519));
      float apron = 1.7f + 3.8f * vnP(u * 32.0f, v * 2.0f, 32, 2, 521);
      float film = (1.0f - smoothstepf(0.35f, apron, y)) * smoothstepf(0.25f, 0.73f, leak + 0.24f * dust);
      float repairs = smoothstepf(0.67f, 0.82f, fbmP(u, v, 17, 4, 512));
      float grain = vnP(u * 1380.0f, v * 820.0f, 1380, 820, 514) - 0.5f;
      float panel = h01(section, course, 520 + face);
      float value = (0.65f + 0.49f * panel + 0.33f * (field - 0.5f) + 0.13f * grain)
                    * (1.0f - 0.61f * seam - 0.70f * drip - 0.58f * film - 0.17f * dust) + 0.32f * repairs;
      Texel t;
      t.r = value * (0.89f + 0.38f * drip + 0.22f * film + 0.12f * panel);
      t.g = value * (1.0f - 0.10f * drip + 0.07f * dust);
      t.b = value * (1.075f - 0.48f * drip - 0.32f * film + 0.10f * repairs);
      t.h = -0.041f * seam - 0.009f * flange + grain * 0.005f;
      t.rough = clampf(0.74f + 0.18f * film + 0.13f * seam + 0.11f * (field - 0.5f), 0.6f, 0.97f);
      t.wear = std::max(drip, repairs);
      t.ao = 1.0f - 0.53f * seam - 0.12f * flange;
      L[(size_t)py * S + px] = t;
    }
  });
}

// Pack one layer: normals come from the height field's wrapped central differences.
void encode(const Layer& L, int S, float metresU, float metresV, bool tileable, uint8_t* A, uint8_t* B) {
  const float invX = (float)S / (2.0f * metresU);
  const float invY = (float)S / (2.0f * metresV);
  auto edge = [&](int i) { return tileable ? wrapi(i, S) : std::clamp(i, 0, S - 1); };
  parallelRows(S, [&](int y) {
    for (int x = 0; x < S; ++x) {
      const Texel& t = L[(size_t)y * S + x];
      float hx = (L[(size_t)y * S + edge(x + 1)].h - L[(size_t)y * S + edge(x - 1)].h) * invX;
      float hy = (L[(size_t)edge(y + 1) * S + x].h - L[(size_t)edge(y - 1) * S + x].h) * invY;
      float l = 1.0f / std::sqrt(hx * hx + hy * hy + 1.0f);
      size_t o = ((size_t)y * S + x) * 4;
      auto q = [](float f) { return (uint8_t)(clampf(f, 0.0f, 1.0f) * 255.0f + 0.5f); };
      A[o] = q(t.r / 1.3f); A[o + 1] = q(t.g / 1.3f); A[o + 2] = q(t.b / 1.3f); A[o + 3] = q(t.rough);
      B[o] = q(-hx * l * 0.5f + 0.5f); B[o + 1] = q(-hy * l * 0.5f + 0.5f); B[o + 2] = q(t.ao); B[o + 3] = q(t.wear);
    }
  });
}

void downsample(const std::vector<uint8_t>& src, int w, int layers, std::vector<uint8_t>& dst) {
  int h = w / 2;
  dst.resize((size_t)layers * h * h * 4);
  for (int l = 0; l < layers; ++l) {
    const uint8_t* s = src.data() + (size_t)l * w * w * 4;
    uint8_t* d = dst.data() + (size_t)l * h * h * 4;
    for (int y = 0; y < h; ++y)
      for (int x = 0; x < h; ++x)
        for (int c = 0; c < 4; ++c) {
          const uint8_t* p = s + ((size_t)(2 * y) * w + 2 * x) * 4 + c;
          d[((size_t)y * h + x) * 4 + c] = (uint8_t)((p[0] + p[4] + p[(size_t)w * 4] + p[(size_t)w * 4 + 4] + 2) / 4);
        }
  }
}

} // namespace

void buildTextures(int size, TextureGroup group, TextureSet& out) {
  struct Surface { const char* name; float metresU, metresV; bool tileable; void (*generate)(Layer&, int); };
  static constexpr Surface environment[] = {{"rock", 1.0f, 1.0f, true, genRock}, {"ice", 1.0f, 1.0f, true, genIce},
                                            {"industrial", 4.0f, 4.0f, true, genIndustrial}};
  static constexpr Surface highResolution[] = {{"hull", 6.0f, 6.0f, true, genHull}, {"weapon", 1.5f, 1.5f, true, genWeapon},
                                               {"hangar_deck", 100.0f, 140.0f, false, genHangarDeck},
                                               {"hangar_walls", 240.0f, 76.0f, false, genHangarWalls}};
  const auto* surfaces = group == TextureGroup::HighResolution ? highResolution : environment;
  int layers = group == TextureGroup::HighResolution ? std::size(highResolution) : std::size(environment);
  int limit = group == TextureGroup::HighResolution ? kDefaultShipTextureSize : kMaxEnvironmentTextureSize;
  int S = 256;
  while (S * 2 <= size && S < limit) S *= 2;
  out = TextureSet{};
  out.size = S;
  size_t stride = (size_t)S * S * 4;
  out.mipsA.emplace_back(stride * layers);
  out.mipsB.emplace_back(stride * layers);
  // Reuse one working layer and release it before allocating the mip chains.
  {
    Layer L((size_t)S * S);
    for (int l = 0; l < layers; ++l) {
      const Surface& surface = surfaces[l];
      out.layerNames.push_back(surface.name);
      surface.generate(L, S);
      encode(L, S, surface.metresU, surface.metresV, surface.tileable, out.mipsA[0].data() + l * stride, out.mipsB[0].data() + l * stride);
    }
  }
  for (int w = S; w > 1; w /= 2) {
    out.mipsA.emplace_back();
    out.mipsB.emplace_back();
    downsample(out.mipsA[out.mipsA.size() - 2], w, layers, out.mipsA.back());
    downsample(out.mipsB[out.mipsB.size() - 2], w, layers, out.mipsB.back());
  }
  out.mipCount = (int)out.mipsA.size();
}
