#pragma once
#include <cstddef>
#include <cstdint>
#include <link.h>
#include <string>
#include "GameConfig.h"

namespace il2 {

struct Module {
  uintptr_t bias = 0;
  const ElfW(Phdr)* phdr = nullptr;
  size_t phnum = 0;
  std::string path;
  std::string buildId;   // hex huruf kecil, kosong jika tidak ada
};

// Cari library yang sudah termuat (tanpa dlopen, jadi tidak terhalang namespace linker).
bool FindLoadedModule(const char* nameSuffix, Module& out);
// Cari simbol ekspor lewat tabel dinamis ELF di memori (GNU hash / SysV hash).
void* FindExport(const Module& m, const char* symbol);

struct Api {
  void*        (*domain_get)();
  void*        (*thread_attach)(void*);
  void**       (*domain_get_assemblies)(const void*, size_t*);
  const void*  (*assembly_get_image)(const void*);
  const char*  (*image_get_name)(const void*);
  void*        (*class_from_name)(const void*, const char*, const char*);
  void*        (*class_get_field_from_name)(void*, const char*);
  size_t       (*field_get_offset)(void*);
  const void*  (*class_get_method_from_name)(void*, const char*, int);
};

bool LoadApi(const Module& m, Api& a, std::string& err);
const void* FindImage(const Api& a, const char* imageName);
// Hasil: pointer fungsi native. Gagal jika RVA runtime != RVA dump (kalau dumpRva != 0).
bool ResolveMethod(const Api& a, const Module& m, const cfg::MethodRef& r, void** fn, std::string& err);
// Gagal jika offset runtime != offset dump.
bool ResolveFieldOffset(const Api& a, const cfg::FieldRef& r, uint32_t* off, std::string& err);

}  // namespace il2
