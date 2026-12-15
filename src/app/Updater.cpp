#include "app/Updater.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <vector>

#include "core/util/Json.hpp"
#include "core/util/Utf8Path.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#include <winhttp.h>
#endif

namespace fs = std::filesystem;

namespace pb {

// ---- Versions and release JSON (portable, unit-tested) -----------------------------------------------------------

int compareVersions(const std::string& a, const std::string& b) {
  auto split = [](std::string v, std::vector<long>& nums, std::string& pre) {
    if (!v.empty() && (v[0] == 'v' || v[0] == 'V')) v.erase(0, 1);
    const auto dash = v.find_first_of("-+");
    if (dash != std::string::npos) {
      if (v[dash] == '-') pre = v.substr(dash + 1);
      v.resize(dash);
    }
    std::size_t i = 0;
    while (i <= v.size()) {
      std::size_t j = v.find('.', i);
      if (j == std::string::npos) j = v.size();
      nums.push_back(std::strtol(v.substr(i, j - i).c_str(), nullptr, 10));
      i = j + 1;
    }
    while (nums.size() > 1 && nums.back() == 0) nums.pop_back();
  };
  std::vector<long> na, nb;
  std::string pa, pb2;
  split(a, na, pa);
  split(b, nb, pb2);
  for (std::size_t i = 0; i < std::max(na.size(), nb.size()); ++i) {
    const long x = i < na.size() ? na[i] : 0, y = i < nb.size() ? nb[i] : 0;
    if (x != y) return x < y ? -1 : 1;
  }
  if (pa == pb2) return 0;
  if (pa.empty()) return 1;   // 1.0 > 1.0-beta
  if (pb2.empty()) return -1;
  return pa < pb2 ? -1 : 1;
}

bool parseRelease(const std::string& text, ReleaseInfo& out, std::string& error) {
  json::Document doc;
  if (!doc.parse(text, "release", error)) return false;
  json::Value r = doc.root();
  std::string tag = r.str("tag_name");
  if (tag.empty()) {
    error = "the release has no version tag";
    return false;
  }
  out = {};
  out.version = (tag[0] == 'v' || tag[0] == 'V') ? tag.substr(1) : tag;
  out.pageUrl = r.str("html_url");
  out.notes = r.str("body");
  for (json::Value a : r.get("assets").items()) {
    const std::string name = a.str("name"), url = a.str("browser_download_url");
    auto ends = [&](const char* s) {
      const std::string e(s);
      return name.size() >= e.size() && name.compare(name.size() - e.size(), e.size(), e) == 0;
    };
    if (ends("-windows.zip")) {
      out.zipUrl = url;
      out.zipName = name;
    } else if (ends("-windows.zip.sha256")) {
      out.shaUrl = url;
    }
  }
  if (out.zipUrl.empty() || out.shaUrl.empty()) {
    error = "the release has no Windows download";
    return false;
  }
  return true;
}

// ---- Updater ------------------------------------------------------------------------------------------------------

Updater::Updater(std::string currentVersion, std::string workDir)
    : current_(std::move(currentVersion)), workDir_(std::move(workDir)) {
  // POLYBRICK_TEST_UPDATER lets the Windows updater run under Wine, for testing it.
  if (underWine() && !std::getenv("POLYBRICK_TEST_UPDATER"))
    setState(State::Managed, "Updates are installed by the PolyBrick launcher on Linux.");
  // The install script leaves this note when it couldn't put the new version in place.
  std::error_code ec;
  const fs::path note = u8path(workDir_) / "update" / "install-failed.txt";
  if (fs::exists(note, ec)) {
    fs::remove(note, ec);
    installNote_ = "The last update couldn't be installed, so you still have " + current_ +
                   ". Try again, or get it from the releases page.";
  }
}

Updater::~Updater() { join(); }

void Updater::join() {
  if (worker_.joinable()) worker_.join();
}

void Updater::setState(State s, std::string msg) {
  {
    std::lock_guard<std::mutex> l(mu_);
    message_ = std::move(msg);
  }
  // A failure while downloading or installing (rather than while checking) is the player's to retry.
  if (s == State::Failed) failedUpdating_ = state_.load() == State::Downloading || state_.load() == State::Ready;
  state_.store(s);
}

std::string Updater::message() const {
  std::lock_guard<std::mutex> l(mu_);
  return message_;
}

ReleaseInfo Updater::latest() const {
  std::lock_guard<std::mutex> l(mu_);
  return latest_;
}

#ifdef _WIN32

namespace {

std::wstring widen(const std::string& s) {
  int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), int(s.size()), nullptr, 0);
  std::wstring w(std::size_t(n), L'\0');
  if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), int(s.size()), w.data(), n);
  return w;
}

