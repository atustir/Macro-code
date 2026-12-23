#include "Actuator.h"

#include <pthread.h>
#include <time.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace cm {
namespace {

constexpr std::size_t kAppCurBuf = 0xC0, kAppMutex = 0xC8, kAppBuffers = 0x60, kBufStride = 0x30;
constexpr std::size_t kBufMotion = 0x00, kBufMotionCount = 0x08, kBufMotionCap = 0x10;
constexpr std::size_t kBufKey = 0x18, kBufKeyCount = 0x20, kBufKeyCap = 0x28;
constexpr std::size_t kMotionSize = 0x6E0, kKeySize = 0x40;
constexpr std::size_t mDev = 0x00, mSrc = 0x04, mAct = 0x08, mTime = 0x10, mDown = 0x18, mMeta = 0x24, mActBtn = 0x28,
                      mBtnState = 0x2C, mPtrCount = 0x38, mPtr0 = 0x3C;
constexpr std::size_t pId = 0, pTool = 4, pAxis = 8, pRawX = 0xC8, pRawY = 0xCC, kPtrSize = 0xD0;
constexpr std::size_t kDev = 0x00, kSrc = 0x04, kAct = 0x08, kTime = 0x10, kDownT = 0x18, kMeta = 0x24, kCode = 0x30, kUni = 0x38;

constexpr int kActDown = 0, kActUp = 1, kActMove = 2, kActCancel = 3, kActHover = 7, kActBtnPress = 11, kActBtnRelease = 12;
constexpr int kSrcMouseRel = 0x20004, kSrcMouseAbs = 0x2002, kSrcTouch = 0x1002;
constexpr int kToolFinger = 1, kToolMouse = 3;
constexpr int kTextDevFallback = -1;
constexpr int kMaxPtrs = 8;
constexpr float kMaxLookPerEvent = 500.f;
constexpr int kMaxLookEvents = 12;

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
bool isTouchSrc(int s) { return (s & 0x1002) == 0x1002 && (s & 0x2000) == 0; }
bool isKeySrc(int s) { return (s & 0x101) == 0x101; }
std::int64_t toNs(double ms) { return static_cast<std::int64_t>(ms * 1e6); }
std::int64_t monoNs() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<std::int64_t>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
}

double steadyNowMs() {
  return static_cast<double>(monoNs()) / 1e6;
}

bool isModifier(int code) {
  return code == 57 || code == 58 || code == 59 || code == 60 || code == 113 || code == 114 || code == 117 || code == 118;
}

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

bool Actuator::lookPending() {
  std::lock_guard<std::mutex> g(mMx);
  return std::fabs(mLookX) >= 0.001f || std::fabs(mLookY) >= 0.001f;
}

void Actuator::typeKey(int keyCode, int meta, int unicode) {
  if (keyCode <= 0) return;
  std::lock_guard<std::mutex> g(mMx);
  if (mText.size() < 4096) mText.push_back({keyCode, meta, unicode});
}

std::size_t Actuator::pendingText() {
  std::lock_guard<std::mutex> g(mMx);
  return mText.size();
}

void Actuator::pointerMove(float x, float y) {
  std::lock_guard<std::mutex> g(mMx);
  if (mWantPtr.pointer) { mWantPtr.x = x; mWantPtr.y = y; }
  if (mPtrQ.size() < 512) mPtrQ.push_back({PtrStep::Move, x, y, 0});
}

void Actuator::pointerDown(float x, float y, int button) {
  std::lock_guard<std::mutex> g(mMx);
  if (mPtrQ.size() > 510) return;
  mWantPtr.pointer = true;
  mWantPtr.x = x;
  mWantPtr.y = y;
  mWantPtr.pointerButton = button;
  mPtrQ.push_back({PtrStep::Move, x, y, 0});
  mPtrQ.push_back({PtrStep::Down, x, y, button});
}

void Actuator::pointerUp() {
  std::lock_guard<std::mutex> g(mMx);
  mWantPtr.pointer = false;
  if (mPtrQ.size() < 512) mPtrQ.push_back({PtrStep::Up, 0, 0, 0});
}

std::size_t Actuator::pendingPointer() {
  std::lock_guard<std::mutex> g(mMx);
  return mPtrQ.size();
}

