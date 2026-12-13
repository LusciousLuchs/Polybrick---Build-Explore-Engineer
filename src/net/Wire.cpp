#include "net/Wire.hpp"

namespace pb::net {

namespace {
constexpr std::uint64_t kMaxCount = 1u << 22;  // refuses absurd counts from a bad or hostile peer
enum Tag : std::uint8_t { kPlace = 1, kRemove = 2, kPaint = 3, kMove = 4 };

void writePart(Writer& w, const PartInstance& p) {
  w.varint(p.id);
  w.varint(p.def);
  w.varint(p.frame);
  w.svarint(p.pos.x);
  w.svarint(p.pos.y);
  w.svarint(p.pos.z);
  w.u8(std::uint8_t(p.rot.index()));
  w.varint(p.color);
  w.varint(p.material);
  w.u8(p.flags);
}

bool readPart(Reader& r, const PartLibrary& lib, PartInstance& p) {
  std::uint64_t id, def, frame, color, material;
  std::uint8_t rot, flags;
  if (!r.varint(id) || !r.varint(def) || !r.varint(frame) || !r.svarint(p.pos.x) || !r.svarint(p.pos.y) ||
      !r.svarint(p.pos.z) || !r.u8(rot) || !r.varint(color) || !r.varint(material) || !r.u8(flags))
    return false;
  if (id > 0xFFFFFFFFu || def >= lib.partCount() || frame != 0 || rot >= Orientation::kCount ||
      color >= lib.colorCount() || material >= lib.materialCount())
    return false;
  const std::int64_t lim = std::int64_t(1) << 40;
  if (p.pos.x < -lim || p.pos.x > lim || p.pos.y < -lim || p.pos.y > lim || p.pos.z < -lim || p.pos.z > lim) return false;
  p.id = PartId(id);
  p.def = PartIndex(def);
  p.frame = FrameId(frame);
  p.rot = Orientation::fromIndex(rot);
  p.color = ColorIndex(color);
  p.material = MaterialIndex(material);
  p.flags = flags;
  return true;
}
}  // namespace

void Writer::varint(std::uint64_t v) {
  while (v >= 0x80) {
    out_.push_back(std::uint8_t(v) | 0x80);
    v >>= 7;
  }
  out_.push_back(std::uint8_t(v));
}
void Writer::str(std::string_view s) {
  varint(s.size());
  out_.insert(out_.end(), s.begin(), s.end());
}
void Writer::u64(std::uint64_t v) {
  for (int i = 0; i < 8; ++i) out_.push_back(std::uint8_t(v >> (8 * i)));
}

bool Reader::u8(std::uint8_t& v) {
  if (p_ == end_) return false;
  v = *p_++;
  return true;
}
bool Reader::varint(std::uint64_t& v) {
  v = 0;
  for (int shift = 0; shift < 64; shift += 7) {
    if (p_ == end_) return false;
    std::uint8_t b = *p_++;
    v |= std::uint64_t(b & 0x7F) << shift;
    if (!(b & 0x80)) return true;
  }
  return false;
}
bool Reader::svarint(std::int64_t& v) {
  std::uint64_t u;
  if (!varint(u)) return false;
  v = std::int64_t(u >> 1) ^ -std::int64_t(u & 1);
  return true;
}
bool Reader::str(std::string& s) {
  std::uint64_t n;
  if (!varint(n) || n > std::uint64_t(end_ - p_)) return false;
  s.assign(reinterpret_cast<const char*>(p_), std::size_t(n));
  p_ += n;
  return true;
}
bool Reader::u64(std::uint64_t& v) {
  if (end_ - p_ < 8) return false;
  v = 0;
  for (int i = 0; i < 8; ++i) v |= std::uint64_t(p_[i]) << (8 * i);
  p_ += 8;
  return true;
}

void writeCommand(Writer& w, const Command& c) {
  if (auto* p = std::get_if<PlaceParts>(&c)) {
    w.u8(kPlace);
    w.u8(p->requireConnection);
    w.varint(p->parts.size());
    for (const PartInstance& i : p->parts) writePart(w, i);
  } else if (auto* rm = std::get_if<RemoveParts>(&c)) {
    w.u8(kRemove);
    w.varint(rm->ids.size());
    for (PartId id : rm->ids) w.varint(id);
  } else if (auto* pt = std::get_if<PaintParts>(&c)) {
    w.u8(kPaint);
    w.varint(pt->ids.size());
    for (std::size_t i = 0; i < pt->ids.size(); ++i) {
      w.varint(pt->ids[i]);
      w.varint(i < pt->colors.size() ? pt->colors[i] : 0);
    }
  } else if (auto* mv = std::get_if<MoveParts>(&c)) {
    w.u8(kMove);
    w.u8(mv->requireConnection);
    w.varint(mv->to.size());
    for (const PartInstance& i : mv->to) writePart(w, i);
  }
}

bool readCommand(Reader& r, const PartLibrary& lib, Command& out) {
  std::uint8_t tag, flag;
  std::uint64_t n, v;
  if (!r.u8(tag)) return false;
  switch (tag) {
    case kPlace:
    case kMove: {
      if (!r.u8(flag) || flag > 1 || !r.varint(n) || n > kMaxCount) return false;
      std::vector<PartInstance> parts(n);
      for (PartInstance& p : parts)
        if (!readPart(r, lib, p)) return false;
      if (tag == kPlace) out = PlaceParts{std::move(parts), flag == 1};
      else out = MoveParts{std::move(parts), flag == 1};
      return true;
    }
    case kRemove: {
      if (!r.varint(n) || n > kMaxCount) return false;
      RemoveParts rm;
      for (std::uint64_t i = 0; i < n; ++i) {
        if (!r.varint(v) || v == 0 || v > 0xFFFFFFFFu) return false;
        rm.ids.push_back(PartId(v));
      }
      out = std::move(rm);
      return true;
    }
    case kPaint: {
      if (!r.varint(n) || n > kMaxCount) return false;
      PaintParts pt;
      for (std::uint64_t i = 0; i < n; ++i) {
        std::uint64_t c;
        if (!r.varint(v) || !r.varint(c) || v == 0 || v > 0xFFFFFFFFu || c >= lib.colorCount()) return false;
        pt.ids.push_back(PartId(v));
        pt.colors.push_back(ColorIndex(c));
      }
      out = std::move(pt);
      return true;
    }
    default:
      return false;
  }
}

void writeCommands(Writer& w, const std::vector<Command>& cmds) {
  w.varint(cmds.size());
  for (const Command& c : cmds) writeCommand(w, c);
}

bool readCommands(Reader& r, const PartLibrary& lib, std::vector<Command>& out) {
  std::uint64_t n;
  if (!r.varint(n) || n > 1024) return false;
  out.resize(n);
  for (Command& c : out)
    if (!readCommand(r, lib, c)) return false;
  return true;
}

std::uint64_t libraryFingerprint(const PartLibrary& lib) {
  std::uint64_t h = 0xcbf29ce484222325ull;
  auto add = [&](const std::string& s) {
    for (char c : s) {
      h ^= std::uint8_t(c);
      h *= 0x100000001b3ull;
    }
    h ^= 0xFF;
    h *= 0x100000001b3ull;
  };
  for (std::size_t i = 0; i < lib.partCount(); ++i) add(lib.part(PartIndex(i)).id);
  for (std::size_t i = 0; i < lib.connectorTypeCount(); ++i) add(lib.connectorType(ConnTypeIndex(i)).id);
  for (std::size_t i = 0; i < lib.colorCount(); ++i) add(lib.color(ColorIndex(i)).id);
  for (std::size_t i = 0; i < lib.materialCount(); ++i) add(lib.material(MaterialIndex(i)).id);
  return h;
}

}  // namespace pb::net
