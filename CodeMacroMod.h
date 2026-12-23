#pragma once
#include <atomic>
#include <chrono>
#include <mutex>
#include <string>

#include <pl/Config.hpp>
#include <pl/Mod.hpp>

#include "Actuator.h"
#include "Config.h"
#include "ScriptEngine.h"

namespace cm {

class CodeMacroMod {
public:
  static CodeMacroMod& instance();
  CodeMacroMod();

  [[nodiscard]] ll::mod::NativeMod& getSelf() const { return mSelf; }
  bool load();
  bool enable();
  bool disable();
  bool unload();

  Actuator& actuator() { return mActuator; }
  void log(const std::string& line);
  void onSwapTick();
  void onConfigChanged(const std::string& key, const std::string& value);
  void onKeybind(const std::string& key, bool down);
  std::string chatKey();
  void setGrid(bool on);

private:
  bool installInputHook();
  void startJava();
  void runSaved();
  void stopMacro();
  void markDirty();
  void flushConfig(bool force);
  void pushGridStyle(const ModConfig& c);

  ll::mod::NativeMod& mSelf;
  pl::config::ConfigFile<ModConfig> mCfgFile{ModConfig{}, {}, {}};
  std::mutex mCfgMx;
  Actuator mActuator;
  ScriptEngine mEngine;

  std::atomic<bool> mDirty{false}, mGridOn{false}, mEnabled{false}, mHookTried{false}, mHooked{false}, mJavaTried{false}, mCamTried{false};
  std::atomic<long long> mLastSaveMs{0};
  std::atomic<int> mWidth{80}, mHeight{90};
  std::string mDiagFile;
};

}  // namespace cm