Actuator::Held Actuator::suspend() {
  Held h;
  {
    std::lock_guard<std::mutex> g(mMx);
    h = mWantPtr;
    h.keys = mWantKeys;
    h.buttons = mWantBtn;
    mWantKeys.clear();
    mWantBtn = 0;
    mLookX = mLookY = 0;
  }
  if (h.pointer) pointerUp();
  return h;
}

void Actuator::resume(const Held& h) {
  {
    std::lock_guard<std::mutex> g(mMx);
    mWantKeys = h.keys;
    mWantBtn = h.buttons;
  }
  if (h.pointer) pointerDown(h.x, h.y, h.pointerButton);
}

void Actuator::releaseAll() {
  std::lock_guard<std::mutex> g(mMx);
  mWantPtr = Held();
  mWantKeys.clear();
  mWantBtn = 0;
  mLookX = mLookY = 0;
  mText.clear();
  mPtrQ.clear();
  if (mPtrDown) mPtrQ.push_back({PtrStep::Up, 0, 0, 0});
  for (auto it = mTaps.begin(); it != mTaps.end();) {
    if (it->phase == 0) it = mTaps.erase(it); else ++it;
  }
}

bool Actuator::idleLocked() const {
  return mWantKeys.empty() && mDownKeys.empty() && mTapDownKeys.empty() && mWantBtn == 0 && mDownBtn == 0 &&
         mTapDownBtn == 0 && mTaps.empty() && mText.empty() && mPtrQ.empty() && !mPtrDown && std::fabs(mLookX) < 0.001f &&
         std::fabs(mLookY) < 0.001f;
}

std::size_t Actuator::pendingTaps() {
  std::lock_guard<std::mutex> g(mMx);
  return mTaps.size();
}

bool Actuator::busy() {
  std::lock_guard<std::mutex> g(mMx);
  return !idleLocked();
}

bool Actuator::resolveMouse() const {
  int m = mPtrOverride.load();
  if (m < 0) m = mPtrCfg.load();
  if (m == kPtrMouse) return true;
  if (m == kPtrTouch) return false;
  return mHaveMouse;
}

bool Actuator::appendMotionEx(void* buf, int dev, int src, int action, int actionButton, int buttonState, int tool,
                              const Ptr* ptrs, int count, std::int64_t timeNs, std::int64_t downNs) {
  auto* arr = reinterpret_cast<unsigned char*>(rd<std::uintptr_t>(buf, kBufMotion));
  auto cnt = rd<std::uint64_t>(buf, kBufMotionCount);
  auto cap = rd<std::uint64_t>(buf, kBufMotionCap);
  if (!plausible(arr) || cap == 0 || cap > (1u << 20) || cnt >= cap) {
    if (!mWarnedCap) { say("motion buffer full or not allocated (cap=" + std::to_string(cap) + ", cnt=" + std::to_string(cnt) + ")"); mWarnedCap = true; }
    return false;
  }
  count = std::clamp(count, 1, kMaxPtrs);
  unsigned char* ev = arr + cnt * kMotionSize;
  std::memset(ev, 0, kMotionSize);
  wr<std::int32_t>(ev, mDev, dev);
  wr<std::int32_t>(ev, mSrc, src);
  wr<std::int32_t>(ev, mAct, action);
  wr<std::int64_t>(ev, mTime, timeNs);
  wr<std::int64_t>(ev, mDown, downNs);
  wr<std::int32_t>(ev, mActBtn, actionButton);
  wr<std::int32_t>(ev, mBtnState, buttonState);
  wr<std::uint32_t>(ev, mPtrCount, static_cast<std::uint32_t>(count));
  for (int i = 0; i < count; ++i) {
    unsigned char* p = ev + mPtr0 + static_cast<std::size_t>(i) * kPtrSize;
    wr<std::int32_t>(p, pId, ptrs[i].id);
    wr<std::int32_t>(p, pTool, tool);
    wr<float>(p, pAxis + 0, ptrs[i].x);
    wr<float>(p, pAxis + 4, ptrs[i].y);
    wr<float>(p, pAxis + 8, ptrs[i].pressure);
    wr<float>(p, pAxis + 12, tool == kToolFinger ? 0.05f : 0.f);
    wr<float>(p, pRawX, ptrs[i].x);
    wr<float>(p, pRawY, ptrs[i].y);
  }
  wr<std::uint64_t>(buf, kBufMotionCount, cnt + 1);
  return true;
}

