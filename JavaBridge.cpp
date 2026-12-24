#include "JavaBridge.h"

#include <sys/stat.h>

#include <atomic>
#include <cstdio>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <vector>

namespace cm {

extern const unsigned char kDexData[];
extern const std::size_t kDexSize;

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

jobject contextLoader(JNIEnv* env) {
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

jobject bootLoader(JNIEnv* env) {
 jclass cc = env->FindClass("java/lang/ClassLoader");
 if (!cc) { takeException(env); return nullptr; }
 jmethodID sys = env->GetStaticMethodID(cc, "getSystemClassLoader", "()Ljava/lang/ClassLoader;");
 jmethodID gp = env->GetMethodID(cc, "getParent", "()Ljava/lang/ClassLoader;");
 jobject s = sys ? env->CallStaticObjectMethod(cc, sys) : nullptr;
 if (env->ExceptionCheck()) env->ExceptionClear();
 jobject p = (s && gp) ? env->CallObjectMethod(s, gp) : nullptr;
 if (env->ExceptionCheck()) env->ExceptionClear();
 if (s) env->DeleteLocalRef(s);
 env->DeleteLocalRef(cc);
 return p;
}

std::string fingerprint(const std::vector<unsigned char>& v) {
 std::uint64_t h = 1469598103934665603ull;
 for (unsigned char c : v) { h ^= c; h *= 1099511628211ull; }
 char buf[24];
 snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(h));
 return buf;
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
void JNICALL nPause(JNIEnv*, jclass, jboolean on) { if (gCbs.pause) gCbs.pause(on == JNI_TRUE); }
void JNICALL nLog(JNIEnv* env, jclass, jstring line) { if (gCbs.log) gCbs.log("java: " + toStd(env, line)); }
void JNICALL nInputBlock(JNIEnv*, jclass, jboolean on) { if (gCbs.inputBlock) gCbs.inputBlock(on != JNI_FALSE); }
void JNICALL nGridState(JNIEnv*, jclass, jboolean on) { if (gCbs.gridState) gCbs.gridState(on != JNI_FALSE); }
void JNICALL nScreenSize(JNIEnv*, jclass, jint w, jint h) { if (gCbs.screenSize) gCbs.screenSize(w, h); }

bool sameLoader(JNIEnv* env, jclass cls, jobject loader) {
 jclass cc = env->FindClass("java/lang/Class");
 jmethodID m = cc ? env->GetMethodID(cc, "getClassLoader", "()Ljava/lang/ClassLoader;") : nullptr;
 jobject cl = m ? env->CallObjectMethod(cls, m) : nullptr;
 if (env->ExceptionCheck()) env->ExceptionClear();
 const bool same = cl && env->IsSameObject(cl, loader);
 if (cl) env->DeleteLocalRef(cl);
 if (cc) env->DeleteLocalRef(cc);
 return same;
}

std::string methodNames(JNIEnv* env, jclass cls) {
 std::string out;
 jclass cc = env->FindClass("java/lang/Class");
 jmethodID gm = cc ? env->GetMethodID(cc, "getDeclaredMethods", "()[Ljava/lang/reflect/Method;") : nullptr;
 jobjectArray arr = gm ? static_cast<jobjectArray>(env->CallObjectMethod(cls, gm)) : nullptr;
 if (env->ExceptionCheck()) env->ExceptionClear();
 if (arr) {
 jclass mc = env->FindClass("java/lang/reflect/Method");
 jmethodID gn = mc ? env->GetMethodID(mc, "getName", "()Ljava/lang/String;") : nullptr;
 const jsize n = env->GetArrayLength(arr);
 for (jsize i = 0; gn && i < n; i++) {
 jobject m = env->GetObjectArrayElement(arr, i);
 jstring s = m ? static_cast<jstring>(env->CallObjectMethod(m, gn)) : nullptr;
 if (env->ExceptionCheck()) env->ExceptionClear();
 out += toStd(env, s) + " ";
 if (s) env->DeleteLocalRef(s);
 if (m) env->DeleteLocalRef(m);
 }
 if (mc) env->DeleteLocalRef(mc);
 env->DeleteLocalRef(arr);
 }
 if (cc) env->DeleteLocalRef(cc);
 return out;
}

bool registerAll(JNIEnv* env, jclass cls) {
 struct Nat { const char* name; const char* sig; void* fn; };
 const Nat table[] = {
 {"nativeRun", "(Ljava/lang/String;Ljava/lang/String;)V", reinterpret_cast<void*>(&nRun)},
 {"nativeStop", "()V", reinterpret_cast<void*>(&nStop)},
 {"nativePause", "(Z)V", reinterpret_cast<void*>(&nPause)},
 {"nativeLog", "(Ljava/lang/String;)V", reinterpret_cast<void*>(&nLog)},
 {"nativeInputBlock", "(Z)V", reinterpret_cast<void*>(&nInputBlock)},
 {"nativeScreenSize", "(II)V", reinterpret_cast<void*>(&nScreenSize)},
 {"nativeGridState", "(Z)V", reinterpret_cast<void*>(&nGridState)}};
 std::string missing;
 for (const Nat& n : table) {
 JNINativeMethod m{const_cast<char*>(n.name), const_cast<char*>(n.sig), n.fn};
 if (env->RegisterNatives(cls, &m, 1) != JNI_OK) { takeException(env); missing += std::string(n.name) + " "; }
 }
 if (!missing.empty()) {
 say("RegisterNatives missing: " + missing);
 say("methods found in the loaded class: " + methodNames(env, cls));
 return false;
 }
 return true;
}

bool attempt(JNIEnv* env, jobject parent, const char* tag, const std::string& dataDir) {
 if (!parent) { say(std::string(tag) + ": no parent loader"); return false; }
 jobject loader = loadInMemory(env, parent);
 if (loader) say(std::string("dex loaded with InMemoryDexClassLoader, parent=") + tag);
 if (!loader) {
 loader = loadFromFile(env, parent, dataDir);
 if (loader) say(std::string("dex loaded with DexClassLoader, parent=") + tag);
 }
 if (!loader) { say("could not load classes.dex with either class loader"); return false; }
 jclass lcls = env->GetObjectClass(loader);
 jmethodID loadClass = env->GetMethodID(lcls, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
 jstring cn = env->NewStringUTF(kHostClass);
 jobject cls = env->CallObjectMethod(loader, loadClass, cn);
 std::string ex = takeException(env);
 env->DeleteLocalRef(cn);
 env->DeleteLocalRef(lcls);
 if (!cls) {
 say(std::string("class ") + kHostClass + " not found: " + ex);
 env->DeleteLocalRef(loader);
 return false;
 }
 jclass host = static_cast<jclass>(cls);
 say(sameLoader(env, host, loader) ? "host class comes from the mod's own dex" : "host class comes from ANOTHER class loader (stale copy)");
 if (!registerAll(env, host)) {
 env->DeleteLocalRef(cls);
 env->DeleteLocalRef(loader);
 return false;
 }
 gLoader = env->NewGlobalRef(loader);
 gHost = static_cast<jclass>(env->NewGlobalRef(cls));
 env->DeleteLocalRef(cls);
 env->DeleteLocalRef(loader);
 return true;
}

template <class F>
void withHost(const char* what, F&& fn) {
 if (!gReady.load()) return;
 EnvGuard g;
 if (!g.env) { say(std::string(what) + ": no JNIEnv"); return; }
 fn(g.env, gHost);
 const std::string ex = takeException(g.env);
 if (!ex.empty()) say(std::string(what) + " threw " + ex);
}

}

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
 gDexBytes.assign(kDexData, kDexData + kDexSize);
 say("dex embedded in the library: " + std::to_string(gDexBytes.size()) + " bytes, fnv " + fingerprint(gDexBytes));
 {
 std::ifstream f(std::filesystem::path(modDir) / "classes.dex", std::ios::binary);
 if (f) {
 std::vector<unsigned char> file((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
 say("classes.dex in the mod folder: " + std::to_string(file.size()) + " bytes, fnv " + fingerprint(file) +
 (file == gDexBytes ? " (same)" : " (DIFFERENT, ignored)"));
 } else say("no classes.dex in the mod folder, using the embedded one");
 }
 EnvGuard g;
 if (!g.env) { say("cannot get a JNIEnv on this thread"); return false; }
 JNIEnv* env = g.env;
 jobject boot = bootLoader(env);
 jobject ctx = contextLoader(env);
 bool ok = attempt(env, boot, "boot loader", dataDir);
 if (!ok) ok = attempt(env, ctx, "context loader", dataDir);
 if (boot) env->DeleteLocalRef(boot);
 if (ctx) env->DeleteLocalRef(ctx);
 if (!ok) return false;

 jmethodID init = env->GetStaticMethodID(gHost, "init", "(Ljava/lang/String;Ljava/lang/String;II)V");
 if (!init) { say("CodeMacroHost.init not found: " + takeException(env)); return false; }
 jstring jd = env->NewStringUTF(dataDir.c_str());
 jstring jl = env->NewStringUTF(diagPath.c_str());
 env->CallStaticVoidMethod(gHost, init, jd, jl, widthPct, heightPct);
 env->DeleteLocalRef(jd);
 env->DeleteLocalRef(jl);
 const std::string ex = takeException(env);
 if (!ex.empty()) { say("CodeMacroHost.init threw " + ex); return false; }
 gReady = true;
 say("java host ready");
 return true;
}

bool JavaBridge::softInput(const std::string* text) {
 bool ok = false;
 withHost("softInput", [&](JNIEnv* env, jclass c) {
  if (text) {
   jmethodID m = env->GetStaticMethodID(c, "imeType", "(Ljava/lang/String;)Z");
   if (!m) return;
   jstring s = env->NewStringUTF(text->c_str());
   ok = env->CallStaticBooleanMethod(c, m, s);
   env->DeleteLocalRef(s);
  } else if (jmethodID m = env->GetStaticMethodID(c, "imeSend", "()Z")) {
   ok = env->CallStaticBooleanMethod(c, m);
  }
 });
 return ok;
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

void JavaBridge::setLogo(bool on, const std::string& iconPath) {
 withHost("setLogo", [&](JNIEnv* env, jclass c) {
 jmethodID m = env->GetStaticMethodID(c, "setLogo", "(ZLjava/lang/String;)V");
 if (!m) return;
 jstring s = env->NewStringUTF(iconPath.c_str());
 env->CallStaticVoidMethod(c, m, static_cast<jboolean>(on), s);
 env->DeleteLocalRef(s);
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

}
