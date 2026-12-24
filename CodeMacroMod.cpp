#include "CodeMacroMod.h"

#include <dlfcn.h>
#include <link.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <vector>

#include <pl/ModMenu.hpp>
#include <pl/memory/Hook.hpp>

#include "BlockActions.h"
#include "CameraTap.h"
#include "JavaBridge.h"
#include "Names.h"

namespace cm {
namespace {

constexpr const char* kModuleId = "code_macro.main";

constexpr std::uint32_t kSwapPrint[34] = {
 0xa9bd7bfd, 0xf9000bf5, 0xa9024ff4, 0x910003fd, 0x91032013, 0xaa0003f4, 0xaa1303e0, 0x95949e67, 0xb980c288,
 0x52800609, 0x9b095109, 0xf940352a, 0xb50000aa, 0x5280060a, 0x9b0a510a, 0xf940414a, 0xb400020a, 0x91018135,
 0x11000509, 0x1100090a, 0x7100013f, 0x1a88b548, 0x121f7908, 0x4b080128, 0xb900c288, 0xaa1303e0, 0x95949e55,
 0xaa1503e0, 0xa9424ff4, 0xf9400bf5, 0xa8c37bfd, 0xd65f03c0, 0xaa1f03f5, 0x17fffff8};
constexpr std::uint32_t kClearMotionMovz = 0x5280dc14;
constexpr std::uint32_t kClearKeyStr = 0xf900101f, kRet = 0xd65f03c0;

using SwapFn = void* (*)(void*);
void* gOrigSwap = nullptr;
std::atomic<int> gDiagLines{0};

double nowMs() {
 using namespace std::chrono;
 static const auto t0 = steady_clock::now();
 return duration<double, std::milli>(steady_clock::now() - t0).count() + 1000.0;
}

template <class T>
std::string asText(const T& v) {
 if constexpr (std::is_convertible_v<const T&, std::string_view>) return std::string(std::string_view(v));
 else return std::to_string(v);
}

bool hexVal(const std::string& t, std::uint32_t& out) {
 if (t.empty() || t.size() > 8) return false;
 out = 0;
 for (char ch : t) {
 const int d = std::isxdigit(static_cast<unsigned char>(ch)) ? (std::isdigit(static_cast<unsigned char>(ch)) ? ch - '0' : (std::tolower(ch) - 'a' + 10)) : -1;
 if (d < 0) return false;
 out = (out << 4) | static_cast<std::uint32_t>(d);
 }
 return true;
}

bool parseColor(const std::string& raw, std::uint32_t& argb) {
 std::string t = trimCopy(raw);
 if (t.empty()) return false;
 if (t[0] == '#') t.erase(0, 1);
 else if (t.size() > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'X')) t.erase(0, 2);
 const bool hasSep = t.find(',') != std::string::npos || t.find(' ') != std::string::npos;
 if (hasSep) {
 std::vector<double> v;
 std::string cur;
 for (char ch : t + ",") {
 if (ch == ',' || ch == ' ') {
 if (!cur.empty()) { try { v.push_back(std::stod(cur)); } catch (...) { return false; } cur.clear(); }
 } else cur.push_back(ch);
 }
 if (v.size() < 3) return false;
 bool unit = true;
 for (double d : v) if (d > 1.0) unit = false;
 auto ch = [&](double d) { return static_cast<std::uint32_t>(std::clamp((unit ? d * 255.0 : d) + 0.5, 0.0, 255.0)); };
 argb = 0xFF000000u | (ch(v[0]) << 16) | (ch(v[1]) << 8) | ch(v[2]);
 return true;
 }
 bool allHex = !t.empty();
 bool allDec = !t.empty();
 for (std::size_t i = 0; i < t.size(); ++i) {
 const unsigned char ch = static_cast<unsigned char>(t[i]);
 if (!std::isxdigit(ch)) allHex = false;
 if (!std::isdigit(ch) && !(ch == '-' && i == 0)) allDec = false;
 }
 std::uint32_t v = 0;
 if (allHex && (t.size() == 6 || t.size() == 8) && hexVal(t, v)) {
 if (t.size() == 6) { argb = 0xFF000000u | v; return true; }
 const std::uint32_t a0 = v >> 24, a1 = v & 0xFF;
 if (a0 == 0xFF || a1 != 0xFF) argb = v;
 else argb = (a1 << 24) | (v >> 8);
 return true;
 }
 if (allDec) {
 try {
 const long long n = std::stoll(t);
 argb = static_cast<std::uint32_t>(n & 0xFFFFFFFFLL);
 if ((argb >> 24) == 0) argb |= 0xFF000000u;
 return true;
 } catch (...) { return false; }
 }
 return false;
}

bool parseBool(const std::string& raw, bool& out) {
 std::string t;
 for (char ch : trimCopy(raw)) t.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
 if (t == "true" || t == "1" || t == "on" || t == "yes") { out = true; return true; }
 if (t == "false" || t == "0" || t == "off" || t == "no") { out = false; return true; }
 return false;
}

struct ModuleInfoLite { bool found = false; std::string path; std::string buildId; };

int phdrCb(dl_phdr_info* info, std::size_t, void* user) {
 auto* out = static_cast<ModuleInfoLite*>(user);
 if (!info->dlpi_name || !std::strstr(info->dlpi_name, "libminecraftpe.so")) return 0;
 out->found = true;
 out->path = info->dlpi_name;
 const auto base = static_cast<std::uintptr_t>(info->dlpi_addr);
 for (int i = 0; i < info->dlpi_phnum; ++i) {
 const auto& ph = info->dlpi_phdr[i];
 if (ph.p_type != PT_NOTE) continue;
 const auto* p = reinterpret_cast<const unsigned char*>(base + ph.p_vaddr);
 const auto* end = p + ph.p_memsz;
 while (p + 12 <= end) {
 std::uint32_t ns = 0, ds = 0, ty = 0;
 std::memcpy(&ns, p, 4); std::memcpy(&ds, p + 4, 4); std::memcpy(&ty, p + 8, 4);
 const unsigned char* name = p + 12;
 const unsigned char* desc = name + ((ns + 3u) & ~3u);
 const unsigned char* next = desc + ((ds + 3u) & ~3u);
 if (next > end) break;
 if (ty == 3 && ns == 4 && std::memcmp(name, "GNU", 4) == 0) {
 static const char* d = "0123456789abcdef";
 for (std::uint32_t k = 0; k < ds; ++k) { out->buildId.push_back(d[desc[k] >> 4]); out->buildId.push_back(d[desc[k] & 15]); }
 return 1;
 }
 p = next;
 }
 }
 return 1;
}

bool verifyLayout(const void* swapFn, const void* clearFn, const void* clearKeyFn, std::string& why) {
 const auto* w = static_cast<const std::uint32_t*>(swapFn);
 for (int i = 0; i < 34; ++i) {
 const bool isBl = (kSwapPrint[i] & 0xFC000000u) == 0x94000000u;
 const std::uint32_t a = isBl ? (w[i] & 0xFC000000u) : w[i];
 const std::uint32_t b = isBl ? (kSwapPrint[i] & 0xFC000000u) : kSwapPrint[i];
 if (a != b) { why = "android_app_swap_input_buffers differs from the verified build at instruction " + std::to_string(i); return false; }
 }
 if (clearFn) {
 const auto* c = static_cast<const std::uint32_t*>(clearFn);
 if (c[6] != kClearMotionMovz) { why = "android_app_clear_motion_events: event size constant differs"; return false; }
 }
 if (clearKeyFn) {
 const auto* c = static_cast<const std::uint32_t*>(clearKeyFn);
 if (c[0] != kClearKeyStr || c[1] != kRet) { why = "android_app_clear_key_events differs from the verified build"; return false; }
 }
 return true;
}

void* detourSwap(void* app) {
 try {
 auto& m = CodeMacroMod::instance();
 m.actuator().onSwap(app, nowMs());
 m.onSwapTick();
 } catch (...) {}
 auto orig = reinterpret_cast<SwapFn>(gOrigSwap);
 return orig ? orig(app) : nullptr;
}

template <class F>
int callHook(F&& f) {
 if constexpr (std::is_void_v<std::invoke_result_t<F>>) { f(); return 0; }
 else return static_cast<int>(f());
}

JavaVM* findJavaVm() {
 using Fn = jint (*)(JavaVM**, jsize, jsize*);
 void* sym = dlsym(RTLD_DEFAULT, "JNI_GetCreatedJavaVMs");
 for (const char* lib : {"libnativehelper.so", "libart.so"}) {
 if (sym) break;
 if (void* h = dlopen(lib, RTLD_NOW | RTLD_NOLOAD)) sym = dlsym(h, "JNI_GetCreatedJavaVMs");
 }
 if (!sym) return nullptr;
 JavaVM* vm = nullptr;
 jsize n = 0;
 if (reinterpret_cast<Fn>(sym)(&vm, 1, &n) != JNI_OK || n < 1) return nullptr;
 return vm;
}

long long steadyMs() {
 using namespace std::chrono;
 return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

} // namespace

CodeMacroMod& CodeMacroMod::instance() {
 static CodeMacroMod inst;
 return inst;
}

CodeMacroMod::CodeMacroMod()
 : mSelf(*ll::mod::NativeMod::current()),
 mEngine(mActuator, [] { return CameraTap::get().snapshot(); }, [](const std::string& s) { CodeMacroMod::instance().log(s); }) {}

void CodeMacroMod::log(const std::string& raw) {
 if (gDiagLines.fetch_add(1) > 600) return;
 const std::string line = "[+" + std::to_string(static_cast<long long>(nowMs())) + "ms] " + raw;
 std::error_code ec;
 std::filesystem::create_directories(getSelf().getDataDir(), ec);
 std::ofstream f(getSelf().getDataDir() / "diagnostic.txt", std::ios::app);
 if (f) f << line << '\n';
}

void CodeMacroMod::markDirty() {
 mDirty = true;
}

void CodeMacroMod::flushConfig(bool force) {
 if (!mDirty.load() && !force) return;
 const long long now = steadyMs();
 if (!force && now - mLastSaveMs.load() < 700) return;
 mLastSaveMs = now;
 mDirty = false;
 std::lock_guard<std::mutex> lk(mCfgMx);
 try { mCfgFile.save(); } catch (...) { log("config save threw"); }
}

void CodeMacroMod::onSwapTick() {
 BlockActions::get().onFrame();
 if (mDirty.load()) flushConfig(false);
}

bool CodeMacroMod::installInputHook() {
 if (mHookTried.exchange(true)) return mHooked.load();
 ModuleInfoLite mod;
 dl_iterate_phdr(&phdrCb, &mod);
 if (!mod.found) { log("libminecraftpe.so not loaded - macros cannot send input."); return false; }
 log("libminecraftpe build-id " + (mod.buildId.empty() ? std::string("<none>") : mod.buildId));
 void* h = dlopen("libminecraftpe.so", RTLD_NOW | RTLD_NOLOAD);
 if (!h) h = dlopen(mod.path.c_str(), RTLD_NOW | RTLD_NOLOAD);
 if (!h) { log(std::string("dlopen(NOLOAD) failed: ") + (dlerror() ? dlerror() : "?")); return false; }
 void* swapFn = dlsym(h, "android_app_swap_input_buffers");
 void* clearFn = dlsym(h, "android_app_clear_motion_events");
 void* clearKeyFn = dlsym(h, "android_app_clear_key_events");
 if (!swapFn) { log("android_app_swap_input_buffers not found in libminecraftpe.so"); return false; }
 std::string why;
 if (!verifyLayout(swapFn, clearFn, clearKeyFn, why)) {
 log("Layout check failed, NOT hooking: " + why);
 return false;
 }
 mActuator.setClearFns(reinterpret_cast<Actuator::ClearFn>(clearFn), reinterpret_cast<Actuator::ClearFn>(clearKeyFn));
 log(std::string("input block functions: motion=") + (clearFn ? "yes" : "no") + " key=" + (clearKeyFn ? "yes" : "no"));
 const int rc = callHook([&] { return pl::memory::hook(swapFn, reinterpret_cast<void*>(&detourSwap), &gOrigSwap, pl::memory::HookPriority::Normal); });
 if (rc != 0 || !gOrigSwap) { log("pl::memory::hook failed, status " + std::to_string(rc)); return false; }
 mHooked = true;
 log("hooked android_app_swap_input_buffers");
 return true;
}

void CodeMacroMod::startJava() {
 if (mJavaTried.exchange(true)) return;
 JavaCallbacks cbs;
 cbs.run = [this](const std::string& name, const std::string& code) {
 auto& jb = JavaBridge::get();
 if (!mEnabled.load()) { jb.toast("Code Macro is turned off in the mod menu"); jb.setStatus("Idle", false); return; }
 if (!mHooked.load()) { jb.toast("Input hook is not active - see diagnostic.txt in the mod folder"); jb.setStatus("Idle", false); return; }
 if (!mEngine.start(name, code)) { jb.toast("Could not start the macro, the previous one is still stopping"); jb.setStatus("Idle", false); }
 };
 cbs.stop = [this] { mEngine.stop(); };
  cbs.pause = [this](bool on) { mEngine.pause(on); };
 cbs.log = [this](const std::string& s) { log(s); };
 cbs.inputBlock = [this](bool on) { mActuator.setBlock(on); };
 cbs.screenSize = [this](int w, int h) { mActuator.setScreen(w, h); };
 cbs.gridState = [this](bool on) { mGridOn = on; log(std::string("grid closed from the overlay: ") + (on ? "on" : "off")); };
 auto& self = getSelf();
 mDiagFile = (self.getDataDir() / "diagnostic.txt").string();
 std::filesystem::path dexDir = self.getModDir();
 std::error_code ec;
 if (!std::filesystem::exists(dexDir / "classes.dex", ec)) {
 const auto lib = self.getLibraryPath().parent_path();
 if (std::filesystem::exists(lib / "classes.dex", ec)) dexDir = lib;
 }
 JavaVM* vm = self.getJavaVM();
 if (!vm) {
 vm = findJavaVm();
 log(vm ? "JavaVM taken from JNI_GetCreatedJavaVMs" : "no JavaVM available from the loader or the runtime");
 }
 const bool ok = JavaBridge::get().init(vm, dexDir.string(), self.getDataDir().string(), mDiagFile, mWidth.load(), mHeight.load(), std::move(cbs));
 log(std::string("java UI init ") + (ok ? "ok" : "FAILED - saved macros can still run from the mod menu"));
 if (ok) {
 {
 std::lock_guard<std::mutex> lk(mCfgMx);
 pushGridStyle(mCfgFile.value());
 }
 updateLogo();
 }
}

void CodeMacroMod::updateLogo() {
 const bool on = mEnabled.load() && mLogoCfg.load();
 const std::filesystem::path icon = getSelf().getModDir() / "icon.png";
 JavaBridge::get().setLogo(on, icon.string());
}

void CodeMacroMod::pushGridStyle(const ModConfig& c) {
 std::uint32_t argb = 0xFF3ED6A0u;
 if (!parseColor(c.gridColor, argb)) log("grid color '" + c.gridColor + "' not understood, using the default");
 JavaBridge::get().setGridStyle(static_cast<int>(argb), c.gridSize, c.gridAlpha);
}

std::string CodeMacroMod::chatKey() {
 std::lock_guard<std::mutex> lk(mCfgMx);
 return trimCopy(mCfgFile.value().chatKey);
}

void CodeMacroMod::setGrid(bool on) {
 mGridOn = on;
 JavaBridge::get().setGrid(on);
 log(std::string("grid ") + (on ? "on" : "off"));
}

void CodeMacroMod::stopMacro() {
 mEngine.stop();
 mActuator.releaseAll();
}

void CodeMacroMod::runSaved() {
 if (!mEnabled.load()) return;
 std::string name;
 { std::lock_guard<std::mutex> lk(mCfgMx); name = trimCopy(mCfgFile.value().runName); }
 if (name.empty()) { log("run key: no saved macro name set"); JavaBridge::get().toast("Set 'Saved macro to run' in the mod menu first"); return; }
 const auto path = getSelf().getDataDir() / "scripts" / (encodeScriptName(name) + ".lua");
 std::ifstream f(path, std::ios::binary);
 if (!f) { log("run key: no saved macro called '" + name + "'"); JavaBridge::get().toast("No saved macro called " + name); return; }
 const std::string code((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
 if (!mHooked.load()) { JavaBridge::get().toast("Input hook is not active - see diagnostic.txt in the mod folder"); return; }
 mEngine.start(name, code);
}

void CodeMacroMod::onKeybind(const std::string& key, bool down) {
 if (!down) return;
 if (key == "uiKey" || key == "gridKey" || key == "stopKey" || key == "runKey") mActuator.noteKeybind(key);
 if (key == "uiKey") { if (mEnabled.load()) JavaBridge::get().toggle(); }
 else if (key == "stopKey") { stopMacro(); }
 else if (key == "gridKey") { if (mEnabled.load()) setGrid(!mGridOn.load()); }
 else if (key == "runKey") {
 if (mEngine.running()) stopMacro(); else runSaved();
 }
}

void CodeMacroMod::onConfigChanged(const std::string& key, const std::string& v) {
 std::lock_guard<std::mutex> lk(mCfgMx);
 auto& c = mCfgFile.value();
 try {
 if (key == "uiWidth") { c.uiWidth = std::clamp(std::stoi(v), 30, 100); mWidth = c.uiWidth; JavaBridge::get().setSize(mWidth, mHeight); }
 else if (key == "uiHeight") { c.uiHeight = std::clamp(std::stoi(v), 30, 100); mHeight = c.uiHeight; JavaBridge::get().setSize(mWidth, mHeight); }
 else if (key == "floatingLogo") {
 bool b = true;
 if (!parseBool(v, b)) { log("floatingLogo value '" + v + "' not understood"); return; }
 c.floatingLogo = b;
 mLogoCfg = b;
 updateLogo();
 }
 else if (key == "runName") { c.runName = trimCopy(v); }
 else if (key == "gridColor") { c.gridColor = trimCopy(v); pushGridStyle(c); }
 else if (key == "gridSize") { c.gridSize = std::clamp(std::stoi(v), 20, 400); pushGridStyle(c); }
 else if (key == "gridAlpha") { c.gridAlpha = std::clamp(std::stoi(v), 5, 100); pushGridStyle(c); }
 else if (key == "pointerType") { c.pointerType = std::clamp(std::stoi(v), 0, 2); mActuator.setPointerConfig(c.pointerType); }
 else if (key == "chatKey") { c.chatKey = trimCopy(v); }
 else if (key == "gridOn") {
 bool b = false;
 if (!parseBool(v, b)) { log("gridOn value '" + v + "' not understood"); return; }
 if (b != mGridOn.load() && mEnabled.load()) setGrid(b);
 return;
 }
 else return;
 } catch (...) { return; }
 log("config " + key + "=" + v);
 markDirty();
}

bool CodeMacroMod::load() {
 auto& self = getSelf();
 log(std::string("---- build ") + __DATE__ + " " + __TIME__ + " ----");
 log("diagnostic file: " + (self.getDataDir() / "diagnostic.txt").string());
 std::error_code ec;
 std::filesystem::create_directories(self.getConfigDir(), ec);
 std::filesystem::create_directories(self.getDataDir() / "scripts", ec);
 const auto path = self.getConfigDir() / "config.json";
 mCfgFile = pl::config::ConfigFile<ModConfig>(ModConfig{}, path, path.parent_path() / "config.schema.json");
 if (!mCfgFile.load()) self.getLogger().warn("Could not read or write config.json - using defaults.");
 auto& c = mCfgFile.value();
 c.uiWidth = std::clamp(c.uiWidth, 30, 100);
 c.uiHeight = std::clamp(c.uiHeight, 30, 100);
 mWidth = c.uiWidth;
 mHeight = c.uiHeight;
 mLogoCfg = c.floatingLogo;
 c.gridSize = std::clamp(c.gridSize, 20, 400);
 c.gridAlpha = std::clamp(c.gridAlpha, 5, 100);
 c.pointerType = std::clamp(c.pointerType, 0, 2);
 mActuator.setPointerConfig(c.pointerType);
 mActuator.setLog([this](const std::string& s) { log(s); });

 ScriptEngine::Hooks hooks;
 hooks.status = [](const std::string& label, bool active) { JavaBridge::get().setStatus(label, active); };
 hooks.toast = [](const std::string& message) { JavaBridge::get().toast(message); };
 hooks.mark = [](float x, float y) { JavaBridge::get().mark(x, y); };
 hooks.chatKey = [this] { return chatKey(); };
 hooks.softInput = [](const std::string* text) { return JavaBridge::get().softInput(text); };
 mEngine.setHooks(hooks);

 installInputHook();
 if (!mCamTried.exchange(true)) {
 const bool cam = CameraTap::get().install([this](const std::string& s) { log(s); });
 log(std::string("camera tap ") + (cam ? "installed" : "NOT installed - getPos/getYaw/turnTo/lookAt need it"));
 }
 BlockActions::get().installHook = [](std::uintptr_t target, void* detour, void** original) {
  return pl::memory::hook(reinterpret_cast<void*>(target), detour, reinterpret_cast<void**>(original), pl::memory::HookPriority::Normal) == 0;
 };
 BlockActions::get().initDefault([this](const std::string& s) { log(s); });
 startJava();
 return true;
}

bool CodeMacroMod::enable() {
 const auto& c = mCfgFile.value();
 mEnabled = true;
 auto build = [&](pl::modmenu::ConfigType colorType) {
 return pl::modmenu::ModuleBuilder(kModuleId, "Code Macro")
 .modId(getSelf().getId())
 .description("Write Lua macros in the in-game code editor and run them. Set a key below to open the editor.")
 .defaultEnabled(true)
 .config("uiKey", "Code editor key (no default)", pl::modmenu::ConfigType::Keybind, "", "", "")
 .config("uiWidth", "Editor width (% of screen)", pl::modmenu::ConfigType::SliderInt, std::to_string(c.uiWidth), "30", "100")
 .config("uiHeight", "Editor height (% of screen)", pl::modmenu::ConfigType::SliderInt, std::to_string(c.uiHeight), "30", "100")
 .config("floatingLogo", "Floating logo button (tap it to open the editor)", pl::modmenu::ConfigType::Toggle, c.floatingLogo ? "true" : "false", "", "")
 .config("stopKey", "Emergency stop key", pl::modmenu::ConfigType::Keybind, "", "", "")
 .config("runKey", "Run saved macro key (press again to stop)", pl::modmenu::ConfigType::Keybind, "", "", "")
 .config("runName", "Saved macro to run with that key", pl::modmenu::ConfigType::Text, c.runName, "", "")
 .config("gridKey", "Pixel grid key (shows click coordinates)", pl::modmenu::ConfigType::Keybind, "", "", "")
 .config("gridOn", "Pixel grid", pl::modmenu::ConfigType::Toggle, "false", "", "")
 .config("gridColor", "Grid color", colorType, c.gridColor, "", "")
 .config("gridSize", "Grid spacing (px)", pl::modmenu::ConfigType::SliderInt, std::to_string(c.gridSize), "20", "400")
 .config("gridAlpha", "Grid opacity (%)", pl::modmenu::ConfigType::SliderInt, std::to_string(c.gridAlpha), "5", "100")
 .config("pointerType", "Pixel click type (0 auto, 1 touch, 2 mouse)", pl::modmenu::ConfigType::SliderInt, std::to_string(c.pointerType), "0", "2")
 .config("chatKey", "Chat key used by chat() and command()", pl::modmenu::ConfigType::Text, c.chatKey, "", "")
 .onToggle([](std::string_view, bool enabled) {
 auto& m = CodeMacroMod::instance();
 m.mEnabled = enabled;
 m.updateLogo();
 if (!enabled) { m.stopMacro(); JavaBridge::get().hide(); m.setGrid(false); }
 m.log(std::string("module ") + (enabled ? "enabled" : "disabled"));
 })
 .onConfigChanged([](auto&&, auto&& key, auto&& value) {
 CodeMacroMod::instance().onConfigChanged(asText(key), asText(value));
 })
 .onKeybind([](auto&&... args) {
 if constexpr (sizeof...(args) == 3) {
 auto t = std::forward_as_tuple(args...);
 CodeMacroMod::instance().onKeybind(asText(std::get<1>(t)), static_cast<bool>(std::get<2>(t)));
 }
 })
 .registerModule();
 };
 bool ok = build(pl::modmenu::ConfigType::Color);
 if (!ok) {
 log("registerModule failed with the Color entry, retrying with a text entry for the grid color");
 ok = build(pl::modmenu::ConfigType::Text);
 }
 log(std::string("registerModule returned ") + (ok ? "true" : "false") + ", hooked=" + (mHooked.load() ? "1" : "0"));
 pl::modmenu::setModuleEnabled(kModuleId, true);
 updateLogo();
 return ok;
}

bool CodeMacroMod::disable() {
 mEnabled = false;
 updateLogo();
 stopMacro();
 JavaBridge::get().hide();
 setGrid(false);
 pl::modmenu::unregisterModule(kModuleId);
 flushConfig(true);
 return true;
}

bool CodeMacroMod::unload() {
 stopMacro();
 JavaBridge::get().shutdown();
 flushConfig(true);
 return true;
}

} // namespace cm
