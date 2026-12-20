#pragma once
#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <set>
#include <string>

namespace cm {

constexpr int kBtnLeft = 1, kBtnRight = 2, kBtnMiddle = 4;

class Actuator {
public:
  using LogFn = std::function<void(const std::string&)>;
  void setLog(LogFn f) { mLog = std::move(f); }

  void setKey(int keyCode, bool down);
  void tapKey(int keyCode);
  void setButton(int bit, bool down);
  void tapButton(int bit);
  void look(float dx, float dy);
  void releaseAll();
  bool busy();
  std::size_t pendingTaps();

  void onSwap(void* app, double nowMs);

  std::uint64_t frames() const { return mFrames.load(); }
  std::uint64_t injectedKeys() const { return mNKeys.load(); }
  std::uint64_t injectedMouse() const { return mNMouse.load(); }
  bool layoutFailed() const { return mLayoutFailed.load(); }

private:
  struct Tap { bool button; int code; int phase; };

  void say(const std::string& s) { if (mLog) mLog(s); }
  bool appendMotion(void* buf, int src, int action, int actionButton, int buttonState, float x, float y, double nowMs);
  bool appendKey(void* buf, int action, int keyCode, double nowMs);
  bool idleLocked() const;

  LogFn mLog;
  std::mutex mMx;
  std::set<int> mWantKeys, mDownKeys, mTapDownKeys;
  std::deque<Tap> mTaps;
  int mWantBtn = 0, mDownBtn = 0, mTapDownBtn = 0;
  float mLookX = 0, mLookY = 0;

  bool mHaveMouse = false;
  std::int32_t mMouseDev = 0, mMouseSrc = 0x2002, mKeyDev = 0;
  float mX = 0, mY = 0;
  std::int32_t mRealButtons = 0;
  bool mWarnedCap = false, mLoggedFirst = false;
  std::atomic<bool> mLayoutFailed{false};
  std::atomic<std::uint64_t> mFrames{0}, mNKeys{0}, mNMouse{0};
};

}  // namespace cm
