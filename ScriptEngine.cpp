#include "ScriptEngine.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "Names.h"

#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"

namespace cm {

namespace {

constexpr const char* kStopMsg = "__cm_stopped__";
constexpr size_t kMemLimit = 96u * 1024u * 1024u;
constexpr int kMaxPrints = 2000;

const char* kPrelude = R"LUA(
local dirs = {forward = true, back = true, left = true, right = true}
function walk(dir, ms)
  if not dirs[dir] then error("walk: direction must be forward, back, left or right", 2) end
  local f = _G[dir]
  f(true)
  wait(ms or 1000)
  f(false)
end
function walkTo(x, z, opts)
  opts = opts or {}
  local tol = opts.tolerance or 0.6
  local limit = (opts.timeout or 60) * 1000
  local t0 = now()
  if not getPos() then error("walkTo needs the position API, which is not available", 2) end
  forward(true)
  while true do
    local px, py, pz = getPos()
    if not px then forward(false) error("lost the position data", 2) end
    local dx, dz = x - px, z - pz
    if math.sqrt(dx * dx + dz * dz) <= tol then break end
    if now() - t0 > limit then forward(false) error("walkTo timed out", 2) end
    turnTo(math.deg(math.atan(-dx, dz)), nil, 4, 400)
    wait(30)
  end
  forward(false)
end
)LUA";

double wrap180(double a) {
  a = std::fmod(a, 360.0);
  if (a > 180.0) a -= 360.0;
  if (a < -180.0) a += 360.0;
  return a;
}

}  // namespace

struct ScriptApi {
  static ScriptEngine* eng(lua_State* L) { return *static_cast<ScriptEngine**>(lua_getextraspace(L)); }

  static void check(lua_State* L) {
    if (eng(L)->stopRequested()) luaL_error(L, "%s", kStopMsg);
  }

  static void settle(lua_State* L) {
    ScriptEngine* e = eng(L);
    const auto t0 = std::chrono::steady_clock::now();
    while (e->actuator().pendingTaps() > 0 && std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(300)) {
      if (!e->sleepMs(6)) break;
    }
    check(L);
  }

  static bool flag(lua_State* L, int i) { return lua_isnoneornil(L, i) ? true : lua_toboolean(L, i) != 0; }

  static int key(lua_State* L, int code) {
    eng(L)->actuator().setKey(code, flag(L, 1));
    return 0;
  }
  static int l_forward(lua_State* L) { return key(L, 51); }
  static int l_back(lua_State* L) { return key(L, 47); }
  static int l_left(lua_State* L) { return key(L, 29); }
  static int l_right(lua_State* L) { return key(L, 32); }
  static int l_jump(lua_State* L) { return key(L, 62); }
  static int l_sneak(lua_State* L) { return key(L, 59); }
  static int l_sprint(lua_State* L) { return key(L, 113); }

