// Byte encoding for network messages: little-endian, variable-length integers, length-prefixed strings.
// Commands are encoded with library indexes, which is safe because client and server check on connect that they
// loaded the same part library (libraryFingerprint).
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "core/command/Commands.hpp"

namespace pb::net {

using Bytes = std::vector<std::uint8_t>;

class Writer {
 public:
  void u8(std::uint8_t v) { out_.push_back(v); }
  void varint(std::uint64_t v);
  void svarint(std::int64_t v) { varint((std::uint64_t(v) << 1) ^ std::uint64_t(v >> 63)); }  // zigzag
  void str(std::string_view s);
  void u64(std::uint64_t v);
  Bytes& bytes() { return out_; }

 private:
  Bytes out_;
};

class Reader {
 public:
  explicit Reader(const Bytes& b) : p_(b.data()), end_(b.data() + b.size()) {}
  bool u8(std::uint8_t& v);
  bool varint(std::uint64_t& v);
  bool svarint(std::int64_t& v);
  bool str(std::string& s);
  bool u64(std::uint64_t& v);
  bool done() const { return p_ == end_; }

 private:
  const std::uint8_t* p_;
  const std::uint8_t* end_;
};

void writeCommand(Writer& w, const Command& c);
// Fails on malformed or out-of-range data (never trusts what arrives over a network).
bool readCommand(Reader& r, const PartLibrary& lib, Command& out);

void writeCommands(Writer& w, const std::vector<Command>& cmds);
bool readCommands(Reader& r, const PartLibrary& lib, std::vector<Command>& out);

// Identifies a part library's contents (part, connector, colour and material ids in order).
std::uint64_t libraryFingerprint(const PartLibrary& lib);

}  // namespace pb::net
