#include "JavaBridge.h"

#include <sys/stat.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <vector>

namespace cm {
namespace {

constexpr const char* kHostClass = "com.codemacro.CodeMacroHost";

JavaVM* gVm = nullptr;
jobject gLoader = nullptr;
jclass gHost = nullptr;
std::atomic<bool> gReady{false};
std::vector<unsigned char> gDexBytes;
JavaCallbacks gCbs;
std::mutex gInitMx;

void say(const std::string& s) { if (gCbs.log) gCbs.log(s); }

template <class V, class E>
jint attachThread(V* vm, E** env) {
  if constexpr (requires { vm->AttachCurrentThread(env, nullptr); }) return vm->AttachCurrentThread(env, nullptr);
  else return vm->AttachCurrentThread(reinterpret_cast<void**>(env), nullptr);
}

struct EnvGuard {
  JNIEnv* env = nullptr;
  bool attached = false;
  EnvGuard() {
    if (!gVm) return;
    const jint rc = gVm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6);
    if (rc == JNI_EDETACHED) {
      if (attachThread(gVm, &env) == JNI_OK) attached = true; else env = nullptr;
    } else if (rc != JNI_OK) env = nullptr;
  }
  ~EnvGuard() { if (attached && gVm) gVm->DetachCurrentThread(); }
};

std::string takeException(JNIEnv* env) {
  if (!env->ExceptionCheck()) return {};
  jthrowable t = env->ExceptionOccurred();
  env->ExceptionClear();
  std::string out = "java exception";
  if (t) {
    jclass oc = env->FindClass("java/lang/Object");
    jmethodID ts = oc ? env->GetMethodID(oc, "toString", "()Ljava/lang/String;") : nullptr;
    if (ts) {
      jstring js = static_cast<jstring>(env->CallObjectMethod(t, ts));
      if (env->ExceptionCheck()) env->ExceptionClear();
      if (js) {
        const char* c = env->GetStringUTFChars(js, nullptr);
        if (c) { out = c; env->ReleaseStringUTFChars(js, c); }
        env->DeleteLocalRef(js);
      }
    }
    if (oc) env->DeleteLocalRef(oc);
    env->DeleteLocalRef(t);
  }
  return out;
}

std::string toStd(JNIEnv* env, jstring s) {
  if (!s) return {};
  const char* c = env->GetStringUTFChars(s, nullptr);
  std::string out = c ? c : "";
  if (c) env->ReleaseStringUTFChars(s, c);
  return out;
}

jobject parentLoader(JNIEnv* env) {
  jclass tc = env->FindClass("java/lang/Thread");
  jmethodID cur = env->GetStaticMethodID(tc, "currentThread", "()Ljava/lang/Thread;");
  jobject th = env->CallStaticObjectMethod(tc, cur);
  jmethodID gcl = env->GetMethodID(tc, "getContextClassLoader", "()Ljava/lang/ClassLoader;");
  jobject pl = th ? env->CallObjectMethod(th, gcl) : nullptr;
  if (env->ExceptionCheck()) env->ExceptionClear();
  if (!pl) {
    jclass cc = env->FindClass("java/lang/ClassLoader");
    jmethodID sys = env->GetStaticMethodID(cc, "getSystemClassLoader", "()Ljava/lang/ClassLoader;");
    pl = env->CallStaticObjectMethod(cc, sys);
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(cc);
  }
  if (th) env->DeleteLocalRef(th);
  env->DeleteLocalRef(tc);
  return pl;
}

jobject loadInMemory(JNIEnv* env, jobject parent) {
  jclass lc = env->FindClass("dalvik/system/InMemoryDexClassLoader");
  if (!lc) { say("InMemoryDexClassLoader: " + takeException(env)); return nullptr; }
  jmethodID ctor = env->GetMethodID(lc, "<init>", "(Ljava/nio/ByteBuffer;Ljava/lang/ClassLoader;)V");
  if (!ctor) { say("InMemoryDexClassLoader ctor: " + takeException(env)); env->DeleteLocalRef(lc); return nullptr; }
  jobject buf = env->NewDirectByteBuffer(gDexBytes.data(), static_cast<jlong>(gDexBytes.size()));
  jobject loader = buf ? env->NewObject(lc, ctor, buf, parent) : nullptr;
  std::string ex = takeException(env);
  if (!ex.empty()) say("InMemoryDexClassLoader failed: " + ex);
  if (buf) env->DeleteLocalRef(buf);
  env->DeleteLocalRef(lc);
  return loader;
}

jobject loadFromFile(JNIEnv* env, jobject parent, const std::string& dataDir) {
  namespace fs = std::filesystem;
  std::error_code ec;
  const fs::path dir = fs::path(dataDir) / "dex";
  fs::create_directories(dir, ec);
  const fs::path dex = dir / "classes.dex";
  fs::permissions(dex, fs::perms::owner_write, fs::perm_options::add, ec);
  {
    std::ofstream f(dex, std::ios::binary | std::ios::trunc);
    if (!f) { say("cannot write " + dex.string()); return nullptr; }
    f.write(reinterpret_cast<const char*>(gDexBytes.data()), static_cast<std::streamsize>(gDexBytes.size()));
  }
  fs::permissions(dex, fs::perms::owner_read, fs::perm_options::replace, ec);
  const fs::path opt = dir / "opt";
  fs::create_directories(opt, ec);
  jclass lc = env->FindClass("dalvik/system/DexClassLoader");
  if (!lc) { say("DexClassLoader: " + takeException(env)); return nullptr; }
  jmethodID ctor = env->GetMethodID(lc, "<init>", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/ClassLoader;)V");
  jstring jp = env->NewStringUTF(dex.string().c_str());
  jstring jo = env->NewStringUTF(opt.string().c_str());
  jobject loader = ctor ? env->NewObject(lc, ctor, jp, jo, static_cast<jstring>(nullptr), parent) : nullptr;
  std::string ex = takeException(env);
  if (!ex.empty()) say("DexClassLoader failed: " + ex);
  env->DeleteLocalRef(jp);
  env->DeleteLocalRef(jo);
  env->DeleteLocalRef(lc);
  return loader;
}

void JNICALL nRun(JNIEnv* env, jclass, jstring name, jstring code) {
  if (gCbs.run) gCbs.run(toStd(env, name), toStd(env, code));
}
void JNICALL nStop(JNIEnv*, jclass) { if (gCbs.stop) gCbs.stop(); }
void JNICALL nLog(JNIEnv* env, jclass, jstring line) { if (gCbs.log) gCbs.log("java: " + toStd(env, line)); }
void JNICALL nInputBlock(JNIEnv*, jclass, jboolean on) { if (gCbs.inputBlock) gCbs.inputBlock(on != JNI_FALSE); }
void JNICALL nGridState(JNIEnv*, jclass, jboolean on) { if (gCbs.gridState) gCbs.gridState(on != JNI_FALSE); }
void JNICALL nScreenSize(JNIEnv*, jclass, jint w, jint h) { if (gCbs.screenSize) gCbs.screenSize(w, h); }

template <class F>
void withHost(const char* what, F&& fn) {
  if (!gReady.load()) return;
  EnvGuard g;
  if (!g.env) { say(std::string(what) + ": no JNIEnv"); return; }
  fn(g.env, gHost);
  const std::string ex = takeException(g.env);
  if (!ex.empty()) say(std::string(what) + " threw " + ex);
}

}  // namespace

