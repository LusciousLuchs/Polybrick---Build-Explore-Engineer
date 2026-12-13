#include "core/util/Json.hpp"

#include <charconv>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

#include "yyjson.h"

namespace pb::json {

bool Value::isString() const { return v_ && yyjson_is_str(v_); }
bool Value::isArray() const { return v_ && yyjson_is_arr(v_); }
bool Value::isObject() const { return v_ && yyjson_is_obj(v_); }
bool Value::isNumber() const { return v_ && yyjson_is_num(v_); }

Value Value::get(const char* key) const { return Value(isObject() ? yyjson_obj_get(v_, key) : nullptr); }
Value Value::at(std::size_t i) const { return Value(isArray() ? yyjson_arr_get(v_, i) : nullptr); }
std::size_t Value::size() const {
  if (isArray()) return yyjson_arr_size(v_);
  if (isObject()) return yyjson_obj_size(v_);
  return 0;
}

std::string_view Value::asString(std::string_view def) const {
  return isString() ? std::string_view(yyjson_get_str(v_), yyjson_get_len(v_)) : def;
}
double Value::asNumber(double def) const { return isNumber() ? yyjson_get_num(v_) : def; }
std::int64_t Value::asInt(std::int64_t def) const {
  if (!v_) return def;
  if (yyjson_is_sint(v_)) return yyjson_get_sint(v_);
  if (yyjson_is_uint(v_)) return std::int64_t(yyjson_get_uint(v_));
  return def;
}
bool Value::asBool(bool def) const { return (v_ && yyjson_is_bool(v_)) ? yyjson_get_bool(v_) : def; }

std::vector<std::string> Value::keys() const {
  std::vector<std::string> out;
  if (!isObject()) return out;
  yyjson_obj_iter it = yyjson_obj_iter_with(v_);
  while (yyjson_val* k = yyjson_obj_iter_next(&it)) out.emplace_back(yyjson_get_str(k), yyjson_get_len(k));
  return out;
}

bool Value::ints(std::int64_t* out, std::size_t n) const {
  if (!isArray() || size() != n) return false;
  for (std::size_t i = 0; i < n; ++i) {
    yyjson_val* e = yyjson_arr_get(v_, i);
    if (!yyjson_is_int(e)) return false;
    out[i] = yyjson_is_sint(e) ? yyjson_get_sint(e) : std::int64_t(yyjson_get_uint(e));
  }
  return true;
}
bool Value::vec3(IVec3& out) const {
  std::int64_t v[3];
  if (!ints(v, 3)) return false;
  out = {v[0], v[1], v[2]};
  return true;
}

Document::~Document() {
  if (doc_) yyjson_doc_free(doc_);
}

bool Document::parse(std::string_view text, const std::string& name, std::string& errors) {
  if (doc_) yyjson_doc_free(doc_);
  yyjson_read_err err{};
  doc_ = yyjson_read_opts(const_cast<char*>(text.data()), text.size(), 0, nullptr, &err);
  if (!doc_) {
    errors += name + ": " + err.msg + " at byte " + std::to_string(err.pos) + "\n";
    return false;
  }
  return true;
}

bool Document::loadFile(const std::string& path, std::string& errors) {
  std::ifstream f(path, std::ios::binary);
  if (!f) {
    errors += path + ": cannot open\n";
    return false;
  }
  std::stringstream ss;
  ss << f.rdbuf();
  std::string text = ss.str();
  return parse(text, path, errors);
}

Value Document::root() const { return Value(doc_ ? yyjson_doc_get_root(doc_) : nullptr); }

// ---- Writer ------------------------------------------------------------------------------------------------------

void Writer::comma() {
  if (needComma_) out_ += breakNext_ ? ",\n" : ",";
  else if (breakNext_) out_ += "\n";
  if (breakNext_) out_.append(std::size_t(depth_), ' ');
  breakNext_ = false;
}
Writer& Writer::newline() {
  breakNext_ = true;
  return *this;
}
Writer& Writer::beginObject() {
  comma();
  out_ += '{';
  needComma_ = false;
  ++depth_;
  return *this;
}
Writer& Writer::endObject() {
  --depth_;
  if (breakNext_) {
    out_ += '\n';
    out_.append(std::size_t(depth_), ' ');
    breakNext_ = false;
  }
  out_ += '}';
  needComma_ = true;
  return *this;
}
Writer& Writer::beginArray() {
  comma();
  out_ += '[';
  needComma_ = false;
  ++depth_;
  return *this;
}
Writer& Writer::endArray() {
  --depth_;
  if (breakNext_) {
    out_ += '\n';
    out_.append(std::size_t(depth_), ' ');
    breakNext_ = false;
  }
  out_ += ']';
  needComma_ = true;
  return *this;
}
Writer& Writer::key(std::string_view k) {
  value(k);
  out_ += ':';
  needComma_ = false;
  return *this;
}
Writer& Writer::value(std::string_view s) {
  comma();
  out_ += '"';
  for (char c : s) {
    switch (c) {
      case '"': out_ += "\\\""; break;
      case '\\': out_ += "\\\\"; break;
      case '\n': out_ += "\\n"; break;
      case '\r': out_ += "\\r"; break;
      case '\t': out_ += "\\t"; break;
      default:
        if (static_cast<unsigned char>(c) < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof buf, "\\u%04x", c);
          out_ += buf;
        } else {
          out_ += c;
        }
    }
  }
  out_ += '"';
  needComma_ = true;
  return *this;
}
Writer& Writer::value(std::int64_t v) {
  comma();
  out_ += std::to_string(v);
  needComma_ = true;
  return *this;
}
Writer& Writer::value(double v) {
  comma();
  if (!std::isfinite(v)) v = 0;
  // The shortest text that reads back as exactly the same double.
  char buf[40];
  const auto r = std::to_chars(buf, buf + sizeof buf, v);
  out_.append(buf, r.ptr);
  needComma_ = true;
  return *this;
}
Writer& Writer::value(bool v) {
  comma();
  out_ += v ? "true" : "false";
  needComma_ = true;
  return *this;
}
Writer& Writer::raw(std::string_view jsonText) {
  comma();
  out_ += jsonText;
  needComma_ = true;
  return *this;
}

std::string toText(Value v) {
  if (!v.exists()) return "null";
  std::size_t len = 0;
  char* s = yyjson_val_write(v.raw(), 0, &len);
  std::string out = s ? std::string(s, len) : "null";
  std::free(s);
  return out;
}

}  // namespace pb::json
