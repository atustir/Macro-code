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

void registerBlockApi(lua_State* L);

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
local chatKeyName
function setChatKey(k) chatKeyName = k end
function chat(msg, openDelay, afterDelay)
  msg = tostring(msg)
  tap(chatKeyName or _chatKey())
  wait(openDelay or 600)
  typeText(msg)
  wait(60)
  if not _softSend() then tap("enter") end
  wait(afterDelay or 150)
end
function command(cmd)
  cmd = tostring(cmd)
  if cmd:sub(1, 1) ~= "/" then cmd = "/" .. cmd end
  chat(cmd)
end
function dragTo(x1, y1, x2, y2, ms, button)
  ms = ms or 300
  local steps = math.max(2, math.floor(ms / 20))
  pressAt(x1, y1, button)
  wait(80)
  for i = 1, steps do
    moveTo(x1 + (x2 - x1) * i / steps, y1 + (y2 - y1) * i / steps)
    wait(ms / steps)
  end
  wait(80)
  releasePointer()
  wait(40)
end
function shiftClickAt(x, y)
  sneak(true)
  wait(80)
  clickAt(x, y)
  wait(80)
  sneak(false)
end
function moveItem(x1, y1, x2, y2, pause)
  pause = pause or 150
  clickAt(x1, y1)
  wait(pause)
  clickAt(x2, y2)
  wait(pause)
end
)LUA";

double wrap180(double a) {
  a = std::fmod(a, 360.0);
  if (a > 180.0) a -= 360.0;
  if (a < -180.0) a += 360.0;
  return a;
}

double steadyMs() {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

}  // namespace

struct ScriptApi {
  static ScriptEngine* eng(lua_State* L) { return *static_cast<ScriptEngine**>(lua_getextraspace(L)); }

