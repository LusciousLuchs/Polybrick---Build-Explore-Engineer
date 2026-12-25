#include "render/NatureMesh.hpp"

#include <algorithm>
#include <cmath>

#include "scene/Obj.hpp"
#include "world/Noise.hpp"

using namespace foundry::compat;

namespace pb::nature {

bool loadObjArrays(const std::string& path, Arrays& out) {
  foundry::scene::ObjMesh obj;
  std::string err;
  if (!foundry::scene::loadObj(path, obj, err) || obj.positions.empty()) return false;
  out.pos = std::move(obj.positions);
  out.nrm = std::move(obj.normals);
  if (out.nrm.size() != out.pos.size()) out.nrm.assign(out.pos.size(), 0.0f);
  out.shade.clear();
  if (obj.colors.size() == out.pos.size()) {
    out.shade.reserve(out.pos.size() / 3);
    for (std::size_t i = 0; i < obj.colors.size(); i += 3)
      out.shade.push_back(std::uint8_t(std::lround(std::clamp(obj.colors[i], 0.0f, 1.0f) * 255.0f)));
  }
  return true;
}

Color mix(Color a, Color b, float t) {
  auto l = [t](unsigned char x, unsigned char y) { return (unsigned char)std::lround(x + (y - x) * t); };
  return {l(a.r, b.r), l(a.g, b.g), l(a.b, b.b), a.a};
}

bool look(const world::FeatureDef& d, const Model& m, const world::Feature& f, Color& c) {
  c = m.color;
  if (!(m.seasons & f.inSeason)) return false;
  if (!m.leaves || f.leaves == world::LeafStage::Green) return true;
  // Each tree its own autumn colour, from its id.
  const std::uint64_t h = noise::mix64(f.id * 0x9e3779b97f4a7c15ull + 7);
  static const Color kAutumn[4] = {{214, 168, 50, 255}, {210, 112, 38, 255}, {176, 54, 38, 255}, {168, 128, 62, 255}};
  const Color fall = kAutumn[h % 4];
  const Color straw{172, 150, 92, 255};
  const bool withers = d.foliage == world::Foliage::Withers;
  switch (f.leaves) {
    case world::LeafStage::Budding: c = mix(m.color, Color{168, 204, 96, 255}, 0.55f); return true;
    case world::LeafStage::Turning: c = withers ? mix(m.color, straw, 0.5f) : mix(m.color, fall, (h >> 8) % 3 == 0 ? 0.15f : 0.6f); return true;
    case world::LeafStage::Autumn: c = withers ? mix(m.color, straw, 0.75f) : fall; return true;
    case world::LeafStage::Bare: c = straw; return withers;  // deciduous leaves have fallen
    default: return true;
  }
}

Matrix featureMatrix(const world::Feature& f, DVec3 o) {
  return MatrixMultiply(MatrixMultiply(MatrixScale(f.scale, f.scale, f.scale), MatrixRotateY(f.yaw)),
                        MatrixTranslate(float(f.x - o.x), float(f.y - o.y), float(f.z - o.z)));
}

void append(const Arrays& a, const world::Feature& f, DVec3 corner, Color mc, std::vector<float>& pos,
            std::vector<float>& nrm, std::vector<std::uint8_t>& col) {
  const Matrix t = featureMatrix(f, corner), rot = MatrixRotateY(f.yaw);
  const std::vector<float>& P = a.pos;
  const std::vector<float>& N = a.nrm;
  const std::vector<std::uint8_t>& S = a.shade;
  for (std::size_t i = 0; i + 2 < P.size(); i += 3) {
    const Vector3 p = Vector3Transform({P[i], P[i + 1], P[i + 2]}, t);
    const Vector3 n = Vector3Transform({N[i], N[i + 1], N[i + 2]}, rot);
    pos.insert(pos.end(), {p.x, p.y, p.z});
    nrm.insert(nrm.end(), {n.x, n.y, n.z});
    if (S.empty()) {
      col.insert(col.end(), {mc.r, mc.g, mc.b, 255});
    } else {
      const unsigned g = S[i / 3];
      col.insert(col.end(), {std::uint8_t(mc.r * g / 255), std::uint8_t(mc.g * g / 255), std::uint8_t(mc.b * g / 255), 255});
    }
  }
}

}  // namespace pb::nature
