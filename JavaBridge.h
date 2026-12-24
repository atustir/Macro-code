#pragma once
#include <jni.h>

#include <functional>
#include <string>

namespace cm {

struct JavaCallbacks {
 std::function<void(const std::string& name, const std::string& code)> run;
 std::function<void()> stop;
 std::function<void(bool)> pause;
 std::function<void(const std::string& line)> log;
 std::function<void(bool on)> inputBlock;
 std::function<void(int w, int h)> screenSize;
 std::function<void(bool on)> gridState;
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
 void setGrid(bool on);
 void setGridStyle(int argb, int spacing, int alphaPct);
 void setLogo(bool on, const std::string& iconPath);
 void mark(float x, float y);
 // text == nullptr presses the textbox action (send). False means no soft-keyboard textbox took it.
 bool softInput(const std::string* text);
 void shutdown();
};

}