  static int l_stopMoving(lua_State* L) {
    for (int c : {51, 47, 29, 32, 62, 59, 113}) eng(L)->actuator().setKey(c, false);
    return 0;
  }
  static int l_releaseAll(lua_State* L) {
    eng(L)->actuator().releaseAll();
    return 0;
  }
  static int namedKey(lua_State* L) {
    const int code = parseKeyName(luaL_checkstring(L, 1));
    if (code == 0) return luaL_error(L, "unknown key '%s'", lua_tostring(L, 1));
    return code;
  }
  static int l_key(lua_State* L) {
    const int code = namedKey(L);
    eng(L)->actuator().setKey(code, flag(L, 2));
    return 0;
  }
  static int l_tap(lua_State* L) {
    eng(L)->actuator().tapKey(namedKey(L));
    settle(L);
    return 0;
  }
  static int button(lua_State* L, int i) {
    const char* b = luaL_optstring(L, i, "left");
    if (!std::strcmp(b, "left")) return kBtnLeft;
    if (!std::strcmp(b, "right")) return kBtnRight;
    if (!std::strcmp(b, "middle")) return kBtnMiddle;
    return luaL_error(L, "unknown mouse button '%s' (use left, right or middle)", b);
  }
  static int l_attack(lua_State* L) {
    eng(L)->actuator().setButton(kBtnLeft, flag(L, 1));
    return 0;
  }
  static int l_use(lua_State* L) {
    eng(L)->actuator().setButton(kBtnRight, flag(L, 1));
    return 0;
  }
  static int l_click(lua_State* L) {
    eng(L)->actuator().tapButton(button(L, 1));
    settle(L);
    return 0;
  }
  static int l_selectSlot(lua_State* L) {
    const lua_Integer n = luaL_checkinteger(L, 1);
    if (n < 1 || n > 9) return luaL_error(L, "selectSlot: slot must be 1 to 9");
    eng(L)->actuator().tapKey(static_cast<int>(8 + n - 1));
    settle(L);
    return 0;
  }
  static int l_inventory(lua_State* L) {
    eng(L)->actuator().tapKey(33);
    settle(L);
    return 0;
  }
  static int l_drop(lua_State* L) {
    eng(L)->actuator().tapKey(45);
    settle(L);
    return 0;
  }
  static int l_look(lua_State* L) {
    eng(L)->actuator().look(static_cast<float>(luaL_checknumber(L, 1)), static_cast<float>(luaL_checknumber(L, 2)));
    return 0;
  }
  static int l_wait(lua_State* L) {
    const double ms = luaL_checknumber(L, 1);
    if (!eng(L)->sleepMs(ms)) luaL_error(L, "%s", kStopMsg);
    return 0;
  }
  static int l_waitTicks(lua_State* L) {
    const double n = luaL_checknumber(L, 1);
    if (!eng(L)->sleepMs(n * 50.0)) luaL_error(L, "%s", kStopMsg);
    return 0;
  }
  static int l_now(lua_State* L) {
    using namespace std::chrono;
    static const auto t0 = steady_clock::now();
    lua_pushnumber(L, duration<double, std::milli>(steady_clock::now() - t0).count());
    return 1;
  }
  static int l_isRunning(lua_State* L) {
    lua_pushboolean(L, !eng(L)->stopRequested());
    return 1;
  }
  static int l_stop(lua_State* L) {
    eng(L)->mStopReq = true;
    return luaL_error(L, "%s", kStopMsg);
  }
  static int guardCont(lua_State* L, int, lua_KContext) {
    check(L);
    return lua_gettop(L);
  }
  static int l_guarded(lua_State* L) {
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_insert(L, 1);
    lua_callk(L, lua_gettop(L) - 1, LUA_MULTRET, 0, guardCont);
    return guardCont(L, 0, 0);
  }
  static void guard(lua_State* L, const char* lib, const char* fn) {
    if (lib) lua_getglobal(L, lib); else lua_pushglobaltable(L);
    lua_getfield(L, -1, fn);
    lua_pushcclosure(L, l_guarded, 1);
    lua_setfield(L, -2, fn);
    lua_pop(L, 1);
  }
  static int l_print(lua_State* L) {
    const int n = lua_gettop(L);
    std::string line;
    for (int i = 1; i <= n; ++i) {
      size_t len = 0;
      const char* s = luaL_tolstring(L, i, &len);
      if (i > 1) line += '\t';
      line.append(s, len);
      lua_pop(L, 1);
    }
    ScriptEngine* e = eng(L);
    if (e->mPrints.fetch_add(1) < kMaxPrints) e->log("print: " + line);
    return 0;
  }
  static int l_getPos(lua_State* L) {
    const CameraView v = eng(L)->camera();
    if (!v.valid || v.ageMs > 1500) {
      lua_pushnil(L);
      return 1;
    }
    lua_pushnumber(L, v.pos[0]);
    lua_pushnumber(L, v.pos[1]);
    lua_pushnumber(L, v.pos[2]);
    return 3;
  }
  static int l_getYaw(lua_State* L) {
    const CameraView v = eng(L)->camera();
    if (!v.valid || v.ageMs > 1500) lua_pushnil(L); else lua_pushnumber(L, v.yaw);
    return 1;
  }
  static int l_getPitch(lua_State* L) {
    const CameraView v = eng(L)->camera();
    if (!v.valid || v.ageMs > 1500) lua_pushnil(L); else lua_pushnumber(L, v.pitch);
    return 1;
  }
  static int l_turnTo(lua_State* L) {
    const double yaw = luaL_checknumber(L, 1);
    const CameraView v = eng(L)->camera();
    const double pitch = lua_isnoneornil(L, 2) ? (v.valid ? v.pitch : 0.0) : luaL_checknumber(L, 2);
    const double tol = luaL_optnumber(L, 3, 0.5);
    const double timeout = luaL_optnumber(L, 4, 3000);
    std::string why;
    const bool ok = eng(L)->turnTo(yaw, pitch, std::max(0.05, tol), timeout, why);
    check(L);
    if (!ok && !why.empty() && why != "timeout") return luaL_error(L, "turnTo: %s", why.c_str());
    lua_pushboolean(L, ok);
    return 1;
  }
  static int l_lookAt(lua_State* L) {
    const double x = luaL_checknumber(L, 1), y = luaL_checknumber(L, 2), z = luaL_checknumber(L, 3);
    const double tol = luaL_optnumber(L, 4, 0.5);
    const double timeout = luaL_optnumber(L, 5, 3000);
    const CameraView v = eng(L)->camera();
    if (!v.valid) return luaL_error(L, "lookAt needs the position API, which is not available");
    const double dx = x - v.pos[0], dy = y - v.pos[1], dz = z - v.pos[2];
    const double yaw = std::atan2(-dx, dz) * 180.0 / M_PI;
    const double pitch = -std::atan2(dy, std::sqrt(dx * dx + dz * dz)) * 180.0 / M_PI;
    std::string why;
    const bool ok = eng(L)->turnTo(yaw, pitch, std::max(0.05, tol), timeout, why);
    check(L);
    if (!ok && !why.empty() && why != "timeout") return luaL_error(L, "lookAt: %s", why.c_str());
    lua_pushboolean(L, ok);
    return 1;
  }