  static void check(lua_State* L) {
    eng(L)->pausePoint();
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
    static const double t0 = steadyMs();
    lua_pushnumber(L, eng(L)->activeMs() - t0);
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
  static void turnOpts(lua_State* L, int idx, double& delay, double& tol, double& timeout) {
    delay = eng(L)->turnDelay();
    tol = 0.5;
    timeout = 3000;
    if (lua_istable(L, idx)) {
      auto num = [&](const char* k, double& out) {
        lua_getfield(L, idx, k);
        if (!lua_isnil(L, -1)) {
          if (!lua_isnumber(L, -1)) luaL_error(L, "turn option '%s' must be a number", k);
          out = lua_tonumber(L, -1);
        }
        lua_pop(L, 1);
      };
      num("delay", delay);
      num("tolerance", tol);
      num("timeout", timeout);
    } else {
      tol = luaL_optnumber(L, idx, 0.5);
      timeout = luaL_optnumber(L, idx + 1, 3000);
    }
    if (!std::isfinite(delay) || delay < 0) delay = 0;
    delay = std::min(delay, 60000.0);
    if (!std::isfinite(tol)) tol = 0.5;
    if (!std::isfinite(timeout)) timeout = 3000;
  }
  static int l_setTurnDelay(lua_State* L) {
    const double d = lua_isnoneornil(L, 1) ? 0.0 : luaL_checknumber(L, 1);
    eng(L)->setTurnDelay(std::isfinite(d) && d > 0 ? std::min(d, 60000.0) : 0.0);
    return 0;
  }
  static int l_turnTo(lua_State* L) {
    const double yaw = luaL_checknumber(L, 1);
    const CameraView v = eng(L)->camera();
    const double pitch = lua_isnoneornil(L, 2) ? (v.valid ? v.pitch : 0.0) : luaL_checknumber(L, 2);
    double delay, tol, timeout;
    turnOpts(L, 3, delay, tol, timeout);
    std::string why;
    const bool ok = eng(L)->turnTo(yaw, pitch, std::max(0.05, tol), timeout, delay, why);
    check(L);
    if (!ok && !why.empty() && why != "timeout") return luaL_error(L, "turnTo: %s", why.c_str());
    lua_pushboolean(L, ok);
    return 1;
  }
  static int l_lookAt(lua_State* L) {
    const double x = luaL_checknumber(L, 1), y = luaL_checknumber(L, 2), z = luaL_checknumber(L, 3);
    double delay, tol, timeout;
    turnOpts(L, 4, delay, tol, timeout);
    const CameraView v = eng(L)->camera();
    if (!v.valid) return luaL_error(L, "lookAt needs the position API, which is not available");
    const double dx = x - v.pos[0], dy = y - v.pos[1], dz = z - v.pos[2];
    const double yaw = std::atan2(-dx, dz) * 180.0 / M_PI;
    const double pitch = -std::atan2(dy, std::sqrt(dx * dx + dz * dz)) * 180.0 / M_PI;
    std::string why;
    const bool ok = eng(L)->turnTo(yaw, pitch, std::max(0.05, tol), timeout, delay, why);
    check(L);
    if (!ok && !why.empty() && why != "timeout") return luaL_error(L, "lookAt: %s", why.c_str());
    lua_pushboolean(L, ok);
    return 1;
  }

  static void settlePointer(lua_State* L, int maxMs) {
    ScriptEngine* e = eng(L);
    const auto t0 = std::chrono::steady_clock::now();
    while (e->actuator().pendingPointer() > 0 && std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(maxMs)) {
      if (!e->sleepMs(6)) break;
    }
    check(L);
  }
  static float coord(lua_State* L, int i) {
    const double v = luaL_checknumber(L, i);
    if (!std::isfinite(v) || std::fabs(v) > 50000.0) luaL_error(L, "coordinate %d is out of range", i);
    return static_cast<float>(v);
  }
  static void markAt(lua_State* L, float x, float y) {
    ScriptEngine* e = eng(L);
    if (e->mHooks.mark) e->mHooks.mark(x, y);
  }
  static int l_pressAt(lua_State* L) {
    const float x = coord(L, 1), y = coord(L, 2);
    const int b = button(L, 3);
    eng(L)->actuator().pointerDown(x, y, b);
    markAt(L, x, y);
    settlePointer(L, 1500);
    return 0;
  }
  static int l_moveTo(lua_State* L) {
    const float x = coord(L, 1), y = coord(L, 2);
    eng(L)->actuator().pointerMove(x, y);
    settlePointer(L, 1500);
    return 0;
  }
  static int l_releasePointer(lua_State* L) {
    eng(L)->actuator().pointerUp();
    settlePointer(L, 1500);
    return 0;
  }
  static int l_clickAt(lua_State* L) {
    const float x = coord(L, 1), y = coord(L, 2);
    const int b = button(L, 3);
    ScriptEngine* e = eng(L);
    e->actuator().pointerDown(x, y, b);
    markAt(L, x, y);
    settlePointer(L, 1500);
    if (!e->sleepMs(70)) e->actuator().pointerUp();
    check(L);
    e->actuator().pointerUp();
    settlePointer(L, 1500);
    if (!e->sleepMs(40)) luaL_error(L, "%s", kStopMsg);
    return 0;
  }
  static int l_holdAt(lua_State* L) {
    const float x = coord(L, 1), y = coord(L, 2);
    const double ms = std::clamp(luaL_checknumber(L, 3), 0.0, 600000.0);
    const int b = button(L, 4);
    ScriptEngine* e = eng(L);
    e->actuator().pointerDown(x, y, b);
    markAt(L, x, y);
    settlePointer(L, 1500);
    const bool ok = e->sleepMs(ms);
    e->actuator().pointerUp();
    if (!ok) luaL_error(L, "%s", kStopMsg);
    settlePointer(L, 1500);
    return 0;
  }
  static int l_setPointer(lua_State* L) {
    const char* m = luaL_checkstring(L, 1);
    int v = -1;
    if (!std::strcmp(m, "auto")) v = kPtrAuto;
    else if (!std::strcmp(m, "touch")) v = kPtrTouch;
    else if (!std::strcmp(m, "mouse")) v = kPtrMouse;
    else return luaL_error(L, "setPointer: use \"auto\", \"touch\" or \"mouse\"");
    eng(L)->actuator().setPointerOverride(v);
    return 0;
  }
  static int l_screenSize(lua_State* L) {
    int w = 0, h = 0;
    if (!eng(L)->actuator().screen(w, h)) {
      lua_pushnil(L);
      return 1;
    }
    lua_pushinteger(L, w);
    lua_pushinteger(L, h);
    return 2;
  }
  static int l_typeText(lua_State* L) {
    size_t len = 0;
    const char* s = luaL_checklstring(L, 1, &len);
    if (len > 2000) return luaL_error(L, "typeText: text is too long (2000 characters at most)");
    ScriptEngine* e = eng(L);
    if (e->mHooks.softInput) {
      std::string plain;
      for (size_t i = 0; i < len; ++i)
        if (s[i] >= 32 && s[i] < 127) plain.push_back(s[i]);
      if (!plain.empty() && e->mHooks.softInput(&plain)) {
        check(L);
        return 0;
      }
    }
    int skipped = 0, typed = 0;
    for (size_t i = 0; i < len; ++i) {
      const unsigned char c = static_cast<unsigned char>(s[i]);
      int code = 0, meta = 0;
      if (c >= 0x80 || !charToKey(c, code, meta)) { ++skipped; continue; }
      e->actuator().typeKey(code, meta, c);
      ++typed;
    }
    if (skipped) e->log("typeText: skipped " + std::to_string(skipped) + " byte(s) that are not plain English keyboard characters");
    const auto t0 = std::chrono::steady_clock::now();
    const auto limit = std::chrono::milliseconds(2000 + 60 * typed);
    while (e->actuator().pendingText() > 0 && std::chrono::steady_clock::now() - t0 < limit) {
      if (!e->sleepMs(8)) break;
    }
    if (e->actuator().pendingText() > 0 && !e->stopRequested()) e->log("typeText: the game did not consume all typed keys in time");
    check(L);
    return 0;
  }
  static int l_softSend(lua_State* L) {
    ScriptEngine* e = eng(L);
    lua_pushboolean(L, e->mHooks.softInput && e->mHooks.softInput(nullptr));
    return 1;
  }
  static int l_chatKey(lua_State* L) {
    ScriptEngine* e = eng(L);
    std::string k = e->mHooks.chatKey ? e->mHooks.chatKey() : std::string();
    if (k.empty()) k = "T";
    lua_pushstring(L, k.c_str());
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
        {"turnTo", l_turnTo}, {"lookAt", l_lookAt}, {"setTurnDelay", l_setTurnDelay}, {"getPos", l_getPos}, {"getYaw", l_getYaw},
        {"getPitch", l_getPitch}, {"wait", l_wait}, {"waitTicks", l_waitTicks}, {"now", l_now},
        {"isRunning", l_isRunning}, {"stop", l_stop}, {"print", l_print}, {"log", l_print},
        {"clickAt", l_clickAt}, {"holdAt", l_holdAt}, {"pressAt", l_pressAt}, {"moveTo", l_moveTo},
        {"releasePointer", l_releasePointer}, {"setPointer", l_setPointer}, {"screenSize", l_screenSize},
        {"typeText", l_typeText}, {"_chatKey", l_chatKey}, {"_softSend", l_softSend}, {nullptr, nullptr}};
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

double ScriptEngine::activeMs() {
  std::lock_guard<std::mutex> g(mTimeMx);
  const double now = steadyMs();
  return now - mPausedMs - (mPauseStartMs >= 0 ? now - mPauseStartMs : 0.0);
}

void ScriptEngine::setPaused(bool on) {
  {
    std::lock_guard<std::mutex> sl(mSleepMx);
    std::lock_guard<std::mutex> g(mTimeMx);
    if (mPauseReq.load() == on) return;
    if (on) {
      mPauseStartMs = steadyMs();
      ++mPauseCount;
    } else {
      mPausedMs += steadyMs() - mPauseStartMs;
      mPauseStartMs = -1;
    }
    mPauseReq = on;
  }
  mSleepCv.notify_all();
}

void ScriptEngine::pause(bool on) {
  std::lock_guard<std::mutex> g(mStatusMx);
  if (mEnded || mStopReq.load()) {
    if (mHooks.status) mHooks.status("Idle", false);
    return;
  }
  setPaused(on);
  log(on ? "macro paused" : "macro resumed");
  if (mHooks.status) mHooks.status(on ? "Paused" : "Running", true);
}

// Script thread only: lets go of held inputs while paused and presses them again on resume.
void ScriptEngine::pausePoint() {
  if (!mPauseReq.load() || mStopReq.load()) return;
  const Actuator::Held held = mAct.suspend();
  {
    std::unique_lock<std::mutex> lk(mSleepMx);
    mSleepCv.wait(lk, [&] { return !mPauseReq.load() || mStopReq.load(); });
  }
  if (!mStopReq.load()) mAct.resume(held);
}

bool ScriptEngine::sleepMs(double ms) {
  double left = ms < 0 ? 0 : ms;
  while (!mStopReq.load()) {
    pausePoint();
    const double t0 = activeMs();
    {
      std::unique_lock<std::mutex> lk(mSleepMx);
      mSleepCv.wait_for(lk, std::chrono::duration<double, std::milli>(left), [&] { return mStopReq.load() || mPauseReq.load(); });
    }
    left -= activeMs() - t0;
    if (!mPauseReq.load() && left <= 0) break;
  }
  return !mStopReq.load();
}

bool ScriptEngine::freshCamera(CameraView& out, double maxAgeMs, double waitMs) {
  const double t0 = activeMs();
  while (!mStopReq.load()) {
    out = camera();
    if (out.valid && out.ageMs <= maxAgeMs) return true;
    if (activeMs() - t0 > waitMs) return false;
    sleepMs(8);
  }
  return false;
}

bool ScriptEngine::calibrate(bool yawAxis, std::string& why) {
  double probe = 4.0;
  for (int level = 0; level < 6 && !mStopReq.load(); ++level, probe *= 4) {
    CameraView a, b;
    if (!freshCamera(a, 200, 1500)) { why = "the position API is not available"; return false; }
    const unsigned pauses = mPauseCount.load();
    if (yawAxis) mAct.look(static_cast<float>(probe), 0); else mAct.look(0, static_cast<float>(probe));
    sleepMs(160);
    if (!freshCamera(b, 200, 1500)) { why = "the position API is not available"; return false; }
    if (pauses != mPauseCount.load()) { --level; probe /= 4; continue; }
    const double d = yawAxis ? wrap180(b.yaw - a.yaw) : (b.pitch - a.pitch);
    if (std::fabs(d) > 0.02) {
      (yawAxis ? mKx : mKy) = d / probe;
      return true;
    }
  }
  if (!mStopReq.load()) why = "the camera did not respond to look input";
  return false;
}

bool ScriptEngine::turnTo(double yawT, double pitchT, double tol, double timeoutMs, double delayMs, std::string& why) {
  const double t0 = activeMs();
  auto elapsed = [&] { return activeMs() - t0; };
  pitchT = std::clamp(pitchT, -89.9, 89.9);
  timeoutMs = std::max(timeoutMs, delayMs + 1500.0);
  CameraView v;
  if (!freshCamera(v, 400, 1500)) {
    if (!mStopReq.load()) why = "the position API is not available";
    return false;
  }
  auto err = [&](const CameraView& c, double& ey, double& ep) {
    ey = wrap180(yawT - c.yaw);
    ep = pitchT - c.pitch;
    return std::fabs(ey) <= tol && std::fabs(ep) <= tol;
  };
  double ey = 0, ep = 0;
  if (err(v, ey, ep)) return true;
  if (mKx == 0 && std::fabs(ey) > tol) {
    if (!calibrate(true, why)) return false;
    if (!freshCamera(v, 400, 1500)) { why = "the position API is not available"; return false; }
  }
  if (mKy == 0 && std::fabs(wrap180(pitchT - v.pitch)) > tol) {
    if (!calibrate(false, why)) return false;
    if (!freshCamera(v, 400, 1500)) { why = "the position API is not available"; return false; }
  }
  if (err(v, ey, ep)) return true;

  auto msNow = [this] { return activeMs(); };
  auto settledCamera = [&](CameraView& out, double waitMs) {
    const double start = msNow();
    while (mAct.lookPending() && !mStopReq.load() && msNow() - start < 600) sleepMs(4);
    const double since = msNow();
    double lastFeed = -1;
    CameraView last;
    bool have = false;
    while (!mStopReq.load() && msNow() - since < waitMs) {
      const CameraView c = camera();
      const double feed = msNow() - c.ageMs;
      if (c.valid && feed > since + 1.0 && feed > lastFeed + 2.0) {
        if (have && std::fabs(wrap180(c.yaw - last.yaw)) < 0.03 && std::fabs(c.pitch - last.pitch) < 0.03) {
          out = c;
          return true;
        }
        last = c;
        lastFeed = feed;
        have = true;
      }
      sleepMs(4);
    }
    if (have) out = last;
    return have;
  };
  auto send = [&](double dyaw, double dpitch, double& sx, double& sy) {
    sx = (std::fabs(dyaw) > tol * 0.5 && mKx != 0) ? dyaw / mKx : 0.0;
    sy = (std::fabs(dpitch) > tol * 0.5 && mKy != 0) ? dpitch / mKy : 0.0;
    if (sx != 0 || sy != 0) mAct.look(static_cast<float>(sx), static_cast<float>(sy));
  };
  auto learn = [&](const CameraView& before, const CameraView& after, double sx, double sy) {
    const double dyaw = wrap180(after.yaw - before.yaw), dpitch = after.pitch - before.pitch;
    if (std::fabs(sx) > 2.0 && std::fabs(dyaw) > 0.05) {
      const double r = dyaw / sx;
      if (mKx != 0 && r * mKx > 0 && std::fabs(r) > std::fabs(mKx) * 0.3 && std::fabs(r) < std::fabs(mKx) * 3) mKx = 0.5 * mKx + 0.5 * r;
    }
    if (std::fabs(sy) > 2.0 && std::fabs(dpitch) > 0.05) {
      const double r = dpitch / sy;
      if (mKy != 0 && r * mKy > 0 && std::fabs(r) > std::fabs(mKy) * 0.3 && std::fabs(r) < std::fabs(mKy) * 3) mKy = 0.5 * mKy + 0.5 * r;
    }
  };

  CameraView before = v;
  double sx = 0, sy = 0;
  if (delayMs > 0) {
    const double ey0 = ey, ep0 = ep;
    const double s0 = activeMs();
    double done = 0;
    while (!mStopReq.load()) {
      const double f = std::min(1.0, (activeMs() - s0) / delayMs);
      const double df = f - done;
      if (df > 0) {
        double a = 0, b = 0;
        send(ey0 * df, ep0 * df, a, b);
        sx += a;
        sy += b;
        done = f;
      }
      if (f >= 1.0) break;
      sleepMs(8);
    }
  } else {
    send(ey, ep, sx, sy);
  }

  int idle = 0;
  for (int attempt = 0; attempt < 8 && !mStopReq.load(); ++attempt) {
    CameraView now;
    if (!settledCamera(now, 700)) {
      if (elapsed() > timeoutMs) { why = "timeout"; return false; }
      continue;
    }
    learn(before, now, sx, sy);
    if ((std::fabs(sx) > 20.0 || std::fabs(sy) > 20.0) && std::fabs(wrap180(now.yaw - before.yaw)) < 0.05 && std::fabs(now.pitch - before.pitch) < 0.05) {
      if (++idle >= 2) { why = "the camera did not respond to look input"; return false; }
    } else {
      idle = 0;
    }
    if (err(now, ey, ep)) return true;
    if (elapsed() > timeoutMs) { why = "timeout"; return false; }
    if (mKx == 0 && std::fabs(ey) > tol) {
      if (!calibrate(true, why)) return false;
      if (!settledCamera(now, 700)) continue;
      if (err(now, ey, ep)) return true;
    }
    if (mKy == 0 && std::fabs(ep) > tol) {
      if (!calibrate(false, why)) return false;
      if (!settledCamera(now, 700)) continue;
      if (err(now, ey, ep)) return true;
    }
    before = now;
    send(ey, ep, sx, sy);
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
  setPaused(false);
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
  setPaused(false);
  {
    std::lock_guard<std::mutex> sg(mStatusMx);
    mEnded = false;
  }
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
  {
    std::lock_guard<std::mutex> sg(mStatusMx);
    if (mHooks.status) mHooks.status(mPauseReq.load() ? "Paused" : "Running", true);
  }
  log("macro '" + name + "' started (" + std::to_string(code.size()) + " bytes)");
  std::string failure;
  bool stopped = false;
  mMem = 0;
  mAct.setPointerOverride(-1);
  mTurnDelay = 0.0;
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
    registerBlockApi(L);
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
  mAct.setPointerOverride(-1);
  mTurnDelay = 0.0;
  mAct.releaseAll();
  std::unique_lock<std::mutex> sg(mStatusMx);
  mEnded = true;
  if (!failure.empty()) {
    log("macro error: " + failure);
    if (mHooks.toast) mHooks.toast("Macro error: " + failure);
    if (mHooks.status) mHooks.status("Error", false);
  } else {
    log(std::string("macro ") + (stopped || mStopReq.load() ? "stopped" : "finished"));
    if (mHooks.status) mHooks.status("Idle", false);
  }
  sg.unlock();
  {
    std::lock_guard<std::mutex> lk(mDoneMx);
    mRunning = false;
  }
  mDoneCv.notify_all();
}

}  // namespace cm
