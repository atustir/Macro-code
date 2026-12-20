#include "Actuator.h"

#include <pthread.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace cm {
namespace {

constexpr std::size_t kAppCurBuf = 0xC0, kAppMutex = 0xC8, kAppBuffers = 0x60, kBufStride = 0x30;
constexpr std::size_t kBufMotion = 0x00, kBufMotionCount = 0x08, kBufMotionCap = 0x10;
constexpr std::size_t kBufKey = 0x18, kBufKeyCount = 0x20, kBufKeyCap = 0x28;
constexpr std::size_t kMotionSize = 0x6E0, kKeySize = 0x40;
constexpr std::size_t mDev = 0x00, mSrc = 0x04, mAct = 0x08, mTime = 0x10, mDown = 0x18, mActBtn = 0x28,
                      mBtnState = 0x2C, mPtrCount = 0x38, mPtr0 = 0x3C;
constexpr std::size_t pId = 0, pTool = 4, pAxis = 8, pRawX = 0xC8, pRawY = 0xCC;
constexpr std::size_t kDev = 0x00, kSrc = 0x04, kAct = 0x08, kTime = 0x10, kDownT = 0x18, kCode = 0x30, kUni = 0x38;

constexpr int kActMove = 2, kActBtnPress = 11, kActBtnRelease = 12;
constexpr int kSrcMouseRel = 0x20004;
constexpr float kMaxLookPerFrame = 500.f;

template <class T> T rd(const void* base, std::size_t off) {
  T v; std::memcpy(&v, static_cast<const unsigned char*>(base) + off, sizeof(T)); return v;
}
template <class T> void wr(void* base, std::size_t off, T v) {
  std::memcpy(static_cast<unsigned char*>(base) + off, &v, sizeof(T));
}
bool plausible(const void* p) {
  auto v = reinterpret_cast<std::uintptr_t>(p);
  return v > 0x10000 && (v & 7) == 0;
}
bool isMouseSrc(int s) { return (s & 0x2002) == 0x2002 || (s & 0x20004) == 0x20004; }
bool isKeySrc(int s) { return (s & 0x101) == 0x101; }
std::int64_t toNs(double ms) { return static_cast<std::int64_t>(ms * 1e6); }

int unicodeFor(int keyCode) {
  if (keyCode >= 29 && keyCode <= 54) return 'a' + (keyCode - 29);
  if (keyCode >= 7 && keyCode <= 16) return '0' + (keyCode - 7);
  if (keyCode == 62) return ' ';
  return 0;
}

}  // namespace

void Actuator::setKey(int keyCode, bool down) {
  if (keyCode <= 0) return;
  std::lock_guard<std::mutex> g(mMx);
  if (down) mWantKeys.insert(keyCode); else mWantKeys.erase(keyCode);
}

void Actuator::tapKey(int keyCode) {
  if (keyCode <= 0) return;
  std::lock_guard<std::mutex> g(mMx);
  if (mTaps.size() < 256) mTaps.push_back({false, keyCode, 0});
}

void Actuator::setButton(int bit, bool down) {
  std::lock_guard<std::mutex> g(mMx);
  if (down) mWantBtn |= bit; else mWantBtn &= ~bit;
}

void Actuator::tapButton(int bit) {
  std::lock_guard<std::mutex> g(mMx);
  if (mTaps.size() < 256) mTaps.push_back({true, bit, 0});
}

void Actuator::look(float dx, float dy) {
  if (!std::isfinite(dx) || !std::isfinite(dy)) return;
  std::lock_guard<std::mutex> g(mMx);
  mLookX = std::clamp(mLookX + dx, -20000.f, 20000.f);
  mLookY = std::clamp(mLookY + dy, -20000.f, 20000.f);
}

void Actuator::releaseAll() {
  std::lock_guard<std::mutex> g(mMx);
  mWantKeys.clear();
  mWantBtn = 0;
  mLookX = mLookY = 0;
  for (auto it = mTaps.begin(); it != mTaps.end();) {
    if (it->phase == 0) it = mTaps.erase(it); else ++it;
  }
}

bool Actuator::idleLocked() const {
  return mWantKeys.empty() && mDownKeys.empty() && mTapDownKeys.empty() && mWantBtn == 0 && mDownBtn == 0 &&
         mTapDownBtn == 0 && mTaps.empty() && std::fabs(mLookX) < 0.001f && std::fabs(mLookY) < 0.001f;
}

std::size_t Actuator::pendingTaps() {
  std::lock_guard<std::mutex> g(mMx);
  return mTaps.size();
}

bool Actuator::busy() {
  std::lock_guard<std::mutex> g(mMx);
  return !idleLocked();
}