// GET over HTTPS, following redirects. `sink` receives the body in pieces; `total` is the size if the server says.
bool httpGet(const std::string& url, const std::function<bool(const char*, std::size_t, std::uint64_t total)>& sink,
             std::string& error) {
  const std::wstring wurl = widen(url);
  URL_COMPONENTS uc{};
  uc.dwStructSize = sizeof uc;
  wchar_t host[256], path[2048];
  uc.lpszHostName = host;
  uc.dwHostNameLength = 256;
  uc.lpszUrlPath = path;
  uc.dwUrlPathLength = 2048;
  if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc) || uc.nScheme != INTERNET_SCHEME_HTTPS) {
    error = "bad download address";
    return false;
  }
  HINTERNET s = WinHttpOpen(L"PolyBrick-Updater", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                            WINHTTP_NO_PROXY_BYPASS, 0);
  if (!s) s = WinHttpOpen(L"PolyBrick-Updater", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                          WINHTTP_NO_PROXY_BYPASS, 0);
  if (!s) {
    error = "no internet access";
    return false;
  }
  bool ok = false;
  HINTERNET c = WinHttpConnect(s, host, uc.nPort, 0);
  HINTERNET r = nullptr;
  if (c) r = WinHttpOpenRequest(c, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                WINHTTP_FLAG_SECURE);
  if (r) {
    const wchar_t* hdr = L"Accept: application/vnd.github+json, application/octet-stream, */*\r\n";
    if (WinHttpSendRequest(r, hdr, DWORD(-1), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(r, nullptr)) {
      DWORD status = 0, sz = sizeof status;
      WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                          &status, &sz, WINHTTP_NO_HEADER_INDEX);
      wchar_t lenBuf[32];
      DWORD lenSz = sizeof lenBuf;
      std::uint64_t total = 0;
      if (WinHttpQueryHeaders(r, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, lenBuf, &lenSz,
                              WINHTTP_NO_HEADER_INDEX))
        total = std::wcstoull(lenBuf, nullptr, 10);
      if (status == 200) {
        ok = true;
        std::vector<char> buf(1 << 16);
        for (;;) {
          DWORD got = 0;
          if (!WinHttpReadData(r, buf.data(), DWORD(buf.size()), &got)) {
            ok = false;
            error = "the download was cut off";
            break;
          }
          if (got == 0) break;
          if (!sink(buf.data(), got, total)) {
            ok = false;
            error = "can't save the download";
            break;
          }
        }
      } else if (status == 404) {
        error = "no release has been published yet";
      } else if (status == 403) {
        error = "GitHub refused the request (it may be limiting requests, or a network filter is blocking it); try again later";
      } else {
        error = "the server answered " + std::to_string(status);
      }
    } else {
      error = "can't reach GitHub (are you online?)";
    }
  } else {
    error = "can't reach GitHub (are you online?)";
  }
  if (r) WinHttpCloseHandle(r);
  if (c) WinHttpCloseHandle(c);
  WinHttpCloseHandle(s);
  return ok;
}

bool sha256File(const std::string& path, std::string& hex) {
  std::ifstream in(u8path(path), std::ios::binary);
  if (!in) return false;
  BCRYPT_ALG_HANDLE alg = nullptr;
  BCRYPT_HASH_HANDLE h = nullptr;
  if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return false;
  bool ok = BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0) == 0;
  std::vector<char> buf(1 << 16);
  while (ok && in) {
    in.read(buf.data(), std::streamsize(buf.size()));
    const auto n = in.gcount();
    if (n > 0) ok = BCryptHashData(h, reinterpret_cast<PUCHAR>(buf.data()), ULONG(n), 0) == 0;
  }
  unsigned char d[32];
  ok = ok && BCryptFinishHash(h, d, 32, 0) == 0;
  if (h) BCryptDestroyHash(h);
  BCryptCloseAlgorithmProvider(alg, 0);
  if (!ok) return false;
  static const char* x = "0123456789abcdef";
  hex.clear();
  for (unsigned char c : d) {
    hex += x[c >> 4];
    hex += x[c & 15];
  }
  return true;
}