  static void hook(lua_State* L, lua_Debug*) { check(L); }

  static void* alloc(void* ud, void* ptr, size_t osize, size_t nsize) {
    return static_cast<ScriptEngine*>(ud)->allocate(ptr, osize, nsize);
  }

  static void registerAll(lua_State* L) {
    static const luaL_Reg fns[] = {
        {"forward", l_forward}, {"back", l_back}, {"left", l_left}, {"right", l_right}, {"jump", l_jump},
        {"sneak", l_sneak}, {"sprint", l_sprint}, {"stopMoving", l_stopMoving}, {"releaseAll", l_releaseAll},
        {"key", l_key}, {"tap", l_tap}, {"attack", l_attack}, {"use", l_use}, {"click", l_click},
        {"selectSlot", l_selectSlot}, {"inventory", l_inventory}, {"drop", l_drop}, {"look", l_look},
        {"turnTo", l_turnTo}, {"lookAt", l_lookAt}, {"getPos", l_getPos}, {"getYaw", l_getYaw},
        {"getPitch", l_getPitch}, {"wait", l_wait}, {"waitTicks", l_waitTicks}, {"now", l_now},
        {"isRunning", l_isRunning}, {"stop", l_stop}, {"print", l_print}, {"log", l_print}, {nullptr, nullptr}};
    lua_pushglobaltable(L);
    luaL_setfuncs(L, fns, 0);
    lua_pop(L, 1);
    guard(L, nullptr, "pcall");
    guard(L, nullptr, "xpcall");
    guard(L, LUA_COLIBNAME, "resume");
  }
};

void* ScriptEngine::allocate(void* ptr, size_t osize, size_t nsize) {
  if (nsize == 0) {
    if (ptr) mMem -= osize;
    std::free(ptr);
    return nullptr;
  }
  const size_t old = ptr ? osize : 0;
  if (nsize > old && mMem.load() + (nsize - old) > kMemLimit) return nullptr;
  void* p = std::realloc(ptr, nsize);
  if (p) {
    if (nsize >= old) mMem += nsize - old; else mMem -= old - nsize;
  }
  return p;
}

ScriptEngine::ScriptEngine(Actuator& a, std::function<CameraView()> cam, Actuator::LogFn log)
    : mAct(a), mCamera(std::move(cam)), mLog(std::move(log)) {}

ScriptEngine::~ScriptEngine() { stop(); }

void ScriptEngine::setHooks(Hooks h) { mHooks = std::move(h); }

