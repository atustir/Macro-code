#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include "BlockActions.h"
#include "ScriptEngine.h"

#include "lauxlib.h"
#include "lua.h"

namespace cm {

namespace {

constexpr const char* kStop = "__cm_stopped__";
constexpr const char* kModeKey = "cm_block_mode";

ScriptEngine* eng(lua_State* L) { return *static_cast<ScriptEngine**>(lua_getextraspace(L)); }

void check(lua_State* L) {
  if (eng(L)->stopRequested()) luaL_error(L, "%s", kStop);
}

int pushFail(lua_State* L, const std::string& why) {
  lua_pushboolean(L, 0);
  lua_pushlstring(L, why.data(), why.size());
  return 2;
}

int blockCoord(lua_State* L, int i) {
  const double v = luaL_checknumber(L, i);
  if (!std::isfinite(v) || std::fabs(v) > 30000000.0) luaL_error(L, "block coordinate %d is out of range", i);
  return static_cast<int>(std::floor(v));
}

int faceArg(lua_State* L, int i, int dflt) {
  if (lua_isnoneornil(L, i)) {
    if (dflt < 0) luaL_error(L, "bad argument #%d (face expected)", i);
    return dflt;
  }
  if (lua_type(L, i) == LUA_TNUMBER) {
    const lua_Integer n = luaL_checkinteger(L, i);
    if (n < 0 || n > 5) luaL_error(L, "face must be 0 to 5 or a name (down, up, north, south, west, east)");
    return static_cast<int>(n);
  }
  const char* s = luaL_checkstring(L, i);
  struct Name { const char* n; int f; };
  static const Name names[] = {{"down", 0}, {"bottom", 0}, {"up", 1}, {"top", 1}, {"north", 2}, {"south", 3}, {"west", 4}, {"east", 5}};
  for (const Name& n : names) if (!std::strcmp(n.n, s)) return n.f;
  luaL_error(L, "unknown face '%s' (use down, up, north, south, west or east)", s);
  return 0;
}

int currentMode(lua_State* L) {
  lua_getfield(L, LUA_REGISTRYINDEX, kModeKey);
  const int m = static_cast<int>(lua_tointeger(L, -1));
  lua_pop(L, 1);
  return m;
}

bool eyeOf(lua_State* L, float* eye, std::string& why) {
  const CameraView v = eng(L)->camera();
  if (!v.valid || v.ageMs > 1500) {
    why = "position data is not available (no recent camera frame)";
    return false;
  }
  eye[0] = v.pos[0];
  eye[1] = v.pos[1];
  eye[2] = v.pos[2];
  return true;
}

bool inReach(const float* eye, int x, int y, int z, std::string& why) {
  const double d = blockReachDistance(eye, x, y, z);
  if (d <= kBlockReach) return true;
  char b[96];
  std::snprintf(b, sizeof(b), "out of reach: %.1f blocks away (the limit is %.0f)", d, kBlockReach);
  why = b;
  return false;
}

BlockOutcome runJob(lua_State* L, const BlockRequest& req) {
  ScriptEngine* e = eng(L);
  BlockActions& acts = BlockActions::get();
  BlockOutcome out;
  std::string why;
  const double t0 = e->activeMs();
  auto elapsedMs = [&] { return e->activeMs() - t0; };
  std::uint64_t id = 0;
  for (;;) {
    id = acts.submit(req, why);
    if (id) break;
    if (why != "busy" || elapsedMs() > 2000) {
      out.reason = why;
      return out;
    }
    if (!e->sleepMs(4)) luaL_error(L, "%s", kStop);
  }
  const double limit = (req.op == BlockOp::Break ? req.timeoutMs : 1500) + 1000;
  const double t1 = e->activeMs();
  for (;;) {
    if (acts.poll(id, out)) return out;
    // A break would keep running in the game while paused: drop it and start it over on resume.
    if (req.op == BlockOp::Break && e->pauseRequested()) {
      acts.cancel(id);
      e->pausePoint();
      check(L);
      return runJob(L, req);
    }
    if (!e->sleepMs(4)) {
      acts.cancel(id);
      luaL_error(L, "%s", kStop);
    }
    if (e->activeMs() - t1 > limit) {
      acts.cancel(id);
      out.ok = false;
      out.reason = "the game did not process the request (is it in the foreground and in a world?)";
      return out;
    }
  }
}

int report(lua_State* L, const BlockOutcome& o) {
  if (o.ok) {
    lua_pushboolean(L, 1);
    return 1;
  }
  return pushFail(L, o.reason);
}

int l_breakBlock(lua_State* L) {
  check(L);
  const int x = blockCoord(L, 1), y = blockCoord(L, 2), z = blockCoord(L, 3);
  const double t = luaL_optnumber(L, 4, 8000.0);
  BlockRequest r;
  std::string why;
  if (!eyeOf(L, r.eye, why) || !inReach(r.eye, x, y, z, why)) return pushFail(L, why);
  r.op = BlockOp::Break;
  r.pos[0] = x;
  r.pos[1] = y;
  r.pos[2] = z;
  r.face = blockFaceToward(r.eye, x, y, z);
  r.timeoutMs = std::isfinite(t) ? static_cast<int>(std::fmax(200.0, std::fmin(t, 60000.0))) : 8000;
  return report(L, runJob(L, r));
}

int l_placeBlock(lua_State* L) {
  check(L);
  const int x = blockCoord(L, 1), y = blockCoord(L, 2), z = blockCoord(L, 3);
  BlockRequest r;
  std::string why;
  if (!eyeOf(L, r.eye, why) || !inReach(r.eye, x, y, z, why)) return pushFail(L, why);
  r.op = BlockOp::Build;
  r.autoSupport = true;
  r.pos[0] = x;
  r.pos[1] = y;
  r.pos[2] = z;
  r.mode = currentMode(L);
  return report(L, runJob(L, r));
}

int l_placeAgainst(lua_State* L) {
  check(L);
  const int x = blockCoord(L, 1), y = blockCoord(L, 2), z = blockCoord(L, 3);
  const int face = faceArg(L, 4, -1);
  BlockRequest r;
  std::string why;
  if (!eyeOf(L, r.eye, why) || !inReach(r.eye, x, y, z, why)) return pushFail(L, why);
  r.op = BlockOp::Build;
  r.pos[0] = x;
  r.pos[1] = y;
  r.pos[2] = z;
  r.face = face;
  r.mode = currentMode(L);
  return report(L, runJob(L, r));
}

int l_interactBlock(lua_State* L) {
  check(L);
  const int x = blockCoord(L, 1), y = blockCoord(L, 2), z = blockCoord(L, 3);
  BlockRequest r;
  std::string why;
  if (!eyeOf(L, r.eye, why) || !inReach(r.eye, x, y, z, why)) return pushFail(L, why);
  r.op = BlockOp::Build;
  r.pos[0] = x;
  r.pos[1] = y;
  r.pos[2] = z;
  r.face = faceArg(L, 4, blockFaceToward(r.eye, x, y, z));
  r.mode = currentMode(L);
  return report(L, runJob(L, r));
}

int l_blockInReach(lua_State* L) {
  const int x = blockCoord(L, 1), y = blockCoord(L, 2), z = blockCoord(L, 3);
  float eye[3];
  std::string why;
  if (!eyeOf(L, eye, why)) {
    lua_pushboolean(L, 0);
    return 1;
  }
  const double d = blockReachDistance(eye, x, y, z);
  lua_pushboolean(L, d <= kBlockReach);
  lua_pushnumber(L, d);
  return 2;
}

int l_isSolid(lua_State* L) {
  check(L);
  BlockRequest r;
  r.op = BlockOp::Solid;
  r.pos[0] = blockCoord(L, 1);
  r.pos[1] = blockCoord(L, 2);
  r.pos[2] = blockCoord(L, 3);
  const BlockOutcome o = runJob(L, r);
  if (!o.ok) {
    lua_pushnil(L);
    lua_pushlstring(L, o.reason.data(), o.reason.size());
    return 2;
  }
  lua_pushboolean(L, o.value);
  return 1;
}

int l_setBlockMode(lua_State* L) {
  const lua_Integer n = luaL_checkinteger(L, 1);
  if (n < 0 || n > 2) return luaL_error(L, "setBlockMode: use 0, 1 or 2");
  lua_pushinteger(L, n);
  lua_setfield(L, LUA_REGISTRYINDEX, kModeKey);
  return 0;
}

int l_blockReady(lua_State* L) {
  BlockActions& acts = BlockActions::get();
  if (!acts.available()) return pushFail(L, acts.status());
  if (!acts.clientInstance || !acts.clientInstance()) return pushFail(L, "waiting for the first camera frame");
  lua_pushboolean(L, 1);
  return 1;
}

int l_getBlockPos(lua_State* L) {
  float eye[3];
  std::string why;
  if (!eyeOf(L, eye, why)) {
    lua_pushnil(L);
    return 1;
  }
  lua_pushinteger(L, static_cast<lua_Integer>(std::floor(eye[0])));
  lua_pushinteger(L, static_cast<lua_Integer>(std::floor(eye[1] - 1.27f)));
  lua_pushinteger(L, static_cast<lua_Integer>(std::floor(eye[2])));
  return 3;
}

}  // namespace

void registerBlockApi(lua_State* L) {
  static const luaL_Reg fns[] = {{"breakBlock", l_breakBlock}, {"placeBlock", l_placeBlock}, {"placeAgainst", l_placeAgainst},
                                 {"interactBlock", l_interactBlock}, {"blockInReach", l_blockInReach}, {"isSolid", l_isSolid},
                                 {"setBlockMode", l_setBlockMode}, {"blockReady", l_blockReady}, {"getBlockPos", l_getBlockPos},
                                 {nullptr, nullptr}};
  lua_pushinteger(L, 0);
  lua_setfield(L, LUA_REGISTRYINDEX, kModeKey);
  lua_pushglobaltable(L);
  luaL_setfuncs(L, fns, 0);
  lua_pop(L, 1);
}

}  // namespace cm
