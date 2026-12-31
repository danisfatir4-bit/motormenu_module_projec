#include "menu.h"

#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <sys/prctl.h>

#include <algorithm>
#include <cfloat>
#include <chrono>
#include <cstring>

#include "dobby.h"
#include "imgui.h"
#include "imgui_impl_opengl3.h"

#include "GameConfig.h"
#include "log.h"
#include "mod.h"
#include "state.h"

namespace {

EGLBoolean (*g_origSwap)(EGLDisplay, EGLSurface) = nullptr;

EGLContext g_ctx = EGL_NO_CONTEXT;
int g_mismatch = 0;
bool g_inited = false;
float g_scale = 1.f;
bool g_open = false;
bool g_wasDown = false, g_needHide = false;
std::chrono::steady_clock::time_point g_last;

void InitImGui(int w, int h) {
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();   // konteks lama (bila ada) sengaja dibiarkan: objek GL-nya milik context EGL yang sudah mati
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.LogFilename = nullptr;
  ImGui::StyleColorsDark();
  g_scale = std::clamp(static_cast<float>(std::min(w, h)) / 540.f, 1.5f, 4.f);
  ImGui::GetStyle().ScaleAllSizes(g_scale);
  io.FontGlobalScale = g_scale;
  ImGui_ImplOpenGL3_Init("#version 300 es");
  g_last = std::chrono::steady_clock::now();
  g_wasDown = g_needHide = false;
  g_inited = true;
  LOGI("ImGui siap %dx%d scale=%.2f", w, h, g_scale);
}

void FeedInput(const ImVec2& disp) {
  ImGuiIO& io = ImGui::GetIO();
  const int sw = st::g.screenW.load(), sh = st::g.screenH.load();
  if (!st::g.inputOk.load() || sw <= 0 || sh <= 0) return;
  const bool down = st::g.mouseDown.load();
  const float x = st::g.mouseX.load() * disp.x / static_cast<float>(sw);
  const float y = (static_cast<float>(sh) - st::g.mouseY.load()) * disp.y / static_cast<float>(sh);  // Unity: origin kiri-bawah
  if (down) {
    io.AddMousePosEvent(x, y);
    if (!g_wasDown) io.AddMouseButtonEvent(0, true);
    g_needHide = false;
  } else {
    if (g_wasDown) { io.AddMouseButtonEvent(0, false); g_needHide = true; }   // lepas di posisi terakhir
    else if (g_needHide) { io.AddMousePosEvent(-FLT_MAX, -FLT_MAX); g_needHide = false; }
  }
  g_wasDown = down;
}

void DrawCandidates(cfg::Group group) {
  bool any = false;
  for (size_t i = 0; i < cfg::kTraceCount; ++i) {
    const auto& c = cfg::kTraceCandidates[i];
    if (c.group != group) continue;
    any = true;
    st::Slot& s = st::g.slots[i];
    ImGui::PushID(static_cast<int>(i));
    ImGui::TextWrapped("%s", c.label);
    bool tr = s.trace.load();
    if (ImGui::Checkbox("Trace", &tr)) { s.trace.store(tr); if (tr) s.want.store(true); }
    ImGui::SameLine();
    bool fo = s.force.load();
    if (ImGui::Checkbox("Force true", &fo)) { s.force.store(fo); if (fo) s.want.store(true); }
    if (s.failed.load()) ImGui::TextColored(ImVec4(1, .4f, .4f, 1), "hook gagal (lihat Status)");
    else if (s.installed.load()) ImGui::TextDisabled("hook aktif");
    else ImGui::TextDisabled("belum dipasang (aktif saat Trace/Force dicentang)");
    for (const auto& e : s.seen) {
      const uint64_t v = e.load(std::memory_order_relaxed);
      if (!v) continue;
      const uint64_t k = v - 1;
      ImGui::Text("  arg %d -> %s", static_cast<int>(static_cast<uint32_t>(k >> 1)), (k & 1) ? "true" : "false");
    }
    ImGui::Separator();
    ImGui::PopID();
  }
  if (!any) ImGui::TextDisabled("(tidak ada kandidat)");
}

void DrawUi(const ImVec2& disp) {
  ImGuiIO& io = ImGui::GetIO();
  const float s = g_scale;

  ImGui::SetNextWindowPos(ImVec2(8 * s, 8 * s), ImGuiCond_Always);
  ImGui::SetNextWindowBgAlpha(0.35f);
  ImGui::Begin("##fab", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove |
                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
  if (ImGui::Button(g_open ? "TUTUP" : "MENU")) g_open = !g_open;
  ImGui::End();
  if (!g_open) return;

  ImGui::SetNextWindowPos(ImVec2(8 * s, 60 * s), ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowSize(ImVec2(disp.x * 0.55f, disp.y * 0.72f), ImGuiCond_FirstUseEver);
  ImGui::Begin("Motor Mod", nullptr, ImGuiWindowFlags_NoSavedSettings);

  ImGui::SeparatorText("Status");
  for (const auto& l : mod::StatusLines()) ImGui::TextWrapped("%s", l.c_str());
  if (!st::g.inputOk.load()) ImGui::TextColored(ImVec4(1, .6f, .2f, 1), "input sentuh belum aktif");

  ImGui::SeparatorText("Kecepatan motor");
  bool on = st::g.speedOn.load();
  if (ImGui::Checkbox("Speed up", &on)) st::g.speedOn.store(on);
  float p = st::g.powerMul.load();
  if (ImGui::SliderFloat("Power x (pengaliTenaga)", &p, 1.f, 5.f, "%.2f")) st::g.powerMul.store(p);
  float t = st::g.torqueMul.load();
  if (ImGui::SliderFloat("Torque x (EngineTorque)", &t, 1.f, 5.f, "%.2f")) st::g.torqueMul.store(t);
  if (!st::g.bikeHookOk.load()) ImGui::TextColored(ImVec4(1, .4f, .4f, 1), "hook motor belum aktif");
  else if (!st::g.bikeSeen.load()) ImGui::TextDisabled("hook aktif, menunggu motor (mulai berkendara)");
  else ImGui::TextDisabled("hook aktif, motor terdeteksi");
  ImGui::TextDisabled("Pengaruh ke top speed BELUM dikalibrasi.");

  ImGui::SeparatorText("Unlock kendaraan");
  ImGui::TextWrapped("Target BELUM terverifikasi. Kandidat dari dump; perannya tebakan. "
                     "Centang Trace, lalu buka/tap motor terkunci dan lihat argumen mana yang false.");
  DrawCandidates(cfg::Group::Vehicle);

  ImGui::SeparatorText("Online gratis");
  ImGui::TextWrapped("Belum ada target terverifikasi. Syarat masuk kemungkinan divalidasi server (xz.Tiket); "
                     "lihat README untuk cara memastikan.");
  DrawCandidates(cfg::Group::Online);

  // geser dengan drag jari di area kosong
  if (ImGui::IsWindowHovered() && !ImGui::IsAnyItemActive() && ImGui::IsMouseDragging(0, 6.f * s))
    ImGui::SetScrollY(ImGui::GetScrollY() - io.MouseDelta.y);
  ImGui::End();
}

void RenderFrame(EGLDisplay d, EGLSurface surf, EGLContext ctx) {
  EGLint w = 0, h = 0;
  eglQuerySurface(d, surf, EGL_WIDTH, &w);
  eglQuerySurface(d, surf, EGL_HEIGHT, &h);
  if (w < 320 || h < 320) return;

  char tname[32] = {};
  prctl(PR_GET_NAME, tname, 0, 0, 0);
  if (strcmp(tname, "RenderThread") == 0) return;   // HWUI milik UI Android, bukan Unity

  if (g_ctx == EGL_NO_CONTEXT) {
    g_ctx = ctx;
  } else if (ctx != g_ctx) {
    if (++g_mismatch < 120) return;                 // context Unity dibuat ulang? tunggu 120 frame
    g_ctx = ctx;
    g_inited = false;
    g_mismatch = 0;
  } else {
    g_mismatch = 0;
  }

  if (!g_inited) InitImGui(w, h);

  const auto now = std::chrono::steady_clock::now();
  const float dt = std::clamp(std::chrono::duration<float>(now - g_last).count(), 0.001f, 0.1f);
  g_last = now;

  ImGuiIO& io = ImGui::GetIO();
  io.DisplaySize = ImVec2(static_cast<float>(w), static_cast<float>(h));
  io.DeltaTime = dt;
  FeedInput(io.DisplaySize);

  ImGui_ImplOpenGL3_NewFrame();
  ImGui::NewFrame();
  DrawUi(io.DisplaySize);
  ImGui::Render();
  ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

EGLBoolean HookSwap(EGLDisplay d, EGLSurface s) {
  if (!g_origSwap) return EGL_TRUE;
  if (st::g.menuEnabled.load(std::memory_order_relaxed) && s != EGL_NO_SURFACE) {
    const EGLContext ctx = eglGetCurrentContext();
    if (ctx != EGL_NO_CONTEXT) RenderFrame(d, s, ctx);
  }
  return g_origSwap(d, s);
}

}  // namespace

namespace menu {
bool InstallEglHook(void* fn) {
  return DobbyHook(fn, reinterpret_cast<void*>(&HookSwap), reinterpret_cast<void**>(&g_origSwap)) == 0 && g_origSwap;
}
}  // namespace menu
