// UTF-8 strings <-> std::filesystem::path. Paths are UTF-8 std::string throughout PolyBrick; on Windows a path
// built straight from a std::string would use the ANSI code page instead, and lose non-English folder names.
#pragma once

#include <filesystem>
#include <string>

namespace pb {

inline std::filesystem::path u8path(const std::string& s) {
  return std::filesystem::path(std::u8string(s.begin(), s.end()));
}
inline std::string u8string(const std::filesystem::path& p) {
  const std::u8string s = p.u8string();
  return std::string(s.begin(), s.end());
}

}  // namespace pb
