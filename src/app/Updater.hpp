// The auto-updater. At start-up (if the setting is on) it asks GitHub for the newest PolyBrick release. If it is
// newer, the player can download it from the Help menu or the notice; the download is checked against the release's
// published SHA-256, then installed when the game restarts: a small script waits for the game to close, unpacks the
// new version over the install folder and starts it again. Player files (settings, blueprints) live elsewhere and
// are never touched.
//
// On Linux the game runs under Wine, started by the PolyBrick launcher, which updates the game itself before
// starting it; there, this updater only reports.
#pragma once

#include <atomic>
#include <mutex>
#include <string>
#include <thread>

namespace pb {

// The GitHub repository releases come from.
inline constexpr const char* kReleaseRepo = "LusciousLuchs/Polybrick---Build-Explore-Engineer";

// -1, 0 or 1. Accepts "v0.1.0", "0.1", "1.2.3-beta" (a pre-release sorts before its release).
int compareVersions(const std::string& a, const std::string& b);

struct ReleaseInfo {
  std::string version;   // without the leading "v"
  std::string pageUrl;   // the release page, for "What's new"
  std::string notes;
  std::string zipUrl, zipName, shaUrl;
};

// Reads GitHub's "latest release" JSON. False if it has no Windows zip and checksum.
bool parseRelease(const std::string& json, ReleaseInfo& out, std::string& error);

class Updater {
 public:
  enum class State { Idle, Checking, UpToDate, Available, Downloading, Ready, Failed, Managed };

  Updater(std::string currentVersion, std::string workDir);
  ~Updater();

  void checkAsync();
  void downloadAsync();
  // Starts the install script and returns true: the caller must then quit. False (with message()) if it can't.
  bool installAndRestart();

  State state() const { return state_.load(); }
  // Failed while downloading or installing the new version (not while checking for one): Download tries again.
  bool failedUpdating() const { return state() == State::Failed && failedUpdating_.load(); }
  float progress() const { return progress_.load(); }
  std::string message() const;
  ReleaseInfo latest() const;
  const std::string& currentVersion() const { return current_; }
  // Set when the last install didn't work (the game was started again on the old version); empty otherwise.
  const std::string& installNote() const { return installNote_; }
  // True when the game runs under Wine (on Linux), where the launcher does updates.
  static bool underWine();

 private:
  void join();
  void setState(State s, std::string msg);

  std::string current_, workDir_, installNote_;
  std::atomic<State> state_{State::Idle};
  std::atomic<float> progress_{0};
  std::atomic<bool> failedUpdating_{false};
  mutable std::mutex mu_;
  std::string message_;
  ReleaseInfo latest_;
  std::string zipPath_;
  std::thread worker_;
};

}  // namespace pb