bool Actuator::appendMotion(void* buf, int src, int action, int actionButton, int buttonState, float x, float y, double nowMs) {
  auto* arr = reinterpret_cast<unsigned char*>(rd<std::uintptr_t>(buf, kBufMotion));
  auto cnt = rd<std::uint64_t>(buf, kBufMotionCount);
  auto cap = rd<std::uint64_t>(buf, kBufMotionCap);
  if (!plausible(arr) || cap == 0 || cap > (1u << 20) || cnt >= cap) {
    if (!mWarnedCap) { say("motion buffer full or not allocated (cap=" + std::to_string(cap) + ", cnt=" + std::to_string(cnt) + ")"); mWarnedCap = true; }
    return false;
  }
  unsigned char* ev = arr + cnt * kMotionSize;
  std::memset(ev, 0, kMotionSize);
  wr<std::int32_t>(ev, mDev, mMouseDev);
  wr<std::int32_t>(ev, mSrc, src);
  wr<std::int32_t>(ev, mAct, action);
  wr<std::int64_t>(ev, mTime, toNs(nowMs));
  wr<std::int64_t>(ev, mDown, toNs(nowMs));
  wr<std::int32_t>(ev, mActBtn, actionButton);
  wr<std::int32_t>(ev, mBtnState, buttonState);
  wr<std::uint32_t>(ev, mPtrCount, 1);
  unsigned char* p = ev + mPtr0;
  wr<std::int32_t>(p, pId, 0);
  wr<std::int32_t>(p, pTool, 3);
  wr<float>(p, pAxis + 0, x);
  wr<float>(p, pAxis + 4, y);
  wr<float>(p, pAxis + 8, buttonState != 0 ? 1.f : 0.f);
  wr<float>(p, pRawX, x);
  wr<float>(p, pRawY, y);
  wr<std::uint64_t>(buf, kBufMotionCount, cnt + 1);
  ++mNMouse;
  return true;
}

bool Actuator::appendKey(void* buf, int action, int keyCode, double nowMs) {
  auto* arr = reinterpret_cast<unsigned char*>(rd<std::uintptr_t>(buf, kBufKey));
  auto cnt = rd<std::uint64_t>(buf, kBufKeyCount);
  auto cap = rd<std::uint64_t>(buf, kBufKeyCap);
  if (!plausible(arr) || cap == 0 || cap > (1u << 20) || cnt >= cap) {
    if (!mWarnedCap) { say("key buffer full or not allocated (cap=" + std::to_string(cap) + ")"); mWarnedCap = true; }
    return false;
  }
  unsigned char* ev = arr + cnt * kKeySize;
  std::memset(ev, 0, kKeySize);
  wr<std::int32_t>(ev, kDev, mKeyDev);
  wr<std::int32_t>(ev, kSrc, 0x101);
  wr<std::int32_t>(ev, kAct, action);
  wr<std::int64_t>(ev, kTime, toNs(nowMs));
  wr<std::int64_t>(ev, kDownT, toNs(nowMs));
  wr<std::int32_t>(ev, kCode, keyCode);
  wr<std::uint32_t>(ev, kUni, action == 0 ? static_cast<std::uint32_t>(unicodeFor(keyCode)) : 0u);
  wr<std::uint64_t>(buf, kBufKeyCount, cnt + 1);
  ++mNKeys;
  return true;
}

