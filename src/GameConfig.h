#pragma once
// =====================================================================
//  GameConfig.h  -  satu-satunya file yang kamu edit.
//
//  Asal data build-dependent di bawah:
//    - dump2.zip yang kamu kirim: dump/dump2.cs (Frida dumper), dump/dump.so
//    - semua RVA = relatif ke base libil2cpp.so (bukan file offset)
//    - semua field offset = offset di dalam objek IL2CPP (dump2.cs, "// 0x..")
//  Nilai ini hanya berlaku untuk build yang sama dengan dump itu.
//  Nama class game di-obfuscate (eg, rh, bch, ...) dan berubah tiap update.
// =====================================================================
#include <cstddef>
#include <cstdint>

// ---- 1) ISI NAMA PACKAGE GAME DI SINI -------------------------------
#define GAME_PACKAGE "com.MariBerkembang.DragBike201mSunmori"
static_assert(sizeof(GAME_PACKAGE) > 1, "Isi GAME_PACKAGE di src/GameConfig.h dulu, baru build.");

namespace cfg {

// ---- 2) Identitas build ---------------------------------------------
// GNU build-id libil2cpp.so dari dump/dump.so (keluaran `file dump.so`).
// Kalau build-id di HP berbeda, semua fitur game-spesifik dimatikan.
inline constexpr const char* kIl2cppBuildId = "181a68f81931f6b87c25936514ce4c3525711a3b";
inline constexpr bool kRequireBuildIdMatch = true;

// ---- 3) Tipe referensi ------------------------------------------------
struct MethodRef {
  const char* image;     // nama image, mis. "Assembly-CSharp.dll"
  const char* ns;        // namespace ("" untuk global)
  const char* klass;
  const char* name;
  int argc;
  uint64_t dumpRva;      // RVA dari dump; 0 = tidak divalidasi
};
struct FieldRef {
  const char* image;
  const char* ns;
  const char* klass;
  const char* name;
  uint32_t dumpOffset;   // offset dari dump; field dipakai hanya jika sama dengan runtime
};

// ---- 4) Kecepatan motor (TERVERIFIKASI ada di dump) ---------------------
// Class `eg` (Assembly-CSharp) = pengendali fisika motor: WheelCollider,
// EngineTorque, pengaliTenaga, bikeSpeed. FixedUpdate dipakai sebagai titik hook.
inline constexpr MethodRef kBikeTick   {"Assembly-CSharp.dll", "", "eg", "FixedUpdate", 0, 0x1d30a80};
inline constexpr FieldRef  kBikePower  {"Assembly-CSharp.dll", "", "eg", "pengaliTenaga", 0x134};
inline constexpr FieldRef  kBikeTorque {"Assembly-CSharp.dll", "", "eg", "EngineTorque",  0x130};

// ---- 5) Input & layar (API Unity, dipakai untuk sentuhan menu) -----------
inline constexpr MethodRef kTickMainThread {"UnityEngine.UI.dll", "UnityEngine.EventSystems", "EventSystem", "Update", 0, 0x2b45014};
inline constexpr MethodRef kGetMouseButton {"UnityEngine.InputLegacyModule.dll", "UnityEngine", "Input", "GetMouseButton", 1, 0x2970d3c};
inline constexpr MethodRef kGetMousePos    {"UnityEngine.InputLegacyModule.dll", "UnityEngine", "Input", "get_mousePosition", 0, 0x297100c};
inline constexpr MethodRef kScreenWidth    {"UnityEngine.CoreModule.dll", "UnityEngine", "Screen", "get_width", 0, 0x291e028};
inline constexpr MethodRef kScreenHeight   {"UnityEngine.CoreModule.dll", "UnityEngine", "Screen", "get_height", 0, 0x291e050};

// ---- 6) Kandidat unlock kendaraan / online (PERAN BELUM TERVERIFIKASI) ----
// Class, nama, RVA di bawah memang ada di dump. Yang TIDAK terbukti: bahwa
// method ini penentu "kendaraan terkunci" atau "syarat masuk online".
// Menu menyediakan Trace (lihat argumen->hasil) dan Force true untuk mengujinya.
// Tambah baris sendiri setelah kamu tahu targetnya. Maksimal kPool baris.
enum class Shape { BoolSelfInt,   // bool Method(int a)  instance  (this, a, MethodInfo*)
                   BoolSelf };    // bool Method()       instance  (this, MethodInfo*)
enum class Group { Vehicle, Online };
struct TraceCandidate { Group group; const char* label; MethodRef method; Shape shape; };

inline constexpr size_t kPool = 8;
inline constexpr TraceCandidate kTraceCandidates[] = {
  {Group::Vehicle, "rh.fpl(int)  (kelas garasi rh, punya array bikes)",
   {"Assembly-CSharp.dll", "", "rh", "fpl", 1, 0x147d15c}, Shape::BoolSelfInt},
  {Group::Vehicle, "rh.fqc(int)  (kelas garasi rh)",
   {"Assembly-CSharp.dll", "", "rh", "fqc", 1, 0x147ad68}, Shape::BoolSelfInt},
  {Group::Vehicle, "rh.fpr()     (kelas garasi rh)",
   {"Assembly-CSharp.dll", "", "rh", "fpr", 0, 0x147a65c}, Shape::BoolSelf},
  // Online: belum ada kandidat yang bisa saya tunjuk dari dump tanpa disassembly.
};
inline constexpr size_t kTraceCount = sizeof(kTraceCandidates) / sizeof(kTraceCandidates[0]);
static_assert(kTraceCount <= kPool, "Perbesar kPool atau kurangi kandidat");

}  // namespace cfg
