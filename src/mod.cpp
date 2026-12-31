#include "mod.h"

#include <dlfcn.h>
#include <unistd.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>
#include <unordered_map>

#include "dobby.h"
#include "GameConfig.h"
#include "il2cpp.h"
#include "log.h"
#include "menu.h"
#include "state.h"

namespace {

// ------------------------------------------------------------------ status
std::mutex g_statusMu;
std::vector<std::string> g_status;

il2::Module g_mod;
il2::Api g_api{};

// ------------------------------------------------------------------ motor
uint32_t g_offPower = 0, g_offTorque = 0;
void (*g_origBikeTick)(void*, const void*) = nullptr;

struct Scaled { float base = 0.f, last = 0.f; bool has = false; };
struct BikeState { Scaled power, torque; };
std::unordered_map<void*, BikeState> g_bikes;   // hanya disentuh thread utama Unity

bool PlausibleObject(void* p) {
  const auto v = reinterpret_cast<uintptr_t>(p);
  return v > 0x10000 && (v & 7) == 0 && v < (1ull << 48);
}

// Basis diambil dari nilai yang dibaca; jika nilai berubah dari yang terakhir kita tulis,
// game menulis ulang dan itu menjadi basis baru. mul=1 mengembalikan nilai basis.
void ScaleField(void* self, uint32_t off, Scaled& s, float mul) {
  auto* f = reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(self) + off);
  const float cur = *f;
  if (!std::isfinite(cur) || cur < 0.f || cur > 1.0e6f) return;
  if (!s.has || cur != s.last) { s.base = cur; s.has = true; }
  const float target = s.base * mul;
  *f = target;
  s.last = target;
}

void HookBikeTick(void* self, const void* mi) {
  if (PlausibleObject(self)) {
    const bool on = st::g.speedOn.load(std::memory_order_relaxed);
    const float pm = on ? std::clamp(st::g.powerMul.load(), 1.f, 10.f) : 1.f;
    const float tm = on ? std::clamp(st::g.torqueMul.load(), 1.f, 10.f) : 1.f;
    if (g_bikes.size() > 64) g_bikes.clear();
    BikeState& b = g_bikes[self];
    ScaleField(self, g_offPower, b.power, pm);
    ScaleField(self, g_offTorque, b.torque, tm);
    st::g.bikeSeen.store(true, std::memory_order_relaxed);
  }
  if (g_origBikeTick) g_origBikeTick(self, mi);
}

// ------------------------------------------------------------------ input (thread utama)
struct Vec3 { float x, y, z; };
bool (*g_fnMouseBtn)(int, const void*) = nullptr;
Vec3 (*g_fnMousePos)(const void*) = nullptr;
int (*g_fnScrW)(const void*) = nullptr;
int (*g_fnScrH)(const void*) = nullptr;
void (*g_origTick)(void*, const void*) = nullptr;

void PollInput() {
  const bool down = g_fnMouseBtn(0, nullptr);
  const Vec3 p = g_fnMousePos(nullptr);
  const int w = g_fnScrW(nullptr), h = g_fnScrH(nullptr);
  if (w <= 0 || h <= 0 || !std::isfinite(p.x) || !std::isfinite(p.y)) return;
  st::g.screenW.store(w, std::memory_order_relaxed);
  st::g.screenH.store(h, std::memory_order_relaxed);
  st::g.mouseX.store(p.x, std::memory_order_relaxed);
  st::g.mouseY.store(p.y, std::memory_order_relaxed);
  st::g.mouseDown.store(down, std::memory_order_relaxed);
  st::g.inputOk.store(true, std::memory_order_relaxed);
}

void HookTick(void* self, const void* mi) {
  PollInput();
  if (g_origTick) g_origTick(self, mi);
}

// ------------------------------------------------------------------ trace / force-true
using FnSI = bool (*)(void*, int, const void*);
using FnS = bool (*)(void*, const void*);

void Record(size_t idx, st::Slot& s, int a, bool r) {
  const uint64_t key = ((static_cast<uint64_t>(static_cast<uint32_t>(a)) << 1) | (r ? 1u : 0u)) + 1u;
  for (auto& e : s.seen) {
    uint64_t v = e.load(std::memory_order_relaxed);
    if (v == key) return;
    if (v == 0) {
      uint64_t expected = 0;
      if (e.compare_exchange_strong(expected, key)) {
        LOGI("trace[%zu] %s arg=%d -> %d", idx, cfg::kTraceCandidates[idx].method.name, a, r ? 1 : 0);
        return;
      }
      if (expected == key) return;
    }
  }
}

