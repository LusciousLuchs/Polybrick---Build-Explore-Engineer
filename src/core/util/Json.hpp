// A small, null-safe reading layer over yyjson, plus a deterministic writer.
// Reading a missing key gives an empty Value, so callers can chain lookups and supply defaults.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "core/Lattice.hpp"

struct yyjson_doc;
struct yyjson_val;

namespace pb::json {

class Value {
 public:
  Value() = default;
  explicit Value(yyjson_val* v) : v_(v) {}

  bool exists() const { return v_ != nullptr; }
  bool isString() const;
  bool isArray() const;
  bool isObject() const;
  bool isNumber() const;

  Value get(const char* key) const;  // object member, or empty
  Value at(std::size_t i) const;     // array element, or empty
  std::size_t size() const;          // array length or object member count

  std::string_view asString(std::string_view def = {}) const;
  double asNumber(double def = 0) const;
  std::int64_t asInt(std::int64_t def = 0) const;
  bool asBool(bool def = false) const;

  std::string str(const char* key, std::string_view def = {}) const { return std::string(get(key).asString(def)); }
  double number(const char* key, double def = 0) const { return get(key).asNumber(def); }
  std::int64_t integer(const char* key, std::int64_t def = 0) const { return get(key).asInt(def); }

  // [x, y, z] of integers.
  bool vec3(IVec3& out) const;
  // An array of exactly n integers.
  bool ints(std::int64_t* out, std::size_t n) const;

  // Iterates an array's elements (nothing, for anything else). The range holds the value itself, so
  // `for (Value v : doc.root().get("x").items())` is safe even though get() returns a temporary.
  class Iter {
   public:
    Iter(yyjson_val* a, std::size_t i) : a_(a), i_(i) {}
    Value operator*() const { return Value(a_).at(i_); }
    Iter& operator++() { ++i_; return *this; }
    bool operator!=(const Iter& o) const { return i_ != o.i_; }
   private:
    yyjson_val* a_;
    std::size_t i_;
  };
  struct Range {
    yyjson_val* a;
    Iter begin() const { return {a, 0}; }
    Iter end() const { return {a, Value(a).isArray() ? Value(a).size() : 0}; }
  };
  Range items() const { return {v_}; }
  // An object's member names, in file order (nothing, for anything else).
  std::vector<std::string> keys() const;

  yyjson_val* raw() const { return v_; }

 private:
  yyjson_val* v_ = nullptr;
};

class Document {
 public:
  Document() = default;
  ~Document();
  Document(const Document&) = delete;
  Document& operator=(const Document&) = delete;

  // On failure, appends "<path>: <reason> at byte N" to errors.
  bool loadFile(const std::string& path, std::string& errors);
  bool parse(std::string_view text, const std::string& name, std::string& errors);
  Value root() const;

 private:
  yyjson_doc* doc_ = nullptr;
};

// Builds JSON text. Output is deterministic: the same calls give the same bytes.
class Writer {
 public:
  Writer& beginObject();
  Writer& endObject();
  Writer& beginArray();
  Writer& endArray();
  Writer& key(std::string_view k);
  Writer& value(std::string_view s);
  Writer& value(const char* s) { return value(std::string_view(s)); }
  Writer& value(std::int64_t v);
  Writer& value(int v) { return value(std::int64_t(v)); }
  Writer& value(unsigned v) { return value(std::int64_t(v)); }
  Writer& value(double v);
  Writer& value(bool v);
  Writer& raw(std::string_view jsonText);  // an already-valid JSON value
  Writer& newline();                       // a line break before the next item, for readable files

  const std::string& text() const { return out_; }

 private:
  void comma();
  std::string out_;
  bool needComma_ = false;
  bool breakNext_ = false;
  int depth_ = 0;
};

// Serializes a parsed value back to compact JSON text (used to carry unknown sections through a save).
std::string toText(Value v);

}  // namespace pb::json