bool Actuator::appendMotion(void* buf, int src, int action, int actionButton, int buttonState, float x, float y, double nowMs) {
  const Ptr p{0, x, y, buttonState != 0 ? 1.f : 0.f};
  const bool ok = appendMotionEx(buf, mMouseDev, src, action, actionButton, buttonState, kToolMouse, &p, 1, toNs(nowMs), toNs(nowMs));
  if (ok) ++mNMouse;
  return ok;
}

bool Actuator::touchEvent(void* buf, int action, float x, float y, float pressure) {
  const Ptr p{mPtrId, x, y, pressure};
  const std::int64_t t = monoNs();
  if (action == kActDown) mTouchDownNs = t;
  const bool ok = appendMotionEx(buf, mTouchDev, kSrcTouch, action, 0, 0, kToolFinger, &p, 1, t, mTouchDownNs);
  if (ok) ++mNTouch;
  return ok;
}

int Actuator::motionRoom(void* buf) {
  auto* arr = reinterpret_cast<unsigned char*>(rd<std::uintptr_t>(buf, kBufMotion));
  auto cnt = rd<std::uint64_t>(buf, kBufMotionCount);
  auto cap = rd<std::uint64_t>(buf, kBufMotionCap);
  if (!plausible(arr) || cap == 0 || cap > (1u << 20) || cnt >= cap) return 0;
  return static_cast<int>(cap - cnt);
}

int Actuator::keyRoom(void* buf) {
  auto* arr = reinterpret_cast<unsigned char*>(rd<std::uintptr_t>(buf, kBufKey));
  auto cnt = rd<std::uint64_t>(buf, kBufKeyCount);
  auto cap = rd<std::uint64_t>(buf, kBufKeyCap);
  if (!plausible(arr) || cap == 0 || cap > (1u << 20) || cnt >= cap) return 0;
  return static_cast<int>(cap - cnt);
}

bool Actuator::appendKeyEx(void* buf, int action, int keyCode, double nowMs, int dev, int meta, int uni) {
  auto* arr = reinterpret_cast<unsigned char*>(rd<std::uintptr_t>(buf, kBufKey));
  auto cnt = rd<std::uint64_t>(buf, kBufKeyCount);
  auto cap = rd<std::uint64_t>(buf, kBufKeyCap);
  if (!plausible(arr) || cap == 0 || cap > (1u << 20) || cnt >= cap) {
    if (!mWarnedCap) { say("key buffer full or not allocated (cap=" + std::to_string(cap) + ")"); mWarnedCap = true; }
    return false;
  }
  unsigned char* ev = arr + cnt * kKeySize;
  std::memset(ev, 0, kKeySize);
  wr<std::int32_t>(ev, kDev, dev);
  wr<std::int32_t>(ev, kSrc, 0x101);
  wr<std::int32_t>(ev, kAct, action);
  wr<std::int64_t>(ev, kTime, toNs(nowMs));
  wr<std::int64_t>(ev, kDownT, toNs(nowMs));
  wr<std::int32_t>(ev, kMeta, meta);
  wr<std::int32_t>(ev, kCode, keyCode);
  wr<std::uint32_t>(ev, kUni, action == 0 ? static_cast<std::uint32_t>(uni >= 0 ? uni : unicodeFor(keyCode)) : 0u);
  wr<std::uint64_t>(buf, kBufKeyCount, cnt + 1);
  ++mNKeys;
  return true;
}

bool Actuator::appendKey(void* buf, int action, int keyCode, double nowMs) {
  return appendKeyEx(buf, action, keyCode, nowMs, mKeyDev, 0, -1);
}

void Actuator::noteRealDown(int code) {
  std::set<int> snap{code};
  for (int k : mRealKeys) if (isModifier(k)) snap.insert(k);
  const double now = steadyNowMs();
  std::lock_guard<std::mutex> g(mKeepMx);
  mLastDownKeys = snap;
  mLastDownT = now;
  if (!mLearnName.empty() && now - mLearnT < 400.0) {
    mKeep[mLearnName] = snap;
    say("learned keybind " + mLearnName + " -> key " + std::to_string(code) + (snap.size() > 1 ? " with modifiers" : ""));
    mLearnName.clear();
  }
}

