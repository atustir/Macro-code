#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>

namespace cm {

constexpr double kBlockReach = 4.0;

struct BlockFingerprint {
  std::uintptr_t va;
  int count;
  std::uint32_t words[8];
};

struct BlockSlot {
  std::size_t offset;
  std::uintptr_t va;
};

struct BlockLayout {
  const char* buildId;
  std::uintptr_t vtNormal, vtTrial, vtClient;
  std::size_t clientLocalPlayerSlot;
  std::uintptr_t fnLocalPlayer, fnRegion, fnSolid;
  std::uintptr_t fnScopeCtor, fnScopeDtor;
  BlockSlot normalSlots[6];
  BlockSlot trialSlots[6];
  BlockFingerprint prints[11];
  int printCount;
  std::size_t scanLimit;
};

BlockLayout defaultBlockLayout();

enum class BlockOp { Break, Build, Solid };

struct BlockRequest {
  BlockOp op = BlockOp::Break;
  int pos[3] = {0, 0, 0};
  int face = 1;
  int mode = 0;
  bool autoSupport = false;
  int timeoutMs = 8000;
  float eye[3] = {0, 0, 0};
};

struct BlockOutcome {
  bool ok = false;
  bool value = false;
  std::string reason;
};

double blockReachDistance(const float* eye, int x, int y, int z);
int blockFaceToward(const float* eye, int x, int y, int z);
void blockFaceOffset(int face, int& dx, int& dy, int& dz);

class BlockActions {
public:
  using Reader = bool (*)(std::uintptr_t, void*, std::size_t);
  using LogFn = std::function<void(const std::string&)>;

  BlockActions();
  static BlockActions& get();

  bool initDefault(const LogFn& log);
  bool init(std::uintptr_t base, const BlockLayout& layout, Reader reader, const LogFn& log);
  bool available() const { return mReady.load(); }
  std::string status() const;

  // The game's item registry is thread_local and only set inside a scope, so the scope constructor is hooked to learn it.
  std::function<bool(std::uintptr_t target, void* detour, void** original)> installHook;
  std::function<std::uintptr_t()> clientInstance;
  std::function<bool(float*)> eyePosition;
  std::function<double()> nowMs;

  std::uint64_t submit(const BlockRequest& req, std::string& why);
  bool poll(std::uint64_t id, BlockOutcome& out);
  void cancel(std::uint64_t id);
  void onFrame();

private:
  enum { kStartDestroy, kContinueDestroy, kStopDestroy, kStartBuild, kBuild, kStopBuild, kSlotCount };

  struct Job {
    bool active = false;
    bool cancel = false;
    std::uint64_t id = 0;
    BlockRequest req;
    int phase = 0;
    double deadlineMs = 0, hardMs = 0;
  };

  struct Ctx {
    std::uintptr_t player = 0, gm = 0;
    bool trial = false;
  };

  bool read(std::uintptr_t address, void* out, std::size_t size) const;
  bool resolve(Ctx& c, std::string& why);
  bool findGameMode(Ctx& c, std::string& why);
  bool pickSupport(const Ctx& c, BlockRequest& r, std::string& why);
  void finish(bool ok, const std::string& why, bool value = false);
  void note(const std::string& s);

  std::atomic<bool> mReady{false};
  std::atomic<bool> mBusy{false};
  std::string mWhy = "not initialised";
  std::uintptr_t mBase = 0;
  BlockLayout mL{};
  Reader mRead = nullptr;
  LogFn mLog;
  std::uintptr_t mFn[2][kSlotCount] = {};
  std::size_t mGmOff = ~static_cast<std::size_t>(0);
  int mNotes = 0;

  mutable std::mutex mMx;
  Job mJob;
  std::uint64_t mNextId = 1, mDoneId = 0;
  BlockOutcome mDone;
};

}  // namespace cm