bool ScriptEngine::sleepMs(double ms) {
  if (ms < 0) ms = 0;
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double, std::milli>(ms));
  std::unique_lock<std::mutex> lk(mSleepMx);
  mSleepCv.wait_until(lk, deadline, [&] { return mStopReq.load(); });
  return !mStopReq.load();
}

bool ScriptEngine::turnTo(double yawT, double pitchT, double tol, double timeoutMs, std::string& why) {
  using clock = std::chrono::steady_clock;
  const auto t0 = clock::now();
  auto elapsed = [&] { return std::chrono::duration<double, std::milli>(clock::now() - t0).count(); };
  pitchT = std::clamp(pitchT, -89.9, 89.9);
  int settled = 0;
  double lastYaw = 0, lastPitch = 0, sentX = 0, sentY = 0;
  bool haveLast = false;
  while (!mStopReq.load()) {
    if (elapsed() > timeoutMs) { why = "timeout"; return false; }
    const CameraView v = camera();
    if (!v.valid || v.ageMs > 1500) {
      if (elapsed() > 1500) { why = "the position API is not available"; return false; }
      sleepMs(20);
      continue;
    }
    if (haveLast) {
      const double dyaw = wrap180(v.yaw - lastYaw), dpitch = v.pitch - lastPitch;
      if (std::fabs(sentX) > 2.0 && std::fabs(dyaw) > 0.02) {
        const double r = dyaw / sentX;
        if (mKx == 0 || (r * mKx > 0 && std::fabs(r) > std::fabs(mKx) * 0.3 && std::fabs(r) < std::fabs(mKx) * 3)) mKx = mKx == 0 ? r : 0.5 * mKx + 0.5 * r;
      }
      if (std::fabs(sentY) > 2.0 && std::fabs(dpitch) > 0.02) {
        const double r = dpitch / sentY;
        if (mKy == 0 || (r * mKy > 0 && std::fabs(r) > std::fabs(mKy) * 0.3 && std::fabs(r) < std::fabs(mKy) * 3)) mKy = mKy == 0 ? r : 0.5 * mKy + 0.5 * r;
      }
    }
    const double ey = wrap180(yawT - v.yaw), ep = pitchT - v.pitch;
    if (std::fabs(ey) <= tol && std::fabs(ep) <= tol) {
      if (++settled >= 3) return true;
      haveLast = false;
      sentX = sentY = 0;
      sleepMs(30);
      continue;
    }
    settled = 0;
    lastYaw = v.yaw;
    lastPitch = v.pitch;
    haveLast = true;
    sentX = sentY = 0;
    if (mKx == 0 && std::fabs(ey) > tol) {
      double probe = 4.0;
      bool responded = false;
      for (int level = 0; level < 6 && !mStopReq.load(); ++level, probe *= 4) {
        const CameraView a = camera();
        mAct.look(static_cast<float>(probe), 0);
        sleepMs(180);
        const CameraView b = camera();
        const double d = wrap180(b.yaw - a.yaw);
        if (a.valid && b.valid && std::fabs(d) > 0.02) { mKx = d / probe; responded = true; break; }
      }
      if (!responded) { why = "the camera did not respond to look input"; return false; }
      haveLast = false;
      continue;
    }
    if (mKy == 0 && std::fabs(ep) > tol) {
      double probe = 4.0;
      bool responded = false;
      for (int level = 0; level < 6 && !mStopReq.load(); ++level, probe *= 4) {
        const CameraView a = camera();
        mAct.look(0, static_cast<float>(probe));
        sleepMs(180);
        const CameraView b = camera();
        const double d = b.pitch - a.pitch;
        if (a.valid && b.valid && std::fabs(d) > 0.02) { mKy = d / probe; responded = true; break; }
      }
      if (!responded) { why = "the camera did not respond to look input"; return false; }
      haveLast = false;
      continue;
    }
    const double gain = 0.7;
    if (std::fabs(ey) > tol && mKx != 0) sentX = std::clamp(gain * ey / mKx, -45.0 / std::fabs(mKx), 45.0 / std::fabs(mKx));
    if (std::fabs(ep) > tol && mKy != 0) sentY = std::clamp(gain * ep / mKy, -30.0 / std::fabs(mKy), 30.0 / std::fabs(mKy));
    mAct.look(static_cast<float>(sentX), static_cast<float>(sentY));
    sleepMs(90);
  }
  return false;
}

