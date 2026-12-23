#include "CameraTap.h"

#include <errno.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <span>
#include <string>
#include <vector>

#ifndef CM_NO_SDK
#include <pl/memory/Hook.hpp>
#include <pl/memory/Signature.hpp>
#endif

namespace cm {
namespace {

constexpr const char* kSigSetupCamera =
    "FF 03 04 D1 EE 3B 00 FD ED 33 08 6D EB 2B 09 6D E9 23 0A 6D FD 7B 0B A9 FA 67 0C A9 F8 5F 0D A9 F6 57 0E A9 F4 4F 0F A9 FD C3 02 91 59 D0 3B D5 F3 03 00 AA E0 03 01 AA 28 17 40 F9 F7 03 01 AA";
constexpr const char* kSigMatrixTop = "0A ?? 42 A9 E8 03 00 AA 0B 04 40 F9 29 01 0A 8B";
constexpr std::size_t kOwnerBase = 0x1100, kPointABase = 0x61c;

using SetupCameraFn = void (*)(void*, void*, float);
using MatrixTopFn = float* (*)(void*);

SetupCameraFn gOrig = nullptr;
MatrixTopFn gMatrixTop = nullptr;
std::size_t gPointA = 0;
std::size_t gOwnerOff = 0;
std::atomic<std::uintptr_t> gClient{0};
std::atomic<bool> gInstalled{false};
CameraTap::LogFn gLog;

std::mutex gMx;
CameraView gView;
std::atomic<int> gCalls{0};

double clockMs() {
  using namespace std::chrono;
  static const auto t0 = steady_clock::now();
  return duration<double, std::milli>(steady_clock::now() - t0).count();
}

bool safeRead(const void* address, void* out, std::size_t size) {
  if (!address) return false;
  struct iovec local { out, size };
  struct iovec remote { const_cast<void*>(address), size };
  const long got = syscall(SYS_process_vm_readv, getpid(), &local, 1UL, &remote, 1UL, 0UL);
  return got == static_cast<long>(size);
}

bool detectPointA(std::uintptr_t fn, std::size_t& pointA, std::size_t& ownerOff) {
  const auto* code = reinterpret_cast<const std::uint32_t*>(fn);
  std::size_t owner = 0;
  for (std::size_t i = 0; i < 0x700 / 4; ++i) {
    const std::uint32_t w = code[i];
    if ((w & 0xFFC003E0u) == (0xF9400000u | (19u << 5))) {
      const std::size_t imm = ((w >> 10) & 0xFFFu) * 8u;
      if (imm == kOwnerBase || imm == kOwnerBase - 8) { owner = imm; break; }
    }
  }
  if (!owner) return false;
  pointA = kPointABase + (owner - kOwnerBase);
  ownerOff = owner;
  return true;
}

void detour(void* camera, void* context, float extra) {
  if (gOrig) gOrig(camera, context, extra);
  try {
    if (!camera || !context || !gMatrixTop || !gPointA) return;
    if (gOwnerOff) {
      std::uintptr_t owner = 0;
      if (safeRead(static_cast<const unsigned char*>(camera) + gOwnerOff, &owner, sizeof(owner))) gClient.store(owner);
    }
    float* matrix = gMatrixTop(context);
    float m[16], pos[3];
    if (!matrix || !safeRead(matrix, m, sizeof(m))) return;
    if (!safeRead(static_cast<const unsigned char*>(camera) + gPointA, pos, sizeof(pos))) return;
    CameraTap::get().feedMatrix(m, pos, clockMs());
    if (gCalls.fetch_add(1) == 0 && gLog) gLog("camera tap: first frame received");
  } catch (...) {
  }
}

}  // namespace

void yawPitchFromMatrix(const float* m, float& yaw, float& pitch) {
  const float fx = -m[2], fy = -m[6], fz = -m[10];
  const float rad = 180.f / 3.14159265358979f;
  pitch = std::asin(std::fmax(-1.f, std::fmin(1.f, -fy))) * rad;
  yaw = std::atan2(-fx, fz) * rad;
}

CameraTap& CameraTap::get() {
  static CameraTap inst;
  return inst;
}

bool CameraTap::installed() const { return gInstalled.load(); }

std::uintptr_t CameraTap::clientInstance() const { return gClient.load(); }

void CameraTap::feedMatrix(const float* m, const float* pos, double nowMs) {
  for (int i = 0; i < 12; ++i) if (!std::isfinite(m[i])) return;
  for (int i = 0; i < 3; ++i) if (!std::isfinite(pos[i]) || std::fabs(pos[i]) > 3.0e7f) return;
  const float len = std::sqrt(m[2] * m[2] + m[6] * m[6] + m[10] * m[10]);
  if (len < 0.9f || len > 1.1f) return;
  float yaw, pitch;
  yawPitchFromMatrix(m, yaw, pitch);
  std::lock_guard<std::mutex> g(gMx);
  gView.valid = true;
  std::memcpy(gView.pos, pos, sizeof(gView.pos));
  gView.yaw = yaw;
  gView.pitch = pitch;
  gView.ageMs = nowMs;
}

CameraView CameraTap::snapshot() const {
  const double now = clockMs();
  std::lock_guard<std::mutex> g(gMx);
  CameraView v = gView;
  if (v.valid) v.ageMs = now - gView.ageMs;
  return v;
}

bool CameraTap::install(const LogFn& log) {
  gLog = log;
#ifdef CM_NO_SDK
  return false;
#else
  if (gInstalled.load()) return true;
  const std::vector<std::string> patterns = {kSigSetupCamera, kSigMatrixTop};
  const auto resolved = pl::memory::resolveSignatures(std::span<const std::string>(patterns.data(), patterns.size()), "libminecraftpe.so");
  auto find = [&](const char* p) -> std::uintptr_t {
    auto it = resolved.find(p);
    return it == resolved.end() ? 0 : it->second;
  };
  const std::uintptr_t setup = find(kSigSetupCamera), matrix = find(kSigMatrixTop);
  if (log) log(std::string("camera signatures: setupCamera=") + (setup ? "found" : "missing") + " matrixTop=" + (matrix ? "found" : "missing"));
  if (!setup || !matrix) return false;
  std::size_t pointA = 0, ownerOff = 0;
  if (!detectPointA(setup, pointA, ownerOff)) { if (log) log("camera layout not recognised - position API disabled"); return false; }
  gPointA = pointA;
  gOwnerOff = ownerOff;
  gMatrixTop = reinterpret_cast<MatrixTopFn>(matrix);
  const int rc = pl::memory::hook(reinterpret_cast<void*>(setup), reinterpret_cast<void*>(&detour), reinterpret_cast<void**>(&gOrig), pl::memory::HookPriority::Normal);
  if (rc != 0 || !gOrig) { if (log) log("camera hook failed, status " + std::to_string(rc)); return false; }
  gInstalled = true;
  if (log) log("camera tap installed, pointA offset " + std::to_string(gPointA) + ", owner offset " + std::to_string(gOwnerOff));
  return true;
#endif
}

}  // namespace cm