bool DispatchSI(size_t i, void* self, int a, const void* mi) {
  st::Slot& s = st::g.slots[i];
  if (!s.orig) return false;
  const bool r = reinterpret_cast<FnSI>(s.orig)(self, a, mi);
  if (s.trace.load(std::memory_order_relaxed)) Record(i, s, a, r);
  return s.force.load(std::memory_order_relaxed) ? true : r;
}
bool DispatchS(size_t i, void* self, const void* mi) {
  st::Slot& s = st::g.slots[i];
  if (!s.orig) return false;
  const bool r = reinterpret_cast<FnS>(s.orig)(self, mi);
  if (s.trace.load(std::memory_order_relaxed)) Record(i, s, 0, r);
  return s.force.load(std::memory_order_relaxed) ? true : r;
}
template <size_t I> bool TrampSI(void* self, int a, const void* mi) { return DispatchSI(I, self, a, mi); }
template <size_t I> bool TrampS(void* self, const void* mi) { return DispatchS(I, self, mi); }

template <size_t... I>
std::array<void*, sizeof...(I)> MakePoolSI(std::index_sequence<I...>) {
  return {reinterpret_cast<void*>(&TrampSI<I>)...};
}
template <size_t... I>
std::array<void*, sizeof...(I)> MakePoolS(std::index_sequence<I...>) {
  return {reinterpret_cast<void*>(&TrampS<I>)...};
}

bool InstallSlot(size_t i) {
  static const auto poolSI = MakePoolSI(std::make_index_sequence<cfg::kPool>{});
  static const auto poolS = MakePoolS(std::make_index_sequence<cfg::kPool>{});
  st::Slot& s = st::g.slots[i];
  const cfg::TraceCandidate& c = cfg::kTraceCandidates[i];
  void* fn = nullptr;
  std::string err;
  if (!il2::ResolveMethod(g_api, g_mod, c.method, &fn, err)) {
    LOGE("slot %zu: %s", i, err.c_str());
    mod::AddStatus("kandidat " + std::string(c.method.name) + ": " + err);
    s.failed.store(true);
    return false;
  }
  void* repl = c.shape == cfg::Shape::BoolSelfInt ? poolSI[i] : poolS[i];
  if (DobbyHook(fn, repl, reinterpret_cast<void**>(&s.orig)) != 0 || !s.orig) {
    LOGE("slot %zu: DobbyHook gagal", i);
    mod::AddStatus("kandidat " + std::string(c.method.name) + ": hook gagal");
    s.failed.store(true);
    return false;
  }
  s.installed.store(true, std::memory_order_release);
  LOGI("slot %zu terpasang: %s::%s", i, c.method.klass, c.method.name);
  return true;
}

// ------------------------------------------------------------------ boot
template <class F>
bool WaitFor(int maxMs, F&& cond) {
  for (int t = 0; t < maxMs; t += 100) {
    if (cond()) return true;
    usleep(100 * 1000);
  }
  return cond();
}

bool ResolveAll(std::string& err) {
  if (!il2::ResolveFieldOffset(g_api, cfg::kBikePower, &g_offPower, err)) return false;
  if (!il2::ResolveFieldOffset(g_api, cfg::kBikeTorque, &g_offTorque, err)) return false;
  return true;
}

