#pragma once

#include <optional>
#include <string>

namespace trust {

enum class System {
  MacOS,
  Linux,
  Windows,
  Web,
};

struct Target {
  std::string name;
  System system;
  std::string triple;
  std::string cpu;
  bool isArm;
  bool usesGlibc;
};

const Target &hostTarget();
const Target &findTarget(const std::string &name);
std::string targetNames();

}
