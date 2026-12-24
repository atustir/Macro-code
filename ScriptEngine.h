#pragma once
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

#include "Actuator.h"
#include "CameraTap.h"

struct lua_State;

namespace cm {

class ScriptEngine {
public:
  struct Hooks {
    std::function<void(const std::string& label, bool active)> status;
    std::function<void(const std::string& message)> toast;
    std::function<void(float x, float y)> mark;
    std::function<std::string()> chatKey;
    std::function<bool(const std::string* text)> softInput;
  };

  ScriptEngine(Actuator& actuator, std::function<CameraView()> camera, Actuator::LogFn log);
  ~ScriptEngine();

  void setHooks(Hooks h);
  bool start(const std::string& name, const std::string& code);
  void stop();
  void pause(bool on);
  bool pauseRequested() const { return mPauseReq.load(); }
  void pausePoint();
  double activeMs();
  bool running() const { return mRunning.load(); }
  bool waitFinished(int timeoutMs);

  bool sleepMs(double ms);
  bool stopRequested() const { return mStopReq.load(); }
  Actuator& actuator() { return mAct; }
  CameraView camera() const { return mCamera ? mCamera() : CameraView{}; }
  void log(const std::string& s) { if (mLog) mLog(s); }
  bool turnTo(double yaw, double pitch, double tolDeg, double timeoutMs, double delayMs, std::string& why);
  double turnDelay() const { return mTurnDelay.load(); }
  void setTurnDelay(double ms) { mTurnDelay = ms; }
  void* allocate(void* ptr, size_t osize, size_t nsize);

private:
  void joinLocked();
  void run(std::string name, std::string code);

  Actuator& mAct;
  std::function<CameraView()> mCamera;
  Actuator::LogFn mLog;
  Hooks mHooks;
  std::mutex mMx;
  std::thread mThread;
  std::atomic<bool> mStopReq{false}, mRunning{false};
  std::mutex mSleepMx;
  std::atomic<bool> mPauseReq{false};
  std::atomic<unsigned> mPauseCount{0};
  std::mutex mTimeMx, mStatusMx;
  double mPausedMs = 0, mPauseStartMs = -1;
  bool mEnded = true;
  void setPaused(bool on);
  std::condition_variable mSleepCv;
  std::mutex mDoneMx;
  std::condition_variable mDoneCv;
  double mKx = 0, mKy = 0;
  std::atomic<double> mTurnDelay{0.0};
  bool calibrate(bool yawAxis, std::string& why);
  bool freshCamera(CameraView& out, double maxAgeMs, double waitMs);
  std::atomic<size_t> mMem{0};
  std::atomic<int> mPrints{0};
  std::thread::id mScriptThread;
  friend struct ScriptApi;
};

}  // namespace cm