// A path inside double quotes in a .cmd script: % would start a variable.
std::string cmdPath(std::string p) {
  std::string out;
  for (char c : p) {
    if (c == '%') out += '%';
    out += c;
  }
  return out;
}

// A path inside single quotes in PowerShell (itself inside a .cmd line): ' is doubled.
std::string psPath(const std::string& p) {
  std::string out;
  for (char c : cmdPath(p)) {
    if (c == '\'') out += '\'';
    out += c;
  }
  return out;
}

std::string installDir() {
  wchar_t buf[32768];
  DWORD n = GetModuleFileNameW(nullptr, buf, DWORD(std::size(buf)));
  if (n == 0 || n >= std::size(buf)) return {};
  std::wstring w(buf, n);
  return u8string(fs::path(w).parent_path());
}

}  // namespace

bool Updater::underWine() {
  HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
  return ntdll && GetProcAddress(ntdll, "wine_get_version") != nullptr;
}

void Updater::checkAsync() {
  const State s = state();
  if (s == State::Checking || s == State::Downloading || s == State::Managed) return;
  join();
  setState(State::Checking, "Checking for updates...");
  worker_ = std::thread([this] {
    std::string body, error;
    const std::string url = std::string("https://api.github.com/repos/") + kReleaseRepo + "/releases/latest";
    const bool got = httpGet(url, [&](const char* p, std::size_t n, std::uint64_t) {
      if (body.size() + n > (8u << 20)) return false;
      body.append(p, n);
      return true;
    }, error);
    ReleaseInfo info;
    if (!got || !parseRelease(body, info, error)) {
      setState(State::Failed, "Couldn't check for updates: " + error);
      return;
    }
    {
      std::lock_guard<std::mutex> l(mu_);
      latest_ = info;
    }
    if (compareVersions(info.version, current_) > 0)
      setState(State::Available, "PolyBrick " + info.version + " is available (you have " + current_ + ").");
    else
      setState(State::UpToDate, "PolyBrick is up to date (" + current_ + ").");
  });
}

void Updater::downloadAsync() {
  if (state() != State::Available && state() != State::Failed) return;
  const ReleaseInfo info = latest();
  if (info.zipUrl.empty()) return;
  join();
  progress_ = 0;
  setState(State::Downloading, "Downloading PolyBrick " + info.version + "...");
  worker_ = std::thread([this, info] {
    std::error_code ec;
    const fs::path dir = u8path(workDir_) / "update";
    fs::create_directories(dir, ec);
    std::string shaText, error;
    if (!httpGet(info.shaUrl, [&](const char* p, std::size_t n, std::uint64_t) {
          if (shaText.size() + n > 4096) return false;
          shaText.append(p, n);
          return true;
        }, error)) {
      setState(State::Failed, "Download failed: " + error);
      return;
    }
    std::string want;
    for (char ch : shaText) {
      if (std::isxdigit(static_cast<unsigned char>(ch))) want += char(std::tolower(static_cast<unsigned char>(ch)));
      else if (!want.empty()) break;
    }
    if (want.size() != 64) {
      setState(State::Failed, "Download failed: the release's checksum file is damaged");
      return;
    }
    const fs::path zip = dir / u8path(info.zipName);
    {
      std::ofstream out(zip, std::ios::binary | std::ios::trunc);
      std::uint64_t got = 0;
      if (!out || !httpGet(info.zipUrl, [&](const char* p, std::size_t n, std::uint64_t total) {
            out.write(p, std::streamsize(n));
            got += n;
            if (total) progress_ = float(double(got) / double(total));
            return bool(out);
          }, error)) {
        setState(State::Failed, "Download failed: " + (error.empty() ? std::string("can't write the file") : error));
        return;
      }
    }
    std::string have;
    if (!sha256File(u8string(zip), have) || have != want) {
      fs::remove(zip, ec);
      setState(State::Failed, "Download failed: the file didn't match its checksum. Try again.");
      return;
    }
    {
      std::lock_guard<std::mutex> l(mu_);
      zipPath_ = u8string(zip);
    }
    progress_ = 1;
    setState(State::Ready, "PolyBrick " + info.version + " is ready. Restart to install it.");
  });
}