void ScriptEngine::joinLocked() {
  if (mThread.joinable()) {
    if (mThread.get_id() == std::this_thread::get_id()) return;
    mThread.join();
  }
}

void ScriptEngine::stop() {
  std::lock_guard<std::mutex> g(mMx);
  mStopReq = true;
  { std::lock_guard<std::mutex> sl(mSleepMx); }
  mSleepCv.notify_all();
  if (mThread.get_id() == std::this_thread::get_id() || !mThread.joinable()) return;
  if (waitFinished(2500)) joinLocked();
  else log("macro did not stop within 2.5 s (stuck inside a long built-in call)");
}

bool ScriptEngine::start(const std::string& name, const std::string& code) {
  std::lock_guard<std::mutex> g(mMx);
  if (mThread.get_id() == std::this_thread::get_id()) return false;
  mStopReq = true;
  { std::lock_guard<std::mutex> sl(mSleepMx); }
  mSleepCv.notify_all();
  if (mThread.joinable() && !waitFinished(3000)) {
    log("previous macro is still stuck, not starting a new one");
    return false;
  }
  joinLocked();
  mStopReq = false;
  mRunning = true;
  mPrints = 0;
  mThread = std::thread([this, name, code] { run(name, code); });
  return true;
}

bool ScriptEngine::waitFinished(int timeoutMs) {
  std::unique_lock<std::mutex> lk(mDoneMx);
  return mDoneCv.wait_for(lk, std::chrono::milliseconds(timeoutMs), [&] { return !mRunning.load(); });
}

void ScriptEngine::run(std::string name, std::string code) {
  mScriptThread = std::this_thread::get_id();
  if (mHooks.status) mHooks.status("Running", true);
  log("macro '" + name + "' started (" + std::to_string(code.size()) + " bytes)");
  std::string failure;
  bool stopped = false;
  mMem = 0;
  lua_State* L = lua_newstate(&ScriptApi::alloc, this);
  if (!L) {
    failure = "could not create the script engine";
  } else {
    *static_cast<ScriptEngine**>(lua_getextraspace(L)) = this;
    static const luaL_Reg libs[] = {{"_G", luaopen_base}, {LUA_COLIBNAME, luaopen_coroutine}, {LUA_TABLIBNAME, luaopen_table},
                                    {LUA_STRLIBNAME, luaopen_string}, {LUA_MATHLIBNAME, luaopen_math}, {LUA_UTF8LIBNAME, luaopen_utf8},
                                    {nullptr, nullptr}};
    for (const luaL_Reg* l = libs; l->func; ++l) {
      luaL_requiref(L, l->name, l->func, 1);
      lua_pop(L, 1);
    }
    for (const char* n : {"dofile", "loadfile", "print"}) {
      lua_pushnil(L);
      lua_setglobal(L, n);
    }
    ScriptApi::registerAll(L);
    lua_sethook(L, &ScriptApi::hook, LUA_MASKCOUNT, 2000);
    int rc = luaL_loadbuffer(L, kPrelude, std::strlen(kPrelude), "=prelude");
    if (rc == LUA_OK) rc = lua_pcall(L, 0, 0, 0);
    if (rc == LUA_OK) rc = luaL_loadbuffer(L, code.data(), code.size(), "=macro");
    if (rc == LUA_OK) rc = lua_pcall(L, 0, 0, 0);
    if (rc != LUA_OK) {
      const char* msg = lua_tostring(L, -1);
      std::string m = msg ? msg : "unknown error";
      if (m.find(kStopMsg) != std::string::npos) stopped = true;
      else failure = m;
    }
    lua_close(L);
  }
  mAct.releaseAll();
  if (!failure.empty()) {
    log("macro error: " + failure);
    if (mHooks.toast) mHooks.toast("Macro error: " + failure);
    if (mHooks.status) mHooks.status("Error", false);
  } else {
    log(std::string("macro ") + (stopped || mStopReq.load() ? "stopped" : "finished"));
    if (mHooks.status) mHooks.status("Idle", false);
  }
  {
    std::lock_guard<std::mutex> lk(mDoneMx);
    mRunning = false;
  }
  mDoneCv.notify_all();
}

}  // namespace cm
