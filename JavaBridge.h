#pragma once
#include <jni.h>

#include <functional>
#include <string>

namespace cm {

struct JavaCallbacks {
  std::function<void(const std::string& name, const std::string& code)> run;
  std::function<void()> stop;
  std::function<void(const std::string& line)> log;
};

class JavaBridge {
public:
  static JavaBridge& get();
  bool init(JavaVM* vm, const std::string& modDir, const std::string& dataDir, const std::string& diagPath,
            int widthPct, int heightPct, JavaCallbacks cbs);
  bool ready() const;
  void toggle();
  void hide();
  void setSize(int widthPct, int heightPct);
  void setStatus(const std::string& label, bool active);
  void toast(const std::string& message);
  void shutdown();
};

}  // namespace cm