JavaBridge& JavaBridge::get() {
  static JavaBridge inst;
  return inst;
}

bool JavaBridge::ready() const { return gReady.load(); }

bool JavaBridge::init(JavaVM* vm, const std::string& modDir, const std::string& dataDir, const std::string& diagPath,
                      int widthPct, int heightPct, JavaCallbacks cbs) {
  std::lock_guard<std::mutex> lock(gInitMx);
  if (gReady.load()) return true;
  gVm = vm;
  gCbs = std::move(cbs);
  if (!vm) { say("no JavaVM from the mod loader"); return false; }
  {
    std::ifstream f(std::filesystem::path(modDir) / "classes.dex", std::ios::binary);
    if (!f) { say("classes.dex not found in " + modDir); return false; }
    gDexBytes.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
  }
  say("classes.dex read, " + std::to_string(gDexBytes.size()) + " bytes");
  EnvGuard g;
  if (!g.env) { say("cannot get a JNIEnv on this thread"); return false; }
  JNIEnv* env = g.env;
  jobject parent = parentLoader(env);
  say(std::string("parent class loader: ") + (parent ? "ok" : "null"));
  jobject loader = loadInMemory(env, parent);
  if (loader) say("dex loaded with InMemoryDexClassLoader");
  if (!loader) {
    loader = loadFromFile(env, parent, dataDir);
    if (loader) say("dex loaded with DexClassLoader");
  }
  if (parent) env->DeleteLocalRef(parent);
  if (!loader) { say("could not load classes.dex with either class loader"); return false; }
  gLoader = env->NewGlobalRef(loader);
  env->DeleteLocalRef(loader);

  jclass lcls = env->GetObjectClass(gLoader);
  jmethodID loadClass = env->GetMethodID(lcls, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
  jstring cn = env->NewStringUTF(kHostClass);
  jobject cls = env->CallObjectMethod(gLoader, loadClass, cn);
  std::string ex = takeException(env);
  env->DeleteLocalRef(cn);
  env->DeleteLocalRef(lcls);
  if (!cls) { say(std::string("class ") + kHostClass + " not found: " + ex); return false; }
  gHost = static_cast<jclass>(env->NewGlobalRef(cls));
  env->DeleteLocalRef(cls);

  JNINativeMethod methods[] = {
      {const_cast<char*>("nativeRun"), const_cast<char*>("(Ljava/lang/String;Ljava/lang/String;)V"), reinterpret_cast<void*>(&nRun)},
      {const_cast<char*>("nativeStop"), const_cast<char*>("()V"), reinterpret_cast<void*>(&nStop)},
      {const_cast<char*>("nativeLog"), const_cast<char*>("(Ljava/lang/String;)V"), reinterpret_cast<void*>(&nLog)},
      {const_cast<char*>("nativeInputBlock"), const_cast<char*>("(Z)V"), reinterpret_cast<void*>(&nInputBlock)},
      {const_cast<char*>("nativeScreenSize"), const_cast<char*>("(II)V"), reinterpret_cast<void*>(&nScreenSize)},
      {const_cast<char*>("nativeGridState"), const_cast<char*>("(Z)V"), reinterpret_cast<void*>(&nGridState)}};
  if (env->RegisterNatives(gHost, methods, 6) != JNI_OK) { say("RegisterNatives failed: " + takeException(env)); return false; }

  jmethodID init = env->GetStaticMethodID(gHost, "init", "(Ljava/lang/String;Ljava/lang/String;II)V");
  if (!init) { say("CodeMacroHost.init not found: " + takeException(env)); return false; }
  jstring jd = env->NewStringUTF(dataDir.c_str());
  jstring jl = env->NewStringUTF(diagPath.c_str());
  env->CallStaticVoidMethod(gHost, init, jd, jl, widthPct, heightPct);
  env->DeleteLocalRef(jd);
  env->DeleteLocalRef(jl);
  ex = takeException(env);
  if (!ex.empty()) { say("CodeMacroHost.init threw " + ex); return false; }
  gReady = true;
  say("java host ready");
  return true;
}

void JavaBridge::toggle() {
  withHost("toggle", [](JNIEnv* env, jclass c) {
    if (jmethodID m = env->GetStaticMethodID(c, "toggle", "()V")) env->CallStaticVoidMethod(c, m);
  });
}

void JavaBridge::hide() {
  withHost("hide", [](JNIEnv* env, jclass c) {
    if (jmethodID m = env->GetStaticMethodID(c, "hide", "()V")) env->CallStaticVoidMethod(c, m);
  });
}

void JavaBridge::setSize(int w, int h) {
  withHost("setSize", [&](JNIEnv* env, jclass c) {
    if (jmethodID m = env->GetStaticMethodID(c, "setSize", "(II)V")) env->CallStaticVoidMethod(c, m, w, h);
  });
}

void JavaBridge::setStatus(const std::string& label, bool active) {
  withHost("setStatus", [&](JNIEnv* env, jclass c) {
    jmethodID m = env->GetStaticMethodID(c, "setStatus", "(Ljava/lang/String;Z)V");
    if (!m) return;
    jstring s = env->NewStringUTF(label.c_str());
    env->CallStaticVoidMethod(c, m, s, static_cast<jboolean>(active));
    env->DeleteLocalRef(s);
  });
}

void JavaBridge::toast(const std::string& message) {
  withHost("toast", [&](JNIEnv* env, jclass c) {
    jmethodID m = env->GetStaticMethodID(c, "toast", "(Ljava/lang/String;)V");
    if (!m) return;
    jstring s = env->NewStringUTF(message.c_str());
    env->CallStaticVoidMethod(c, m, s);
    env->DeleteLocalRef(s);
  });
}

void JavaBridge::setGrid(bool on) {
  withHost("setGrid", [&](JNIEnv* env, jclass c) {
    if (jmethodID m = env->GetStaticMethodID(c, "setGrid", "(Z)V")) env->CallStaticVoidMethod(c, m, static_cast<jboolean>(on));
  });
}

void JavaBridge::setGridStyle(int argb, int spacing, int alphaPct) {
  withHost("setGridStyle", [&](JNIEnv* env, jclass c) {
    if (jmethodID m = env->GetStaticMethodID(c, "setGridStyle", "(III)V")) env->CallStaticVoidMethod(c, m, argb, spacing, alphaPct);
  });
}

void JavaBridge::mark(float x, float y) {
  withHost("mark", [&](JNIEnv* env, jclass c) {
    if (jmethodID m = env->GetStaticMethodID(c, "mark", "(FF)V")) env->CallStaticVoidMethod(c, m, x, y);
  });
}

void JavaBridge::shutdown() {
  withHost("shutdown", [](JNIEnv* env, jclass c) {
    if (jmethodID m = env->GetStaticMethodID(c, "shutdown", "()V")) env->CallStaticVoidMethod(c, m);
  });
}

}  // namespace cm