void Actuator::noteKeybind(const std::string& name) {
  const double now = steadyNowMs();
  std::lock_guard<std::mutex> g(mKeepMx);
  if (now - mLastDownT < 400.0 && !mLastDownKeys.empty()) {
    const bool fresh = mKeep.find(name) == mKeep.end();
    mKeep[name] = mLastDownKeys;
    if (fresh) say("learned keybind " + name + " -> key " + std::to_string(*mLastDownKeys.begin()));
    mLearnName.clear();
    return;
  }
  mLearnName = name;
  mLearnT = now;
}

std::set<int> Actuator::keepKeys() {
  std::set<int> out;
  std::lock_guard<std::mutex> g(mKeepMx);
  for (const auto& kv : mKeep) out.insert(kv.second.begin(), kv.second.end());
  return out;
}

void Actuator::scanReal(void* buf) {
  auto* marr = reinterpret_cast<unsigned char*>(rd<std::uintptr_t>(buf, kBufMotion));
  const auto mcnt = rd<std::uint64_t>(buf, kBufMotionCount);
  if (plausible(marr) && mcnt > 0 && mcnt < (1u << 20)) {
    for (std::uint64_t i = 0; i < mcnt; ++i) {
      const unsigned char* ev = marr + i * kMotionSize;
      const int src = rd<std::int32_t>(ev, mSrc);
      if (isMouseSrc(src)) {
        mHaveMouse = true;
        mMouseDev = rd<std::int32_t>(ev, mDev);
        mMouseSrc = src;
        mRealButtons = rd<std::int32_t>(ev, mBtnState);
        if ((src & 0x2002) == 0x2002 && rd<std::uint32_t>(ev, mPtrCount) > 0) {
          mX = rd<float>(ev + mPtr0, pAxis + 0);
          mY = rd<float>(ev + mPtr0, pAxis + 4);
        }
      } else if (isTouchSrc(src)) {
        mTouchDev = rd<std::int32_t>(ev, mDev);
        const int act = rd<std::int32_t>(ev, mAct);
        const int masked = act & 0xFF, index = (act >> 8) & 0xFF;
        if (masked == kActUp || masked == kActCancel) {
          mRealTouch.clear();
        } else {
          const int pc = static_cast<int>(std::min<std::uint32_t>(rd<std::uint32_t>(ev, mPtrCount), kMaxPtrs));
          std::map<int, std::pair<float, float>> now;
          for (int k = 0; k < pc; ++k) {
            if (masked == 6 && k == index) continue;
            const unsigned char* p = ev + mPtr0 + static_cast<std::size_t>(k) * kPtrSize;
            now[rd<std::int32_t>(p, pId)] = {rd<float>(p, pAxis + 0), rd<float>(p, pAxis + 4)};
          }
          mRealTouch = std::move(now);
        }
      }
    }
  }
  auto* karr = reinterpret_cast<unsigned char*>(rd<std::uintptr_t>(buf, kBufKey));
  const auto kcnt = rd<std::uint64_t>(buf, kBufKeyCount);
  if (plausible(karr) && kcnt > 0 && kcnt < (1u << 20)) {
    for (std::uint64_t i = 0; i < kcnt; ++i) {
      const unsigned char* ev = karr + i * kKeySize;
      if (!isKeySrc(rd<std::int32_t>(ev, kSrc))) continue;
      mKeyDev = rd<std::int32_t>(ev, kDev);
      mHaveKeyDev = true;
      const int code = rd<std::int32_t>(ev, kCode), action = rd<std::int32_t>(ev, kAct);
      if (action == 0) { if (mRealKeys.insert(code).second) noteRealDown(code); }
      else if (action == 1) mRealKeys.erase(code);
    }
  }
}

