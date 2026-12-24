#include "BlockActions.h"

#include <link.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "CameraTap.h"

namespace cm {
namespace {

constexpr std::uintptr_t kTagMask = 0x00FFFFFFFFFFFFFFull;
constexpr std::size_t kNone = ~static_cast<std::size_t>(0);
constexpr int kMaxNotes = 40;

using LocalPlayerFn = std::uintptr_t (*)(std::uintptr_t);
using RegionFn = std::uintptr_t (*)(std::uintptr_t);
using SolidFn = bool (*)(std::uintptr_t, const int*);
using StartDestroyFn = bool (*)(std::uintptr_t, const int*, std::uint8_t, bool*);
using ContinueDestroyFn = bool (*)(std::uintptr_t, const int*, std::uint8_t, const float*, bool*);
using StopDestroyFn = void (*)(std::uintptr_t, const int*);
using StartBuildFn = void (*)(std::uintptr_t, const int*, std::uint8_t, std::uint8_t);
using StopBuildFn = void (*)(std::uintptr_t);

std::uintptr_t untag(std::uintptr_t p) { return p & kTagMask; }

using ScopeCtorFn = void (*)(void*, const std::uintptr_t*);
using ScopeDtorFn = void (*)(void*);
ScopeCtorFn gScopeCtor = nullptr;
thread_local std::uintptr_t tItems[2] = {0, 0};

// libc++ control block: +8 shared owners (-1 = expired), +0x10 weak owners.
bool itemsAlive(const std::uintptr_t* pair) { return pair[1] && *reinterpret_cast<const long*>(pair[1] + 8) != -1; }

void scopeDetour(void* guard, const std::uintptr_t* pair) {
  const std::uintptr_t seen[2] = {pair[0], pair[1]};
  gScopeCtor(guard, pair);
  if (seen[1] != tItems[1] && itemsAlive(seen)) {
    // Never released on purpose: it only keeps the control block of a dead world allocated.
    __atomic_fetch_add(reinterpret_cast<long*>(seen[1] + 0x10), 1L, __ATOMIC_RELAXED);
    tItems[0] = seen[0];
    tItems[1] = seen[1];
  }
}

struct ItemScope {
  std::uintptr_t guard[3] = {0, 0, 0};
  ScopeDtorFn dtor = nullptr;
  bool open(std::uintptr_t dtorAddress) {
    if (!gScopeCtor || !itemsAlive(tItems)) return false;
    gScopeCtor(guard, tItems);
    dtor = reinterpret_cast<ScopeDtorFn>(dtorAddress);
    return true;
  }
  ~ItemScope() {
    if (dtor) dtor(guard);
  }
};

bool syscallRead(std::uintptr_t address, void* out, std::size_t size) {
  if (!address) return false;
  struct iovec local { out, size };
  struct iovec remote { reinterpret_cast<void*>(address), size };
  const long got = syscall(SYS_process_vm_readv, getpid(), &local, 1UL, &remote, 1UL, 0UL);
  return got == static_cast<long>(size);
}

struct ImageInfo {
  bool found = false;
  std::uintptr_t base = 0;
  std::string buildId;
};

int phdrCallback(struct dl_phdr_info* info, std::size_t, void* data) {
  ImageInfo* r = static_cast<ImageInfo*>(data);
  if (!info->dlpi_name || !std::strstr(info->dlpi_name, "libminecraftpe.so")) return 0;
  r->found = true;
  r->base = info->dlpi_addr;
  for (int i = 0; i < info->dlpi_phnum; ++i) {
    const ElfW(Phdr)& ph = info->dlpi_phdr[i];
    if (ph.p_type != PT_NOTE || ph.p_memsz < 16 || ph.p_memsz > 8192) continue;
    std::vector<unsigned char> buf(ph.p_memsz);
    if (!syscallRead(info->dlpi_addr + ph.p_vaddr, buf.data(), buf.size())) continue;
    std::size_t pos = 0;
    while (pos + 12 <= buf.size()) {
      std::uint32_t nameSize, descSize, type;
      std::memcpy(&nameSize, &buf[pos], 4);
      std::memcpy(&descSize, &buf[pos + 4], 4);
      std::memcpy(&type, &buf[pos + 8], 4);
      const std::size_t nameAt = pos + 12;
      const std::size_t descAt = nameAt + ((nameSize + 3u) & ~3u);
      if (descAt + descSize > buf.size()) break;
      if (type == 3 && nameSize == 4 && std::memcmp(&buf[nameAt], "GNU", 4) == 0) {
        static const char* hex = "0123456789abcdef";
        for (std::uint32_t k = 0; k < descSize; ++k) {
          r->buildId += hex[buf[descAt + k] >> 4];
          r->buildId += hex[buf[descAt + k] & 15];
        }
      }
      pos = descAt + ((descSize + 3u) & ~3u);
    }
  }
  return 1;
}

}  // namespace

BlockLayout defaultBlockLayout() {
  BlockLayout l{};
  l.buildId = "c49cfa3e05869104c8915406b8865945b9d9c8a7";
  l.vtNormal = 0x13e1eca0;
  l.vtTrial = 0x13e1edd0;
  l.vtClient = 0x13a7e700;
  l.clientLocalPlayerSlot = 0xa0;
  l.fnLocalPlayer = 0x90b9794;
  l.fnRegion = 0xf55faa8;
  l.fnSolid = 0xfca1bf8;
  l.fnScopeCtor = 0xfccbf70;
  l.fnScopeDtor = 0xfccc2d8;
  const BlockSlot normal[6] = {{0x10, 0xf99c8ec}, {0x20, 0xf99d210}, {0x28, 0xf99db04}, {0x30, 0xf99db40}, {0x38, 0xf99db54}, {0x48, 0xf99e5dc}};
  const BlockSlot trial[6] = {{0x10, 0xf9a0b34}, {0x20, 0xf99d210}, {0x28, 0xf99db04}, {0x30, 0xf9a0cdc}, {0x38, 0xf9a0d20}, {0x48, 0xf99e5dc}};
  std::memcpy(l.normalSlots, normal, sizeof(normal));
  std::memcpy(l.trialSlots, trial, sizeof(trial));
  const BlockFingerprint prints[11] = {
      {0xf99c8ec, 8, {0xd10183ff, 0xa9017bfd, 0xf90013f9, 0xa9035ff8, 0xa90457f6, 0xa9054ff4, 0x910043fd, 0xd53bd059}},
      {0xf99d210, 8, {0xd10383ff, 0x6d0723e9, 0xa9087bfd, 0xa9096ffc, 0xa90a67fa, 0xa90b5ff8, 0xa90c57f6, 0xa90d4ff4}},
      {0xf99db04, 8, {0xa9be7bfd, 0xf9000bf3, 0x910003fd, 0xaa0003f3, 0xf9406000, 0xbd402660, 0xf9400008, 0xf9402508}},
      {0xf99db40, 4, {0xf9400008, 0xb900401f, 0x2a1f03e4, 0xf9401d05}},
      {0xf99db54, 8, {0xd104c3ff, 0xa90d7bfd, 0xf90073fc, 0xa90f67fa, 0xa9105ff8, 0xa91157f6, 0xa9124ff4, 0x910343fd}},
      {0xf99e5dc, 8, {0xa9be7bfd, 0xf9000bf3, 0x910003fd, 0x39410408, 0xaa0003f3, 0x340000c8, 0xf9406260, 0x91012261}},
      {0xf55faa8, 8, {0xa9be7bfd, 0xa9014ff4, 0x910003fd, 0xaa0003f3, 0xf940f400, 0x95095261, 0xf940f273, 0xaa0003f4}},
      {0xfca1bf8, 6, {0xf9400009, 0xb9400823, 0x29400828, 0xf940e124, 0x2a0803e1, 0xd61f0080}},
      {0x90b9794, 8, {0xd10143ff, 0xa9037bfd, 0xa9044ff4, 0x9100c3fd, 0xd53bd054, 0xaa0003f3, 0x910023e0, 0xf9401688}},
      {0xfccbf70, 8, {0xa9bc7bfd, 0xf9000bf7, 0xa90257f6, 0xa9034ff4, 0x910003fd, 0x39400008, 0x360000c8, 0xa9434ff4}},
      {0xfccc2d8, 8, {0xa9be7bfd, 0xf9000bf3, 0x910003fd, 0xaa0003f3, 0x94000009, 0xf9400a60, 0xb4000080, 0xf9400bf3}}};
  std::memcpy(l.prints, prints, sizeof(prints));
  l.printCount = 11;
  l.scanLimit = 0x4000;
  return l;
}

double blockReachDistance(const float* eye, int x, int y, int z) {
  const double dx = x + 0.5 - eye[0], dy = y + 0.5 - eye[1], dz = z + 0.5 - eye[2];
  return std::sqrt(dx * dx + dy * dy + dz * dz);
}

int blockFaceToward(const float* eye, int x, int y, int z) {
  const double dx = eye[0] - (x + 0.5), dy = eye[1] - (y + 0.5), dz = eye[2] - (z + 0.5);
  const double ax = std::fabs(dx), ay = std::fabs(dy), az = std::fabs(dz);
  if (ay >= ax && ay >= az) return dy > 0 ? 1 : 0;
  if (az >= ax) return dz > 0 ? 3 : 2;
  return dx > 0 ? 5 : 4;
}

void blockFaceOffset(int face, int& dx, int& dy, int& dz) {
  static const int t[6][3] = {{0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0}};
  if (face < 0 || face > 5) {
    dx = dy = dz = 0;
    return;
  }
  dx = t[face][0];
  dy = t[face][1];
  dz = t[face][2];
}

BlockActions::BlockActions() {
  clientInstance = [] { return CameraTap::get().clientInstance(); };
  eyePosition = [](float* out) {
    const CameraView v = CameraTap::get().snapshot();
    if (!v.valid || v.ageMs > 1500) return false;
    out[0] = v.pos[0];
    out[1] = v.pos[1];
    out[2] = v.pos[2];
    return true;
  };
  nowMs = [] {
    using namespace std::chrono;
    static const auto t0 = steady_clock::now();
    return duration<double, std::milli>(steady_clock::now() - t0).count();
  };
}

BlockActions& BlockActions::get() {
  static BlockActions inst;
  return inst;
}

bool BlockActions::read(std::uintptr_t address, void* out, std::size_t size) const {
  return mRead && mRead(untag(address), out, size);
}

std::string BlockActions::status() const {
  std::lock_guard<std::mutex> g(mMx);
  return mWhy;
}

void BlockActions::note(const std::string& s) {
  if (mNotes < kMaxNotes && mLog) {
    ++mNotes;
    mLog("block: " + s);
  }
}

bool BlockActions::initDefault(const LogFn& log) {
  ImageInfo img;
  dl_iterate_phdr(&phdrCallback, &img);
  const BlockLayout layout = defaultBlockLayout();
  auto refuse = [&](const std::string& why) {
    {
      std::lock_guard<std::mutex> g(mMx);
      mReady = false;
      mWhy = why;
    }
    if (log) log("block actions disabled: " + why);
    return false;
  };
  if (!img.found) return refuse("libminecraftpe.so was not found in the process");
  if (!img.buildId.empty() && img.buildId != layout.buildId) return refuse("game build " + img.buildId + " is not supported (needs " + layout.buildId + ")");
  if (img.buildId.empty() && log) log("block actions: build-id not readable, relying on code fingerprints");
  return init(img.base, layout, &syscallRead, log);
}

bool BlockActions::init(std::uintptr_t base, const BlockLayout& layout, Reader reader, const LogFn& log) {
  std::lock_guard<std::mutex> g(mMx);
  mReady = false;
  mBase = base;
  mL = layout;
  mRead = reader ? reader : &syscallRead;
  mLog = log;
  mGmOff = kNone;
  auto fail = [&](const std::string& why) {
    mWhy = why;
    if (mLog) mLog("block actions disabled: " + why);
    return false;
  };
  char buf[128];
  for (int i = 0; i < mL.printCount; ++i) {
    const BlockFingerprint& f = mL.prints[i];
    std::uint32_t w[8] = {};
    if (!read(base + f.va, w, sizeof(std::uint32_t) * f.count) || std::memcmp(w, f.words, sizeof(std::uint32_t) * f.count) != 0) {
      std::snprintf(buf, sizeof(buf), "game code at +0x%lx does not match the expected build", static_cast<unsigned long>(f.va));
      return fail(buf);
    }
  }
  for (int t = 0; t < 2; ++t) {
    const std::uintptr_t vt = t ? mL.vtTrial : mL.vtNormal;
    const BlockSlot* slots = t ? mL.trialSlots : mL.normalSlots;
    for (int i = 0; i < kSlotCount; ++i) {
      std::uintptr_t v = 0;
      if (!read(base + vt + slots[i].offset, &v, sizeof(v)) || untag(v) != base + slots[i].va) {
        std::snprintf(buf, sizeof(buf), "GameMode vtable %d slot 0x%lx does not match", t, static_cast<unsigned long>(slots[i].offset));
        return fail(buf);
      }
      mFn[t][i] = base + slots[i].va;
    }
  }
  std::uintptr_t v = 0;
  if (!read(base + mL.vtClient + mL.clientLocalPlayerSlot, &v, sizeof(v)) || untag(v) != base + mL.fnLocalPlayer) return fail("ClientInstance vtable slot does not match");
  if (!installHook || !installHook(base + mL.fnScopeCtor, reinterpret_cast<void*>(&scopeDetour), reinterpret_cast<void**>(&gScopeCtor))) return fail("could not hook the item registry scope");
  mWhy = "ready";
  mReady = true;
  if (mLog) mLog("block actions ready");
  return true;
}

std::uint64_t BlockActions::submit(const BlockRequest& req, std::string& why) {
  std::lock_guard<std::mutex> g(mMx);
  if (!mReady.load()) {
    why = mWhy;
    return 0;
  }
  const double now = nowMs();
  if (mJob.active && !mJob.cancel && now <= mJob.hardMs) {
    why = "busy";
    return 0;
  }
  mJob = Job();
  mJob.active = true;
  mJob.id = mNextId++;
  mJob.req = req;
  const int t = req.op == BlockOp::Break ? std::max(200, std::min(req.timeoutMs, 60000)) : 1500;
  mJob.deadlineMs = now + t;
  mJob.hardMs = now + t + 2500;
  mDoneId = 0;
  mBusy.store(true, std::memory_order_release);
  return mJob.id;
}

bool BlockActions::poll(std::uint64_t id, BlockOutcome& out) {
  std::lock_guard<std::mutex> g(mMx);
  if (mDoneId != id) return false;
  out = mDone;
  mDoneId = 0;
  return true;
}

void BlockActions::cancel(std::uint64_t id) {
  std::lock_guard<std::mutex> g(mMx);
  if (mJob.active && mJob.id == id) mJob.cancel = true;
  if (mDoneId == id) mDoneId = 0;
}

void BlockActions::finish(bool ok, const std::string& why, bool value) {
  if (!mJob.cancel) {
    mDone.ok = ok;
    mDone.value = value;
    mDone.reason = why;
    mDoneId = mJob.id;
  }
  mJob.active = false;
  mBusy.store(false, std::memory_order_release);
}

bool BlockActions::findGameMode(Ctx& c, std::string& why) {
  const std::uintptr_t player = untag(c.player);
  const std::uintptr_t vtN = mBase + mL.vtNormal, vtT = mBase + mL.vtTrial;
  auto check = [&](std::uintptr_t raw) {
    const std::uintptr_t g = untag(raw);
    if (g < 0x10000 || (g & 7) || g > 0x7FFFFFFFFFFFull) return false;
    std::uintptr_t w[2];
    if (!read(g, w, sizeof(w)) || untag(w[1]) != player) return false;
    const std::uintptr_t vt = untag(w[0]);
    if (vt != vtN && vt != vtT) return false;
    c.gm = raw;
    c.trial = vt == vtT;
    return true;
  };
  if (mGmOff != kNone) {
    std::uintptr_t raw = 0;
    if (read(player + mGmOff, &raw, sizeof(raw)) && check(raw)) return true;
    mGmOff = kNone;
  }
  constexpr std::size_t kChunk = 0x100;
  std::uintptr_t buf[kChunk / 8];
  for (std::size_t off = 0; off < mL.scanLimit; off += kChunk) {
    if (!read(player + off, buf, kChunk)) continue;
    for (std::size_t i = 0; i < kChunk / 8; ++i) {
      if (check(buf[i])) {
        mGmOff = off + i * 8;
        char b[96];
        std::snprintf(b, sizeof(b), "game mode found at player+0x%lx", static_cast<unsigned long>(mGmOff));
        note(b);
        return true;
      }
    }
  }
  why = "game mode object not found inside the local player";
  return false;
}

bool BlockActions::resolve(Ctx& c, std::string& why) {
  const std::uintptr_t ci = clientInstance ? clientInstance() : 0;
  if (!ci) {
    why = "client instance not captured yet";
    return false;
  }
  std::uintptr_t vp = 0, fn = 0;
  if (!read(ci, &vp, sizeof(vp)) || untag(vp) != mBase + mL.vtClient) {
    why = "client instance has an unexpected type";
    return false;
  }
  if (!read(untag(vp) + mL.clientLocalPlayerSlot, &fn, sizeof(fn)) || untag(fn) != mBase + mL.fnLocalPlayer) {
    why = "client instance vtable changed";
    return false;
  }
  c.player = reinterpret_cast<LocalPlayerFn>(mBase + mL.fnLocalPlayer)(ci);
  if (!c.player) {
    why = "no local player (not in a world)";
    return false;
  }
  return findGameMode(c, why);
}

bool BlockActions::pickSupport(const Ctx& c, BlockRequest& r, std::string& why) {
  const std::uintptr_t region = reinterpret_cast<RegionFn>(mBase + mL.fnRegion)(c.player);
  if (!region) {
    why = "no block region available";
    return false;
  }
  const SolidFn solid = reinterpret_cast<SolidFn>(mBase + mL.fnSolid);
  double best = 1e30;
  int pick[4] = {0, 0, 0, -1};
  for (int f = 0; f < 6; ++f) {
    int dx, dy, dz;
    blockFaceOffset(f, dx, dy, dz);
    const int s[3] = {r.pos[0] + dx, r.pos[1] + dy, r.pos[2] + dz};
    if (!solid(region, s)) continue;
    const int cf = f ^ 1;
    int cx, cy, cz;
    blockFaceOffset(cf, cx, cy, cz);
    const double px = s[0] + 0.5 + 0.5 * cx - r.eye[0], py = s[1] + 0.5 + 0.5 * cy - r.eye[1], pz = s[2] + 0.5 + 0.5 * cz - r.eye[2];
    const double d = px * px + py * py + pz * pz;
    if (d < best) {
      best = d;
      pick[0] = s[0];
      pick[1] = s[1];
      pick[2] = s[2];
      pick[3] = cf;
    }
  }
  if (pick[3] < 0) {
    why = "no solid block next to the target to place against";
    return false;
  }
  r.pos[0] = pick[0];
  r.pos[1] = pick[1];
  r.pos[2] = pick[2];
  r.face = pick[3];
  return true;
}

void BlockActions::onFrame() {
  if (!mBusy.load(std::memory_order_acquire)) return;
  std::lock_guard<std::mutex> g(mMx);
  if (!mJob.active) {
    mBusy.store(false, std::memory_order_release);
    return;
  }
  Job& j = mJob;
  Ctx c;
  std::string why;
  if (!resolve(c, why)) {
    note("cannot run: " + why);
    finish(false, why);
    return;
  }
  const double now = nowMs();
  float eye[3];
  if (eyePosition && eyePosition(eye)) std::memcpy(j.req.eye, eye, sizeof(eye));
  const std::uintptr_t* fn = mFn[c.trial ? 1 : 0];
  const std::uint8_t face = static_cast<std::uint8_t>(j.req.face);
  char b[160];

  if (j.req.op == BlockOp::Solid) {
    const std::uintptr_t region = reinterpret_cast<RegionFn>(mBase + mL.fnRegion)(c.player);
    if (!region) {
      finish(false, "no block region available");
      return;
    }
    const bool solid = reinterpret_cast<SolidFn>(mBase + mL.fnSolid)(region, j.req.pos);
    finish(true, "", solid);
    return;
  }

  ItemScope items;
  if (!items.open(mBase + mL.fnScopeDtor)) {
    why = "the item registry has not been seen yet (stay in the world a moment, then run again)";
    note("cannot run: " + why);
    finish(false, why);
    return;
  }

  if (j.req.op == BlockOp::Break) {
    const StopDestroyFn stop = reinterpret_cast<StopDestroyFn>(fn[kStopDestroy]);
    if (j.cancel) {
      if (j.phase == 1) stop(c.gm, j.req.pos);
      finish(false, "cancelled");
      return;
    }
    bool destroyed = false;
    if (j.phase == 0) {
      const bool ret = reinterpret_cast<StartDestroyFn>(fn[kStartDestroy])(c.gm, j.req.pos, face, &destroyed);
      std::snprintf(b, sizeof(b), "break start (%d,%d,%d) face %d -> ret %d destroyed %d", j.req.pos[0], j.req.pos[1], j.req.pos[2], j.req.face, ret ? 1 : 0, destroyed ? 1 : 0);
      note(b);
      if (destroyed) {
        stop(c.gm, j.req.pos);
        finish(true, "");
        return;
      }
      j.phase = 1;
      return;
    }
    if (now > j.deadlineMs) {
      stop(c.gm, j.req.pos);
      finish(false, "timeout: the block did not break (unbreakable, wrong game mode, or the game ignored the request)");
      return;
    }
    reinterpret_cast<ContinueDestroyFn>(fn[kContinueDestroy])(c.gm, j.req.pos, face, j.req.eye, &destroyed);
    if (destroyed) {
      note("break finished");
      stop(c.gm, j.req.pos);
      finish(true, "");
    }
    return;
  }

  if (j.phase == 0) {
    if (j.cancel) {
      finish(false, "cancelled");
      return;
    }
    if (j.req.autoSupport && !pickSupport(c, j.req, why)) {
      finish(false, why);
      return;
    }
    std::snprintf(b, sizeof(b), "build start against (%d,%d,%d) face %d mode %d", j.req.pos[0], j.req.pos[1], j.req.pos[2], j.req.face, j.req.mode);
    note(b);
    reinterpret_cast<StartBuildFn>(fn[kStartBuild])(c.gm, j.req.pos, static_cast<std::uint8_t>(j.req.face), static_cast<std::uint8_t>(j.req.mode));
    j.phase = 1;
    return;
  }
  reinterpret_cast<StopBuildFn>(fn[kStopBuild])(c.gm);
  finish(!j.cancel, j.cancel ? "cancelled" : "");
}

}  // namespace cm
