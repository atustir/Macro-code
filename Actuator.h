#pragma once
#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace cm {

constexpr int kBtnLeft = 1, kBtnRight = 2, kBtnMiddle = 4;
enum PointerMode { kPtrAuto = 0, kPtrTouch = 1, kPtrMouse = 2 };

class Actuator {
public:
  using LogFn = std::function<void(const std::string&)>;
  using ClearFn = void (*)(void*);
  void setLog(LogFn f) { mLog = std::move(f); }
  void setClearFns(ClearFn motion, ClearFn key) { mClearMotion = motion; mClearKey = key; }

  void setKey(int keyCode, bool down);
  void tapKey(int keyCode);
  void setButton(int bit, bool down);
  void tapButton(int bit);
  void look(float dx, float dy);
  bool lookPending();
  struct Held { std::set<int> keys; int buttons = 0; bool pointer = false; float x = 0, y = 0; int pointerButton = 0; };
  Held suspend();
  void resume(const Held& h);
  void releaseAll();
  bool busy();
  std::size_t pendingTaps();

  void typeKey(int keyCode, int meta, int unicode);
  std::size_t pendingText();

  void pointerMove(float x, float y);
  void pointerDown(float x, float y, int button);
  void pointerUp();
  std::size_t pendingPointer();
  void setPointerConfig(int mode) { mPtrCfg = mode; }
  void setPointerOverride(int mode) { mPtrOverride = mode; }

  void noteKeybind(const std::string& name);
  void setBlock(bool on) { mBlock = on; }
  bool blocked() const { return mBlock.load(); }
  void setScreen(int w, int h) { mScreenW = w; mScreenH = h; }
  bool screen(int& w, int& h) const { w = mScreenW.load(); h = mScreenH.load(); return w > 0 && h > 0; }

  void onSwap(void* app, double nowMs);

  std::uint64_t frames() const { return mFrames.load(); }
  std::uint64_t injectedKeys() const { return mNKeys.load(); }
  std::uint64_t injectedMouse() const { return mNMouse.load(); }
  std::uint64_t injectedTouch() const { return mNTouch.load(); }
  std::uint64_t droppedReal() const { return mDropped.load(); }
  bool layoutFailed() const { return mLayoutFailed.load(); }

private:
  struct Tap { bool button; int code; int phase; };
  struct TextKey { int code; int meta; int uni; };
  struct PtrStep { enum Kind { Move, Down, Up } kind; float x, y; int button; };
  struct Ptr { int id; float x, y, pressure; };

  void say(const std::string& s) { if (mLog) mLog(s); }
  bool appendMotion(void* buf, int src, int action, int actionButton, int buttonState, float x, float y, double nowMs);
  bool appendMotionEx(void* buf, int dev, int src, int action, int actionButton, int buttonState, int tool, const Ptr* ptrs,
                      int count, std::int64_t timeNs, std::int64_t downNs);
  bool appendKey(void* buf, int action, int keyCode, double nowMs);
  bool appendKeyEx(void* buf, int action, int keyCode, double nowMs, int dev, int meta, int uni);
  int keyRoom(void* buf);
  int motionRoom(void* buf);
  bool idleLocked() const;
  void scanReal(void* buf);
  void noteRealDown(int code);
  std::set<int> keepKeys();
  void dropReal(void* buf);
  int drainRelease(void* buf, double nowMs);
  int inject(void* buf, double nowMs);
  bool resolveMouse() const;
  bool emitPointerStep(void* buf, const PtrStep& s, double nowMs, bool& produced);
  bool touchEvent(void* buf, int action, float x, float y, float pressure);

  LogFn mLog;
  ClearFn mClearMotion = nullptr, mClearKey = nullptr;
  std::mutex mMx;
  std::set<int> mWantKeys, mDownKeys, mTapDownKeys;
  std::deque<Tap> mTaps;
  std::deque<TextKey> mText;
  std::deque<PtrStep> mPtrQ;
  int mWantBtn = 0, mDownBtn = 0, mTapDownBtn = 0;
  float mLookX = 0, mLookY = 0;

  Held mWantPtr;
  bool mPtrDown = false, mPtrActiveMouse = false;
  int mPtrBtn = 0, mPtrId = 0;
  float mPtrX = 0, mPtrY = 0;
  std::int64_t mTouchDownNs = 0;
  std::atomic<int> mPtrCfg{kPtrAuto}, mPtrOverride{-1};

  bool mHaveMouse = false, mHaveKeyDev = false;
  std::int32_t mMouseDev = 0, mMouseSrc = 0x2002, mKeyDev = 0, mTouchDev = 0;
  float mX = 0, mY = 0;
  std::int32_t mRealButtons = 0;
  std::set<int> mRealKeys;
  std::map<int, std::pair<float, float>> mRealTouch;

  std::mutex mKeepMx;
  std::map<std::string, std::set<int>> mKeep;
  std::set<int> mLastDownKeys;
  double mLastDownT = -1e9;
  std::string mLearnName;
  double mLearnT = -1e9;

  std::atomic<bool> mBlock{false};
  bool mBlocked = false, mPendCancel = false;
  std::vector<int> mPendKeys;
  int mPendBtn = 0;

  std::atomic<int> mScreenW{0}, mScreenH{0};
  bool mWarnedCap = false, mLoggedFirst = false, mLoggedDrop = false, mLoggedText = false, mLoggedPtr = false;
  std::atomic<bool> mLayoutFailed{false};
  std::atomic<std::uint64_t> mFrames{0}, mNKeys{0}, mNMouse{0}, mNTouch{0}, mDropped{0};
};

}  // namespace cm
