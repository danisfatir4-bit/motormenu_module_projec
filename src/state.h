#pragma once
// Keadaan bersama antara thread utama Unity (hook), thread render (menu) dan thread boot.
#include <atomic>
#include <cstdint>
#include "GameConfig.h"

namespace st {

struct Slot {
  std::atomic<bool> want{false};       // UI minta hook dipasang
  std::atomic<bool> installed{false};
  std::atomic<bool> failed{false};
  std::atomic<bool> trace{false};
  std::atomic<bool> force{false};      // paksa return true
  std::atomic<uint64_t> seen[32];      // pasangan (argumen,hasil) unik; 0 = kosong
  void* orig = nullptr;                // diisi Dobby
};

struct Shared {
  // input: ditulis thread utama Unity, dibaca thread render. Origin kiri-bawah (koordinat Unity).
  std::atomic<bool>  mouseDown{false};
  std::atomic<float> mouseX{0.f}, mouseY{0.f};
  std::atomic<int>   screenW{0}, screenH{0};
  std::atomic<bool>  inputOk{false};

  std::atomic<bool>  menuEnabled{false};   // baru true setelah libil2cpp terdeteksi

  // kecepatan
  std::atomic<bool>  speedOn{false};
  std::atomic<float> powerMul{1.f}, torqueMul{1.f};
  std::atomic<bool>  bikeHookOk{false};
  std::atomic<bool>  bikeSeen{false};

  Slot slots[cfg::kPool];
};
inline Shared g;

}  // namespace st