void Actuator::onSwap(void* app, double nowMs) {
  ++mFrames;
  {
    std::lock_guard<std::mutex> g(mMx);
    if (idleLocked()) return;
  }
  if (!plausible(app)) return;
  const int cur = rd<std::int32_t>(app, kAppCurBuf);
  if (cur != 0 && cur != 1) {
    if (!mLayoutFailed.exchange(true)) say("android_app layout check failed (currentInputBuffer=" + std::to_string(cur) + ") - injection disabled");
    return;
  }
  auto* mtx = reinterpret_cast<pthread_mutex_t*>(static_cast<unsigned char*>(app) + kAppMutex);
  void* buf = static_cast<unsigned char*>(app) + kAppBuffers + static_cast<std::size_t>(cur) * kBufStride;

  pthread_mutex_lock(mtx);
  try {
    auto* marr = reinterpret_cast<unsigned char*>(rd<std::uintptr_t>(buf, kBufMotion));
    const auto mcnt = rd<std::uint64_t>(buf, kBufMotionCount);
    if (plausible(marr) && mcnt > 0 && mcnt < (1u << 20)) {
      for (std::uint64_t i = 0; i < mcnt; ++i) {
        const unsigned char* ev = marr + i * kMotionSize;
        const int src = rd<std::int32_t>(ev, mSrc);
        if (!isMouseSrc(src)) continue;
        mHaveMouse = true;
        mMouseDev = rd<std::int32_t>(ev, mDev);
        mMouseSrc = src;
        mRealButtons = rd<std::int32_t>(ev, mBtnState);
        if ((src & 0x2002) == 0x2002 && rd<std::uint32_t>(ev, mPtrCount) > 0) {
          mX = rd<float>(ev + mPtr0, pAxis + 0);
          mY = rd<float>(ev + mPtr0, pAxis + 4);
        }
      }
    }
    auto* karr = reinterpret_cast<unsigned char*>(rd<std::uintptr_t>(buf, kBufKey));
    const auto kcnt = rd<std::uint64_t>(buf, kBufKeyCount);
    if (plausible(karr) && kcnt > 0 && kcnt < (1u << 20)) {
      for (std::uint64_t i = 0; i < kcnt; ++i) {
        const unsigned char* ev = karr + i * kKeySize;
        if (isKeySrc(rd<std::int32_t>(ev, kSrc))) mKeyDev = rd<std::int32_t>(ev, kDev);
      }
    }

    std::lock_guard<std::mutex> g(mMx);
    const bool absolute = (mMouseSrc & 0x2002) == 0x2002 && (mMouseSrc & 0x20004) != 0x20004;
    const float bx = absolute ? mX : 0.f, by = absolute ? mY : 0.f;
    int emitted = 0;

    for (auto it = mTaps.begin(); it != mTaps.end();) {
      if (it->phase == 1) {
        bool ok = true;
        if (it->button) {
          mTapDownBtn &= ~it->code;
          ok = appendMotion(buf, mMouseSrc, kActBtnRelease, it->code, mRealButtons | mWantBtn | mTapDownBtn, bx, by, nowMs);
          if (ok) mDownBtn = (mDownBtn & ~it->code) | (mWantBtn & it->code);
        } else {
          mTapDownKeys.erase(it->code);
          ok = appendKey(buf, 1, it->code, nowMs);
        }
        if (!ok) { ++it; continue; }
        ++emitted;
        it = mTaps.erase(it);
      } else {
        const bool held = it->button ? ((mWantBtn | mDownBtn | mTapDownBtn) & it->code) != 0
                                     : (mWantKeys.count(it->code) || mDownKeys.count(it->code) || mTapDownKeys.count(it->code));
        if (held) { it = mTaps.erase(it); continue; }
        bool ok;
        if (it->button) {
          mTapDownBtn |= it->code;
          ok = appendMotion(buf, mMouseSrc, kActBtnPress, it->code, mRealButtons | mWantBtn | mTapDownBtn, bx, by, nowMs);
        } else {
          mTapDownKeys.insert(it->code);
          ok = appendKey(buf, 0, it->code, nowMs);
        }
        if (!ok) {
          if (it->button) mTapDownBtn &= ~it->code; else mTapDownKeys.erase(it->code);
          ++it;
          continue;
        }
        ++emitted;
        it->phase = 1;
        ++it;
      }
    }

    for (auto it = mDownKeys.begin(); it != mDownKeys.end();) {
      if (!mWantKeys.count(*it)) {
        if (!appendKey(buf, 1, *it, nowMs)) break;
        ++emitted;
        it = mDownKeys.erase(it);
      } else ++it;
    }
    for (int code : mWantKeys) {
      if (mDownKeys.count(code)) continue;
      if (!appendKey(buf, 0, code, nowMs)) break;
      ++emitted;
      mDownKeys.insert(code);
    }

    for (int bit : {kBtnLeft, kBtnRight, kBtnMiddle}) {
      const bool want = (mWantBtn & bit) != 0, down = (mDownBtn & bit) != 0;
      if (want == down) continue;
      const int state = want ? (mDownBtn | bit) : (mDownBtn & ~bit);
      if (!appendMotion(buf, mMouseSrc, want ? kActBtnPress : kActBtnRelease, bit, mRealButtons | state | mTapDownBtn, bx, by, nowMs)) break;
      ++emitted;
      mDownBtn = state;
    }

    if (std::fabs(mLookX) >= 0.001f || std::fabs(mLookY) >= 0.001f) {
      const float dx = std::clamp(mLookX, -kMaxLookPerFrame, kMaxLookPerFrame);
      const float dy = std::clamp(mLookY, -kMaxLookPerFrame, kMaxLookPerFrame);
      const int src = (mMouseSrc & 0x20004) == 0x20004 ? mMouseSrc : kSrcMouseRel;
      if (appendMotion(buf, src, kActMove, 0, mRealButtons | mDownBtn | mTapDownBtn, dx, dy, nowMs)) {
        mLookX -= dx;
        mLookY -= dy;
        ++emitted;
      }
    }

    if (emitted > 0 && !mLoggedFirst) {
      mLoggedFirst = true;
      say("first injection: events=" + std::to_string(emitted) + " mouseSrc=" + std::to_string(mMouseSrc) +
          " realMouse=" + (mHaveMouse ? "1" : "0"));
    }
  } catch (...) {
  }
  pthread_mutex_unlock(mtx);
}

}  // namespace cm