void Boot() {
  LOGI("boot di proses %s", GAME_PACKAGE);
  mod::AddStatus(std::string("modul dimuat: ") + GAME_PACKAGE);

  // A) Menu (EGL). Dipasang dulu supaya error di bawah bisa tampil di layar.
  void* swap = nullptr;
  WaitFor(60000, [&] { swap = dlsym(RTLD_DEFAULT, "eglSwapBuffers"); return swap != nullptr; });
  if (!swap) mod::AddStatus("EGL: eglSwapBuffers tidak ditemukan");
  else if (!menu::InstallEglHook(swap)) mod::AddStatus("EGL: hook gagal");
  else mod::AddStatus("EGL: hook terpasang (kalau menu tidak muncul, game mungkin pakai Vulkan)");

  // B) libil2cpp
  if (!WaitFor(180000, [] { return il2::FindLoadedModule("libil2cpp.so", g_mod); })) {
    mod::AddStatus("libil2cpp.so tidak termuat dalam 180 detik");
    return;
  }
  st::g.menuEnabled.store(true);
  LOGI("libil2cpp: %s bias=0x%zx build-id=%s", g_mod.path.c_str(), (size_t)g_mod.bias, g_mod.buildId.c_str());
  mod::AddStatus("build-id: " + (g_mod.buildId.empty() ? std::string("(tidak ada)") : g_mod.buildId));
  if (cfg::kRequireBuildIdMatch && g_mod.buildId != cfg::kIl2cppBuildId) {
    mod::AddStatus("BUILD BERBEDA dari dump -> fitur game dimatikan. Ambil dump baru, update GameConfig.h");
    return;
  }

  std::string err;
  if (!il2::LoadApi(g_mod, g_api, err)) { mod::AddStatus("il2cpp API: " + err); return; }
  if (!WaitFor(120000, [] { return g_api.domain_get() && il2::FindImage(g_api, "Assembly-CSharp.dll"); })) {
    mod::AddStatus("il2cpp belum siap (Assembly-CSharp.dll tidak ketemu)");
    return;
  }
  g_api.thread_attach(g_api.domain_get());

  // C) Resolusi (semua harus lolos sebelum ada hook yang dipublikasikan)
  void *fnBike = nullptr, *fnTick = nullptr;
  bool ok = ResolveAll(err);
  ok = ok && il2::ResolveMethod(g_api, g_mod, cfg::kBikeTick, &fnBike, err);
  const std::string bikeErr = err;
  bool inputOk = il2::ResolveMethod(g_api, g_mod, cfg::kTickMainThread, &fnTick, err) &&
                 il2::ResolveMethod(g_api, g_mod, cfg::kGetMouseButton, reinterpret_cast<void**>(&g_fnMouseBtn), err) &&
                 il2::ResolveMethod(g_api, g_mod, cfg::kGetMousePos, reinterpret_cast<void**>(&g_fnMousePos), err) &&
                 il2::ResolveMethod(g_api, g_mod, cfg::kScreenWidth, reinterpret_cast<void**>(&g_fnScrW), err) &&
                 il2::ResolveMethod(g_api, g_mod, cfg::kScreenHeight, reinterpret_cast<void**>(&g_fnScrH), err);
  if (!inputOk) mod::AddStatus("input sentuh: " + err + " -> menu tidak bisa disentuh");

  // D) Hook input (tick thread utama)
  if (inputOk) {
    if (DobbyHook(fnTick, reinterpret_cast<void*>(&HookTick), reinterpret_cast<void**>(&g_origTick)) == 0 && g_origTick)
      mod::AddStatus("input: hook tick thread utama terpasang");
    else
      mod::AddStatus("input: hook tick gagal");
  }

  // E) Hook motor
  if (ok) {
    if (DobbyHook(fnBike, reinterpret_cast<void*>(&HookBikeTick), reinterpret_cast<void**>(&g_origBikeTick)) == 0 && g_origBikeTick) {
      st::g.bikeHookOk.store(true);
      mod::AddStatus("motor: hook eg.FixedUpdate terpasang");
    } else {
      mod::AddStatus("motor: DobbyHook gagal");
    }
  } else {
    mod::AddStatus("motor dimatikan: " + bikeErr);
  }

  // F) Pemasang hook kandidat sesuai permintaan menu
  for (;;) {
    usleep(100 * 1000);
    for (size_t i = 0; i < cfg::kTraceCount; ++i) {
      st::Slot& s = st::g.slots[i];
      if (s.want.load() && !s.installed.load() && !s.failed.load()) InstallSlot(i);
    }
  }
}

}  // namespace

namespace mod {

void AddStatus(const std::string& line) {
  std::lock_guard<std::mutex> lk(g_statusMu);
  if (g_status.size() >= 24) g_status.erase(g_status.begin());
  g_status.push_back(line);
}

std::vector<std::string> StatusLines() {
  std::lock_guard<std::mutex> lk(g_statusMu);
  return g_status;
}

void Start() { std::thread(Boot).detach(); }

}  // namespace mod
