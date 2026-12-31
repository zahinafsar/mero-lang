#include "target.hpp"

#include <stdexcept>
#include <vector>

namespace trust {

namespace {

const std::vector<Target> targets = {
    {"macos-arm64", System::MacOS, "arm64-apple-macosx13.3.0", "apple-m1", true, false},
    {"macos-x64", System::MacOS, "x86_64-apple-macosx13.3.0", "x86-64-v2", false, false},
    {"linux-x64", System::Linux, "x86_64-unknown-linux-musl", "x86-64-v2", false, false},
    {"linux-arm64", System::Linux, "aarch64-unknown-linux-musl", "generic", true, false},
    {"linux-x64-gnu", System::Linux, "x86_64-unknown-linux-gnu", "x86-64-v2", false, true},
    {"linux-arm64-gnu", System::Linux, "aarch64-unknown-linux-gnu", "generic", true, true},
    {"windows-x64", System::Windows, "x86_64-w64-windows-gnu", "x86-64-v2", false, false},
    {"wasm", System::Web, "wasm32-unknown-wasip1", "generic", false, false},
};

#if defined(__APPLE__) && defined(__aarch64__)
const char *hostName = "macos-arm64";
#elif defined(__APPLE__)
const char *hostName = "macos-x64";
#elif defined(__linux__) && defined(__aarch64__)
const char *hostName = "linux-arm64";
#elif defined(__linux__)
const char *hostName = "linux-x64";
#elif defined(_WIN32)
const char *hostName = "windows-x64";
#else
const char *hostName = "wasm";
#endif

}

const Target &hostTarget() {
  static const Target &host = findTarget(hostName);
  return host;
}

const Target &findTarget(const std::string &name) {
  for (const Target &target : targets) {
    if (target.name == name) {
      return target;
    }
  }
  throw std::runtime_error("unknown target '" + name + "', choose one of " + targetNames());
}

std::string targetNames() {
  std::string result;
  for (const Target &target : targets) {
    if (!result.empty()) {
      result += ", ";
    }
    result += target.name;
  }
  return result;
}

}
