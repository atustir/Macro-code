#pragma once
#include <cstdint>
#include <functional>
#include <string>

namespace cm {

struct CameraView {
  bool valid = false;
  float pos[3] = {0, 0, 0};
  float yaw = 0, pitch = 0;
  double ageMs = 1e9;
};

class CameraTap {
public:
  using LogFn = std::function<void(const std::string&)>;
  static CameraTap& get();
  bool install(const LogFn& log);
  bool installed() const;
  CameraView snapshot() const;
  std::uintptr_t clientInstance() const;
  void feedMatrix(const float* m, const float* pos, double nowMs);
};

void yawPitchFromMatrix(const float* m, float& yaw, float& pitch);

}  // namespace cm
