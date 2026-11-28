// Surface textures, generated at start-up (nothing is loaded from disk).
// Every layer tiles seamlessly and comes as two RGBA8 images:
//   A: rgb = colour multiplier (stored / 1.3), a = roughness
//   B: rg  = tangent-space normal xy, b = ambient occlusion, a = wear / frost mask
#pragma once
#include <cstdint>
#include <vector>

enum class TextureGroup { Environment, HighResolution };
constexpr int kDefaultShipTextureSize = 4096;
constexpr int kMaxEnvironmentTextureSize = 2048;

struct TextureSet {
  int size = 0, mipCount = 0;
  std::vector<const char*> layerNames;
  // mips[m] holds all layers of level m back to back: layers * (size >> m)^2 * 4 bytes
  std::vector<std::vector<uint8_t>> mipsA, mipsB;
};

void buildTextures(int size, TextureGroup group, TextureSet& out);
