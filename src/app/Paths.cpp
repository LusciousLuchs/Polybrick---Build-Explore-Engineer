#include "app/Paths.hpp"

#include <cstdlib>
#include <filesystem>

#include "core/util/Utf8Path.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>
#endif

namespace fs = std::filesystem;

namespace pb::paths {

namespace {
#ifdef _WIN32
std::string narrow(const wchar_t* w) {
  int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
  std::string s(n > 0 ? n - 1 : 0, '\0');
  if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
  return s;
}
std::string knownFolder(int csidl) {
  wchar_t buf[MAX_PATH];
  if (SHGetFolderPathW(nullptr, csidl | CSIDL_FLAG_CREATE, nullptr, 0, buf) == S_OK) return narrow(buf);
  return {};
}
#endif
std::string home() {
  const char* h = std::getenv("HOME");
  return h ? h : ".";
}
}  // namespace

std::string exePath() {
#ifdef _WIN32
  wchar_t buf[32768];
  DWORD n = GetModuleFileNameW(nullptr, buf, DWORD(std::size(buf)));
  if (n == 0 || n >= std::size(buf)) return {};
  return narrow(buf);
#else
  std::error_code ec;
  auto p = fs::read_symlink("/proc/self/exe", ec);
  return ec ? std::string() : p.string();
#endif
}

std::string findGameRoot(const std::string& override) {
  std::error_code ec;
  auto isRoot = [&](const fs::path& p) { return fs::is_directory(p / "data" / "parts", ec); };
  if (!override.empty()) return override;
  fs::path dir = pb::u8path(exePath()).parent_path();
  for (int i = 0; i < 5 && !dir.empty(); ++i) {
    if (isRoot(dir)) return u8string(dir);
    if (dir == dir.parent_path()) break;
    dir = dir.parent_path();
  }
  fs::path cwd = fs::current_path(ec);
  if (isRoot(cwd)) return u8string(cwd);
  return {};
}

std::string userDir() {
#ifdef _WIN32
  std::string base = knownFolder(CSIDL_APPDATA);
  if (!base.empty()) return u8string(pb::u8path(base) / "PolyBrick");
#endif
  const char* x = std::getenv("XDG_DATA_HOME");
  return u8string(pb::u8path(x && *x ? std::string(x) : home() + "/.local/share") / "polybrick");
}

std::string blueprintDir() {
#ifdef _WIN32
  std::string docs = knownFolder(CSIDL_PERSONAL);
  if (!docs.empty()) return u8string(pb::u8path(docs) / "PolyBrick" / "Blueprints");
#endif
  return u8string(pb::u8path(userDir()) / "blueprints");
}

std::string worldsDir() {
#ifdef _WIN32
  std::string docs = knownFolder(CSIDL_PERSONAL);
  if (!docs.empty()) return u8string(pb::u8path(docs) / "PolyBrick" / "Worlds");
#endif
  return u8string(pb::u8path(userDir()) / "worlds");
}

bool ensureDir(const std::string& dir) {
  std::error_code ec;
  fs::create_directories(pb::u8path(dir), ec);
  return fs::is_directory(pb::u8path(dir), ec);
}

}  // namespace pb::paths