void Actuator::dropReal(void* buf) {
  const auto mcnt = rd<std::uint64_t>(buf, kBufMotionCount);
  if (mcnt > 0 && mcnt < (1u << 20)) {
    if (mClearMotion) mClearMotion(buf); else wr<std::uint64_t>(buf, kBufMotionCount, 0);
    mDropped += mcnt;
  }
  const auto kcnt = rd<std::uint64_t>(buf, kBufKeyCount);
  if (kcnt > 0 && kcnt < (1u << 20)) {
    const std::set<int> keep = keepKeys();
    auto* karr = reinterpret_cast<unsigned char*>(rd<std::uintptr_t>(buf, kBufKey));
    if (keep.empty() || !plausible(karr)) {
      if (mClearKey) mClearKey(buf); else wr<std::uint64_t>(buf, kBufKeyCount, 0);
      mDropped += kcnt;
    } else {
      std::uint64_t w = 0;
      for (std::uint64_t i = 0; i < kcnt; ++i) {
        unsigned char* ev = karr + i * kKeySize;
        if (keep.count(rd<std::int32_t>(ev, kCode))) {
          if (w != i) std::memmove(karr + w * kKeySize, ev, kKeySize);
          ++w;
        }
      }
      wr<std::uint64_t>(buf, kBufKeyCount, w);
      mDropped += kcnt - w;
    }
  }
  if (!mLoggedDrop && (mcnt > 0 || kcnt > 0)) {
    mLoggedDrop = true;
    say("input block: dropped the first real events (motion=" + std::to_string(mcnt) + ", key=" + std::to_string(kcnt) + ")");
  }
}

int Actuator::drainRelease(void* buf, double nowMs) {
  int n = 0;
  while (!mPendKeys.empty()) {
    if (!appendKey(buf, 1, mPendKeys.back(), nowMs)) break;
    mPendKeys.pop_back();
    ++n;
  }
  if (mPendBtn) {
    const bool absolute = (mMouseSrc & 0x2002) == 0x2002 && (mMouseSrc & 0x20004) != 0x20004;
    const float bx = absolute ? mX : 0.f, by = absolute ? mY : 0.f;
    for (int bit : {kBtnLeft, kBtnRight, kBtnMiddle}) {
      if (!(mPendBtn & bit)) continue;
      const int state = mPendBtn & ~bit;
      if (!appendMotion(buf, mMouseSrc, kActBtnRelease, bit, state, bx, by, nowMs)) break;
      mPendBtn = state;
      ++n;
    }
  }
  if (mPendCancel) {
    Ptr p[kMaxPtrs];
    int c = 0;
    for (const auto& kv : mRealTouch) {
      if (c >= kMaxPtrs) break;
      p[c++] = {kv.first, kv.second.first, kv.second.second, 1.f};
    }
    if (c == 0) {
      mPendCancel = false;
    } else {
      const std::int64_t t = monoNs();
      if (appendMotionEx(buf, mTouchDev, kSrcTouch, kActCancel, 0, 0, kToolFinger, p, c, t, t)) {
        mPendCancel = false;
        ++mNTouch;
        ++n;
      }
    }
  }
  return n;
}

bool Actuator::emitPointerStep(void* buf, const PtrStep& s, double nowMs, bool& produced) {
  produced = false;
  const int held = mRealButtons | mDownBtn | mTapDownBtn;
  switch (s.kind) {
    case PtrStep::Move: {
      mPtrX = s.x;
      mPtrY = s.y;
      if (mPtrDown) {
        if (mPtrActiveMouse) {
          if (!appendMotion(buf, kSrcMouseAbs, kActMove, 0, held | mPtrBtn, s.x, s.y, nowMs)) return false;
        } else if (!touchEvent(buf, kActMove, s.x, s.y, 1.f)) {
          return false;
        }
        produced = true;
      } else if (resolveMouse()) {
        if (!appendMotion(buf, kSrcMouseAbs, kActHover, 0, held, s.x, s.y, nowMs)) return false;
        produced = true;
      }
      return true;
    }
    case PtrStep::Down: {
      const bool mouse = resolveMouse();
      mPtrX = s.x;
      mPtrY = s.y;
      if (mouse) {
        if (!appendMotion(buf, kSrcMouseAbs, kActBtnPress, s.button, held | s.button, s.x, s.y, nowMs)) return false;
      } else {
        mPtrId = mRealTouch.empty() ? 0 : 7;
        if (!touchEvent(buf, kActDown, s.x, s.y, 1.f)) return false;
      }
      mPtrActiveMouse = mouse;
      mPtrBtn = s.button;
      mPtrDown = true;
      produced = true;
      if (!mLoggedPtr) {
        mLoggedPtr = true;
        say(std::string("first pointer press: ") + (mouse ? "mouse" : "touch") + " at " + std::to_string(static_cast<int>(s.x)) + "," +
            std::to_string(static_cast<int>(s.y)) + " dev=" + std::to_string(mouse ? mMouseDev : mTouchDev) +
            " realMouse=" + (mHaveMouse ? "1" : "0"));
      }
      return true;
    }
    case PtrStep::Up: {
      if (!mPtrDown) return true;
      if (mPtrActiveMouse) {
        if (!appendMotion(buf, kSrcMouseAbs, kActBtnRelease, mPtrBtn, held & ~mPtrBtn, mPtrX, mPtrY, nowMs)) return false;
      } else if (!touchEvent(buf, kActUp, mPtrX, mPtrY, 0.f)) {
        return false;
      }
      mPtrDown = false;
      produced = true;
      return true;
    }
  }
  return true;
}