bool Updater::installAndRestart() {
  if (state() != State::Ready) return false;
  std::string zip;
  {
    std::lock_guard<std::mutex> l(mu_);
    zip = zipPath_;
  }
  const std::string dest = installDir();
  if (dest.empty()) {
    setState(State::Failed, "Can't find the install folder.");
    return false;
  }
  const fs::path dir = u8path(workDir_) / "update";
  const fs::path staging = dir / "staging";
  const fs::path script = dir / "install-update.cmd";
  std::error_code ec;
  fs::create_directories(dir, ec);
  const DWORD pid = GetCurrentProcessId();
  // The zip holds a PolyBrick folder; its contents go over the install folder.
  const std::string stg = cmdPath(u8string(staging)), cd = cmdPath(dest);
  std::ofstream s(script, std::ios::binary | std::ios::trunc);
  s << "@echo off\r\n"
    << "chcp 65001 >nul\r\n"
    << "title Updating PolyBrick\r\n"
    << ":wait\r\n"
    << "tasklist /FI \"PID eq " << pid << "\" 2>nul | find \"" << pid << "\" >nul && (timeout /t 1 /nobreak >nul & goto wait)\r\n"
    << "if exist \"" << stg << "\" rmdir /s /q \"" << stg << "\"\r\n"
    << "powershell -NoProfile -ExecutionPolicy Bypass -Command \"Expand-Archive -LiteralPath '" << psPath(zip)
    << "' -DestinationPath '" << psPath(u8string(staging)) << "' -Force\"\r\n"
    << "if errorlevel 1 goto failed\r\n"
    // Game data is mirrored (a part file the new version dropped must go); top-level files are copied over.
    << "robocopy \"" << cmdPath(u8string(staging / "PolyBrick" / "data")) << "\" \"" << cd << "\\data\" /MIR /NFL /NDL /NJH /NJS /NP >nul\r\n"
    << "if errorlevel 8 goto failed\r\n"
    << "robocopy \"" << cmdPath(u8string(staging / "PolyBrick" / "art")) << "\" \"" << cd << "\\art\" /MIR /NFL /NDL /NJH /NJS /NP >nul\r\n"
    << "if errorlevel 8 goto failed\r\n"
    << "robocopy \"" << cmdPath(u8string(staging / "PolyBrick")) << "\" \"" << cd << "\" /E /XD data art /NFL /NDL /NJH /NJS /NP >nul\r\n"
    << "if errorlevel 8 goto failed\r\n"
    << "rmdir /s /q \"" << stg << "\"\r\n"
    << "del \"" << cmdPath(zip) << "\"\r\n"
    << "start \"\" \"" << cd << "\\polybrick.exe\"\r\n"
    << "exit /b 0\r\n"
    << ":failed\r\n"
    // The window is minimised, so a message here would go unseen: leave a note for the game, and start it again.
    << "echo failed> \"" << cmdPath(u8string(dir / "install-failed.txt")) << "\"\r\n"
    << "start \"\" \"" << cd << "\\polybrick.exe\"\r\n";
  s.close();
  if (!s) {
    setState(State::Failed, "Can't write the update script.");
    return false;
  }
  std::wstring cmd = L"cmd.exe /c \"\"" + fs::path(script).wstring() + L"\"\"";
  STARTUPINFOW si{};
  si.cb = sizeof si;
  si.dwFlags = STARTF_USESHOWWINDOW;
  si.wShowWindow = SW_SHOWMINNOACTIVE;
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NEW_CONSOLE, nullptr, nullptr, &si, &pi)) {
    setState(State::Failed, "Can't start the update.");
    return false;
  }
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return true;
}

#else  // Not Windows: the game itself only runs on Windows; this keeps the portable parts building for tests.

bool Updater::underWine() { return false; }
void Updater::checkAsync() { setState(State::Failed, "Updates are only available on Windows."); }
void Updater::downloadAsync() {}
bool Updater::installAndRestart() { return false; }

#endif

}  // namespace pb