int Actuator::inject(void* buf, double nowMs) {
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
    const int src = (mMouseSrc & 0x20004) == 0x20004 ? mMouseSrc : kSrcMouseRel;
    const int avail = motionRoom(buf);
    const int room = avail <= 0 ? 0 : std::min(kMaxLookEvents, std::max(1, avail - 2));
    for (int n = 0; n < room && (std::fabs(mLookX) >= 0.001f || std::fabs(mLookY) >= 0.001f); ++n) {
      const float dx = std::clamp(mLookX, -kMaxLookPerEvent, kMaxLookPerEvent);
      const float dy = std::clamp(mLookY, -kMaxLookPerEvent, kMaxLookPerEvent);
      if (!appendMotion(buf, src, kActMove, 0, mRealButtons | mDownBtn | mTapDownBtn, dx, dy, nowMs + n * 0.05)) break;
      mLookX -= dx;
      mLookY -= dy;
      ++emitted;
    }
  }

  if (!mText.empty() && keyRoom(buf) >= 2) {
    const TextKey tk = mText.front();
    const int dev = mHaveKeyDev ? mKeyDev : kTextDevFallback;
    if (appendKeyEx(buf, 0, tk.code, nowMs, dev, tk.meta, tk.uni)) {
      appendKeyEx(buf, 1, tk.code, nowMs + 1.0, dev, tk.meta, 0);
      mText.pop_front();
      emitted += 2;
      if (!mLoggedText) {
        mLoggedText = true;
        say("first typed key: code=" + std::to_string(tk.code) + " meta=" + std::to_string(tk.meta) + " dev=" + std::to_string(dev) +
            " realKeyboard=" + (mHaveKeyDev ? "1" : "0"));
      }
    }
  }

  for (int guard = 0; guard < 4 && !mPtrQ.empty(); ++guard) {
    bool produced = false;
    if (!emitPointerStep(buf, mPtrQ.front(), nowMs, produced)) break;
    mPtrQ.pop_front();
    if (produced) { ++emitted; break; }
  }
  return emitted;
}

void Actuator::onSwap(void* app, double nowMs) {
  ++mFrames;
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
    scanReal(buf);
    const bool block = mBlock.load();
    std::lock_guard<std::mutex> g(mMx);
    if (block) dropReal(buf);
    if (block != mBlocked) {
      mBlocked = block;
      if (block) {
        const std::set<int> keep = keepKeys();
        mPendKeys.clear();
        for (int k : mRealKeys) if (!keep.count(k)) mPendKeys.push_back(k);
        mPendBtn = mRealButtons;
        mPendCancel = !mRealTouch.empty();
        say("input block ON: game ignores real keyboard, mouse and touch (held keys=" + std::to_string(mPendKeys.size()) + ")");
      } else {
        mPendKeys.clear();
        mPendBtn = 0;
        mPendCancel = false;
        say("input block OFF");
      }
    }
    int emitted = 0;
    if (block) emitted += drainRelease(buf, nowMs);
    if (!idleLocked()) emitted += inject(buf, nowMs);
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
